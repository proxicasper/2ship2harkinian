#include "PhotoAlbum.h"
#include "HudPictures.h"
#include "VideoRecorder.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <future>
#include <map>
#include <SDL2/SDL.h>
#include <zlib.h>
#ifdef __linux__
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <imgui.h>
#include <spdlog/fmt/fmt.h>
#include <libultraship/libultraship.h>
#include <fast/Fast3dGui.h>
#include "2s2h/BenPort.h"

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMostShown = 30;
constexpr int kThumbnailWidth = 480;
constexpr double kNewsSeconds = 4.0;

struct Thumbnail {
    std::string texture; // its name in the GUI, empty while it's loading or if it can't be read
    ImVec2 size = ImVec2(16.0f, 9.0f);
    double seconds = 0.0; // how long a video is, 0 if it's not known
};

struct Loaded {
    HudPictures::Image image;
    double seconds = 0.0;
};

std::vector<fs::path> sPictures; // in the order they're shown
size_t sTotal = 0;
int sShown = -1, sSorted = -1; // what was looked for last
std::map<std::string, Thumbnail> sThumbnails; // by file name
Clock::time_point sLastLook;
std::future<Loaded> sLoading;
std::string sLoadingName;
std::vector<std::future<std::string>> sSaving;
std::string sNews;
Clock::time_point sNewsSince;

// As UTF-8, on every system.
std::string Text(const std::u8string& text) {
    return std::string(text.begin(), text.end());
}

std::string Text(const fs::path& path) {
    return Text(path.u8string());
}

double Since(Clock::time_point then) {
    return std::chrono::duration<double>(Clock::now() - then).count();
}

void PutNumber(std::vector<uint8_t>& out, uint32_t n) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back((uint8_t)(n >> shift));
    }
}

void PutChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    PutNumber(out, (uint32_t)data.size());
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    PutNumber(out, (uint32_t)crc32(0, out.data() + start, (uInt)(out.size() - start)));
}

} // namespace

// Each line holds its difference to the one above, which packs much smaller.
std::vector<uint8_t> PhotoAlbum::Png(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height) {
    const size_t line = (size_t)width * 3 + 1;
    std::vector<uint8_t> raw(line * height);
    for (uint32_t y = 0; y < height; y++) {
        uint8_t* to = &raw[y * line];
        const uint8_t* from = &rgba[(size_t)y * width * 4];
        const uint8_t* above = y > 0 ? from - (size_t)width * 4 : nullptr;
        *to++ = 2; // "Up"
        for (uint32_t x = 0; x < width; x++) {
            for (int c = 0; c < 3; c++) {
                *to++ = (uint8_t)(from[x * 4 + c] - (above != nullptr ? above[x * 4 + c] : 0));
            }
        }
    }
    uLongf size = compressBound((uLong)raw.size());
    std::vector<uint8_t> packed(size);
    if (compress2(packed.data(), &size, raw.data(), (uLong)raw.size(), 6) != Z_OK) {
        return {};
    }
    packed.resize(size);

    std::vector<uint8_t> out = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' }, head;
    PutNumber(head, width);
    PutNumber(head, height);
    head.insert(head.end(), { 8, 2, 0, 0, 0 }); // 8 bits, RGB
    PutChunk(out, "IHDR", head);
    PutChunk(out, "sRGB", { 0 });
    PutChunk(out, "IDAT", packed);
    PutChunk(out, "IEND", {});
    return out;
}

namespace {

bool IsVideo(const fs::path& path) {
    std::string end = Text(path.extension());
    std::transform(end.begin(), end.end(), end.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return end == ".mp4" || end == ".mkv" || end == ".webm" || end == ".mov";
}

fs::path NewName() {
    const std::time_t now = std::time(nullptr);
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H.%M.%S", std::localtime(&now));
    const fs::path folder = PhotoAlbum::Folder();
    static fs::path sLast; // it may still be being written
    fs::path path = folder / fmt::format("Photo {}.png", stamp);
    std::error_code ec;
    for (int i = 2; fs::exists(path, ec) || path == sLast; i++) {
        path = folder / fmt::format("Photo {} ({}).png", stamp, i);
    }
    sLast = path;
    return path;
}

void Look() {
    const int show = CVarGetInteger(CVAR_ALBUM_SHOW, PhotoAlbum::ALBUM_ALL);
    const int sort = CVarGetInteger(CVAR_ALBUM_SORT, PhotoAlbum::ALBUM_NEWEST_FIRST);
    if (show == sShown && sort == sSorted && sLastLook != Clock::time_point{} && Since(sLastLook) < 2.0) {
        return;
    }
    sShown = show;
    sSorted = sort;
    sLastLook = Clock::now();
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::error_code ec;
    auto look = [&](const fs::path& folder, bool videos) {
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            std::error_code ignored;
            if ((videos ? IsVideo(entry.path()) : entry.path().extension() == ".png") && entry.is_regular_file(ignored)) {
                found.emplace_back(entry.last_write_time(ignored), entry.path());
            }
        }
    };
    if (show != PhotoAlbum::ALBUM_VIDEOS) {
        look(PhotoAlbum::Folder(), false);
    }
    if (show != PhotoAlbum::ALBUM_PHOTOS) {
        look(VideoRecorder::Folder(), true);
    }
    std::sort(found.begin(), found.end());
    if (sort != PhotoAlbum::ALBUM_OLDEST_FIRST) {
        std::reverse(found.begin(), found.end());
    }
    sTotal = found.size();
    sPictures.clear();
    for (const auto& [time, path] : found) {
        if (sPictures.size() < kMostShown) {
            sPictures.push_back(path);
        }
    }
}

std::shared_ptr<Fast::Fast3dGui> GameGui() {
    return std::dynamic_pointer_cast<Fast::Fast3dGui>(Ship::Context::GetRawInstance()->GetWindow()->GetGui());
}

// Reads a picture and makes it small, beside the game.
Loaded Small(const fs::path& path) {
    Loaded loaded;
    HudPictures::Image whole;
    HudPictures::Image& shrunk = loaded.image;
    if (IsVideo(path)) {
        std::vector<uint8_t> cover;
        if (!VideoRecorder::ReadCover(path, cover, loaded.seconds) || !HudPictures::Read(cover, whole)) {
            return loaded;
        }
    } else if (!HudPictures::Load(path, 0, whole)) {
        return loaded;
    }
    if (whole.w <= 0 || whole.h <= 0) {
        return loaded;
    }
    const int step = std::max(whole.w / kThumbnailWidth, 1);
    shrunk.w = whole.w / step;
    shrunk.h = std::max(whole.h / step, 1);
    shrunk.rgba.resize((size_t)shrunk.w * shrunk.h * 4);
    for (int y = 0; y < shrunk.h; y++) {
        for (int x = 0; x < shrunk.w; x++) {
            for (int c = 0; c < 4; c++) {
                int sum = 0, count = 0;
                for (int dy = 0; dy < step && y * step + dy < whole.h; dy++) {
                    for (int dx = 0; dx < step; dx++, count++) {
                        sum += whole.rgba[((size_t)(y * step + dy) * whole.w + x * step + dx) * 4 + c];
                    }
                }
                shrunk.rgba[((size_t)y * shrunk.w + x) * 4 + c] = (uint8_t)(sum / std::max(count, 1));
            }
        }
    }
    return loaded;
}

// One at a time, so opening the page never holds up the game.
void LoadThumbnails() {
    const auto gui = GameGui();
    if (gui == nullptr) {
        return;
    }
    if (sLoading.valid()) {
        if (sLoading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        const Loaded loaded = sLoading.get();
        const HudPictures::Image& image = loaded.image;
        Thumbnail& thumbnail = sThumbnails[sLoadingName];
        thumbnail.seconds = loaded.seconds;
        if (!image.rgba.empty()) {
            thumbnail.texture = "PhotoAlbum/" + sLoadingName;
            thumbnail.size = ImVec2((float)image.w, (float)image.h);
            gui->LoadTextureFromRgba(thumbnail.texture, image.rgba.data(), image.w, image.h);
        }
    }
    // Forget those no longer shown.
    for (auto it = sThumbnails.begin(); it != sThumbnails.end();) {
        const bool shown = std::any_of(sPictures.begin(), sPictures.end(),
                                       [&](const fs::path& p) { return Text(p.filename()) == it->first; });
        if (!shown && !it->second.texture.empty()) {
            gui->UnloadTexture(it->second.texture);
        }
        it = shown ? std::next(it) : sThumbnails.erase(it);
    }
    for (const fs::path& path : sPictures) {
        const std::string name = Text(path.filename());
        if (!sThumbnails.contains(name)) {
            sThumbnails[name] = {};
            sLoadingName = name;
            sLoading = std::async(std::launch::async, Small, path);
            return;
        }
    }
}

// A play button in the middle, and how long it is in the corner.
void DrawVideoMark(ImDrawList* list, const ImVec2& min, const ImVec2& max, double seconds) {
    const ImVec2 middle((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
    const float r = (max.y - min.y) * 0.16f;
    list->AddCircleFilled(middle, r * 1.7f, IM_COL32(13, 13, 15, 190));
    list->AddTriangleFilled(ImVec2(middle.x - r * 0.6f, middle.y - r * 0.9f), ImVec2(middle.x + r * 0.95f, middle.y),
                            ImVec2(middle.x - r * 0.6f, middle.y + r * 0.9f), IM_COL32(255, 255, 255, 255));
    if (seconds <= 0.0) {
        return;
    }
    const int whole = std::max((int)std::lround(seconds), 1);
    const std::string length = fmt::format("{}:{:02}", whole / 60, whole % 60);
    const ImVec2 text = ImGui::CalcTextSize(length.c_str());
    const float pad = ImGui::GetFontSize() * 0.25f;
    const ImVec2 at(max.x - text.x - pad * 2.0f, max.y - text.y - pad * 2.0f);
    list->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(max.x - pad, max.y - pad), IM_COL32(13, 13, 15, 210), pad);
    list->AddText(at, IM_COL32(255, 255, 255, 255), length.c_str());
}

} // namespace

fs::path PhotoAlbum::Folder() {
    const fs::path folder = Ship::Context::GetPathRelativeToAppDirectory("photos", appShortName);
    std::error_code ec;
    fs::create_directories(folder, ec);
    return folder;
}

void PhotoAlbum::OpenPath(const fs::path& path) {
    const std::string whole = Text(fs::absolute(path).generic_u8string());
#ifdef __linux__
    // Started by the desktop instead of the game: Steam says the game is still running until everything the game
    // itself started is closed, a folder window too.
    const char* const command[] = { "systemd-run", "--user", "--quiet", "--collect", "-p", "KillMode=process",
                                    "xdg-open", whole.c_str(), nullptr };
    pid_t pid;
    int status = -1;
    if (posix_spawnp(&pid, command[0], nullptr, nullptr, const_cast<char* const*>(command), environ) == 0 &&
        waitpid(pid, &status, 0) == pid && status == 0) {
        return;
    }
#endif
    std::string url = "file:///";
    for (const char c : whole) {
        if (c == ' ') {
            url += "%20";
        } else if (c != '/' || url.back() != '/') {
            url += c;
        }
    }
    SDL_OpenURL(url.c_str());
}

void PhotoAlbum::OpenFolder() {
    OpenPath(Folder());
}

void PhotoAlbum::Save(std::vector<uint8_t>&& rgba, uint32_t width, uint32_t height) {
    if (rgba.empty()) {
        sNews = "Photos can't be saved with this graphics system yet. OpenGL can.";
        sNewsSince = Clock::now();
        return;
    }
    sSaving.push_back(std::async(std::launch::async, [rgba = std::move(rgba), width, height, path = NewName()] {
        const std::vector<uint8_t> png = Png(rgba, width, height);
        // Under another name first, so the album never finds half a picture.
        const fs::path partial = fs::path(path).replace_extension(".part");
        std::ofstream out(partial, std::ios::binary);
        out.write(reinterpret_cast<const char*>(png.data()), (std::streamsize)png.size());
        out.close();
        std::error_code ec;
        if (!png.empty() && out.good()) {
            fs::rename(partial, path, ec);
            if (!ec) {
                return fmt::format("Saved {} ({} x {})", Text(path.filename()), width, height);
            }
        }
        fs::remove(partial, ec);
        return std::string("Couldn't save the photo in the photos folder next to the game.");
    }));
}

std::string PhotoAlbum::News() {
    for (auto it = sSaving.begin(); it != sSaving.end();) {
        if (it->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            sNews = it->get();
            sNewsSince = Clock::now();
            sLastLook = {};
            it = sSaving.erase(it);
        } else {
            ++it;
        }
    }
    if (const std::string video = VideoRecorder::News(); !video.empty()) {
        sNews = video;
        sNewsSince = Clock::now();
        sLastLook = {};
    }
    return Since(sNewsSince) < kNewsSeconds ? sNews : std::string();
}

void PhotoAlbum::Draw() {
    Look();
    LoadThumbnails();
    if (sPictures.empty()) {
        ImGui::TextWrapped("%s", sShown == ALBUM_PHOTOS ? "No photos yet. Press Space in photo mode to take one."
                                 : sShown == ALBUM_VIDEOS
                                     ? "No videos yet. Press F10 to start and stop recording."
                                     : "Nothing here yet. In photo mode, Space takes a photo, and Shift + Space starts "
                                       "and stops a video.");
        return;
    }
    const float gap = ImGui::GetFontSize() * 0.5f, room = ImGui::GetContentRegionAvail().x;
    const int columns = std::max(2, (int)(room / (ImGui::GetFontSize() * 14.0f)));
    const float width = std::floor((room - gap * (columns - 1)) / columns), height = std::floor(width * 9.0f / 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    for (size_t i = 0; i < sPictures.size(); i++) {
        const std::string name = Text(sPictures[i].filename());
        if (i % columns != 0) {
            ImGui::SameLine();
        }
        ImGui::PushID(name.c_str());
        const bool clicked = ImGui::InvisibleButton("photo", ImVec2(width, height));
        ImGui::PopID();
        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4(0.0f, 0.0f, 0.0f, 0.5f)));
        const auto thumbnail = sThumbnails.find(name);
        if (thumbnail != sThumbnails.end() && !thumbnail->second.texture.empty()) {
            // Whole, whatever its shape.
            const ImVec2 size = thumbnail->second.size;
            const float scale = std::min(width / size.x, height / size.y);
            const ImVec2 half(size.x * scale * 0.5f, size.y * scale * 0.5f);
            const ImVec2 middle((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
            list->AddImage(GameGui()->GetTextureByName(thumbnail->second.texture),
                           ImVec2(middle.x - half.x, middle.y - half.y), ImVec2(middle.x + half.x, middle.y + half.y),
                           ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)));
        }
        if (IsVideo(sPictures[i])) {
            DrawVideoMark(list, min, max, thumbnail != sThumbnails.end() ? thumbnail->second.seconds : 0.0);
        }
        if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
            list->AddRect(min, max, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), 0.0f, 0, 2.0f);
            ImGui::SetTooltip("%s\nClick to open", name.c_str());
        }
        if (clicked) {
            OpenPath(sPictures[i]);
        }
    }
    ImGui::PopStyleVar();
    if (sTotal > sPictures.size()) {
        ImGui::TextWrapped("%d %s ones are in the folder%s.", (int)(sTotal - sPictures.size()),
                           sSorted == ALBUM_OLDEST_FIRST ? "newer" : "older", sShown == ALBUM_ALL ? "s" : "");
    }
}
