#include "TitleFonts.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <libultraship/libultraship.h>
#include <ship/window/gui/GameOverlay.h>
#include "2s2h/BenPort.h"
#include <fast/Fast3dGui.h>
#include <fast/resource/type/Texture.h>
#include <fstream>
#include <stb_image.h>

extern "C" {
extern const char* fontTbl[156];
extern f32 sNESFontWidths[160];
}

namespace TitleFonts {
namespace {

constexpr float kFontSize = 96.0f; // drawn scaled to the screen, so loaded large
constexpr const char* kHylia = "Hylia Serif";
constexpr const char* kGameFontKey = "Game Font";

std::vector<Entry> sEntries = { { kGameFont, "Game's Own", "" } };
std::set<std::string> sSeen; // file names present at startup, loaded or not
std::vector<std::string> sSkipped;

bool IsFontFile(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return ext == ".ttf" || ext == ".otf" || ext == ".ttc";
}

std::vector<std::filesystem::path> FontFiles() {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(Folder(), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && IsFontFile(it->path())) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// The game's own letters (16x16 4-bit greyscale pictures) packed into one white texture whose
// alpha is the letter, so the overlay can tint, shadow and space them like any font.
bool RegisterGameFont(Ship::GameOverlay& overlay) {
    auto gui = std::dynamic_pointer_cast<Fast::Fast3dGui>(Ship::Context::GetRawInstance()->GetWindow()->GetGui());
    if (gui == nullptr) {
        return false;
    }
    constexpr int kCell = 16, kColumns = 16;
    constexpr int kCount = (int)(sizeof(fontTbl) / sizeof(fontTbl[0]));
    constexpr int kRows = (kCount + kColumns - 1) / kColumns;
    // One empty pixel between cells so smooth filtering never bleeds a neighbour in.
    constexpr int kPitch = kCell + 2;
    const int texW = kColumns * kPitch, texH = kRows * kPitch;
    std::vector<uint8_t> rgba((size_t)texW * texH * 4, 0);
    Ship::BitmapFont font;
    for (int i = 0; i < kCount; i++) {
        auto tex = std::static_pointer_cast<Fast::Texture>(
            Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(fontTbl[i]));
        if (tex == nullptr || tex->ImageData == nullptr || tex->Type != Fast::TextureType::Grayscale4bpp ||
            tex->Width != kCell || tex->Height != kCell) {
            continue;
        }
        const int ox = (i % kColumns) * kPitch + 1, oy = (i / kColumns) * kPitch + 1;
        for (int p = 0; p < kCell * kCell; p++) {
            const uint8_t byte = tex->ImageData[p / 2];
            const uint8_t level = (p % 2 == 0) ? (byte >> 4) : (byte & 0xF);
            uint8_t* px = &rgba[(((size_t)(oy + p / kCell) * texW) + ox + p % kCell) * 4];
            px[0] = px[1] = px[2] = 255;
            px[3] = (uint8_t)(level * 17);
        }
        font.glyphs[0x20 + i] = { ImVec2((float)ox / texW, (float)oy / texH),
                                  ImVec2((float)(ox + kCell) / texW, (float)(oy + kCell) / texH),
                                  sNESFontWidths[i] / kCell };
    }
    if (font.glyphs.empty()) {
        return false;
    }
    gui->LoadTextureFromRgba("ArtistHub.GameFont", rgba.data(), texW, texH);
    font.texture = gui->GetTextureByName("ArtistHub.GameFont");
    if (font.texture == nullptr) {
        return false;
    }
    overlay.RegisterBitmapFont(kGameFontKey, font);
    return true;
}

} // namespace

std::filesystem::path Folder() {
    const std::filesystem::path folder = Ship::Context::GetPathRelativeToAppDirectory("fonts", appShortName);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return folder;
}

void LoadAll(Ship::GameOverlay& overlay) {
    // The game's own letters, drawn by the overlay so banners and Text Style work with them too.
    // If they can't be read, the game draws its own title card as before.
    if (RegisterGameFont(overlay)) {
        sEntries.front().overlayKey = kGameFontKey;
    }
    // Hylia Serif ships in 2ship.o2r (see fonts/HyliaSerif-NOTICE.txt).
    overlay.LoadFont(kHylia, kFontSize, std::string("fonts/HyliaSerifBeta-Regular.otf"));
    if (overlay.HasFont(kHylia)) {
        sEntries.push_back({ kHylia, kHylia, kHylia });
    }
    size_t loaded = 0;
    for (const auto& path : FontFiles()) {
        const std::string file = path.filename().string();
        sSeen.insert(file);
        if (loaded >= kMaxFonts) {
            sSkipped.push_back(file + " (more than " + std::to_string(kMaxFonts) + " fonts)");
            continue;
        }
        const std::string key = "TitleFont:" + file;
        if (!overlay.LoadFontFile(key, kFontSize, path.string())) {
            sSkipped.push_back(file + " (not a font this game can read)");
            continue;
        }
        sEntries.push_back({ "file:" + file, path.stem().string(), key });
        loaded++;
    }
}

const std::vector<Entry>& Entries() {
    return sEntries;
}

const Entry& Active() {
    // Earlier builds had a Hylia Serif on/off switch.
    const char* stored = CVarGetString(kCVar, nullptr);
    std::string id = stored != nullptr ? stored
                                       : (CVarGetInteger("gArtistHub.TitleCards.HyliaSerif", 1) ? kHylia : kGameFont);
    for (const Entry& e : sEntries) {
        if (e.id == id) {
            return e;
        }
    }
    return sEntries.front();
}

std::vector<std::string> NewFiles() {
    static std::vector<std::string> sNew;
    static auto sLast = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - sLast >= std::chrono::seconds(1)) {
        sLast = now;
        sNew.clear();
        for (const auto& path : FontFiles()) {
            if (!sSeen.count(path.filename().string())) {
                sNew.push_back(path.filename().string());
            }
        }
    }
    return sNew;
}

const std::vector<std::string>& Skipped() {
    return sSkipped;
}

// ---- Banner ----
namespace {
std::vector<std::filesystem::path> BannerFiles() {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(BannerFolder(), ec), end; !ec && it != end; it.increment(ec)) {
        std::string ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (it->is_regular_file(ec) && ext == ".png") {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool EverySecond(std::chrono::steady_clock::time_point& last) {
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) {
        return false;
    }
    last = now;
    return true;
}
} // namespace

std::filesystem::path BannerFolder() {
    const std::filesystem::path folder = Ship::Context::GetPathRelativeToAppDirectory("banners", appShortName);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return folder;
}

const std::vector<Banner>& Banners() {
    static std::vector<Banner> sBanners;
    static auto sLast = std::chrono::steady_clock::time_point{};
    if (EverySecond(sLast) || sBanners.empty()) {
        sBanners = { { kGameBanner, "Game's Banner" }, { kNoBanner, "None" } };
        for (const auto& path : BannerFiles()) {
            sBanners.push_back({ "file:" + path.filename().string(), path.stem().string() });
        }
    }
    return sBanners;
}

std::string ActiveBanner() {
    // Earlier builds had a Hide Title Banner switch.
    const char* stored = CVarGetString(kBannerCVar, nullptr);
    const std::string id = stored != nullptr
                               ? stored
                               : (CVarGetInteger("gArtistHub.TitleCards.HideBanner", 0) ? kNoBanner : kGameBanner);
    for (const Banner& b : Banners()) {
        if (b.id == id) {
            return id;
        }
    }
    return kGameBanner;
}

const BannerImage& ActiveBannerImage() {
    static BannerImage sImage;
    static std::string sFile;
    static std::filesystem::file_time_type sStamp{};
    static auto sLast = std::chrono::steady_clock::time_point{};
    const std::string id = ActiveBanner();
    if (id.rfind("file:", 0) != 0) {
        sImage = {};
        sFile.clear();
        return sImage;
    }
    const std::string file = id.substr(5);
    const bool chosenChanged = file != sFile;
    if (!chosenChanged && !EverySecond(sLast)) {
        return sImage;
    }
    const std::filesystem::path path = BannerFolder() / file;
    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(path, ec);
    if (!chosenChanged && !ec && stamp == sStamp) {
        return sImage; // unchanged on disk
    }
    sFile = file;
    sStamp = stamp;
    sImage = {};
    std::ifstream in(path, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    int w = 0, h = 0, channels = 0;
    if (bytes.empty() || !stbi_info_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &channels)) {
        sImage.error = file + " isn't a PNG this game can read.";
        return sImage;
    }
    if (w > kMaxBannerSide || h > kMaxBannerSide) {
        sImage.error = file + " is " + std::to_string(w) + "\xC3\x97" + std::to_string(h) + " px; the largest is " +
                       std::to_string(kMaxBannerSide) + " px on each side.";
        return sImage;
    }
    unsigned char* pixels = stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &channels, 4);
    if (pixels == nullptr) {
        sImage.error = file + " isn't a PNG this game can read.";
        return sImage;
    }
    auto gui = std::dynamic_pointer_cast<Fast::Fast3dGui>(Ship::Context::GetRawInstance()->GetWindow()->GetGui());
    if (gui != nullptr) {
        gui->LoadTextureFromRgba("ArtistHub.Banner", pixels, (uint32_t)w, (uint32_t)h);
        sImage.texture = gui->GetTextureByName("ArtistHub.Banner");
        sImage.width = (float)w;
        sImage.height = (float)h;
    }
    stbi_image_free(pixels);
    return sImage;
}

Ship::TextStyle ReadStyle(const char* prefix) {
    const std::string p = prefix;
    auto f = [&](const char* name, float def) { return CVarGetFloat((p + "." + name).c_str(), def); };
    auto colour = [&](const char* name, Color_RGBA8 def) {
        const Color_RGBA8 c = CVarGetColor((p + "." + name).c_str(), def);
        return ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
    };
    Ship::TextStyle s;
    s.color = colour("Colour", { 255, 255, 255, 255 });
    s.shadow = CVarGetInteger((p + ".Shadow").c_str(), 0) != 0;
    s.shadowColor = colour("ShadowColour", { 0, 0, 0, 190 });
    // Distance (thousandths of an em) and angle (degrees, 0 = right, 90 = down).
    const float dist = f("ShadowDistance", 50.0f) / 1000.0f;
    const float angle = f("ShadowAngle", 45.0f) * 3.14159265f / 180.0f;
    s.shadowOffset = ImVec2(std::cos(angle) * dist, std::sin(angle) * dist);
    s.shadowSoftness = f("ShadowSoftness", 0.0f) / 1000.0f;
    s.kerning = f("Kerning", 100.0f) / 100.0f;
    s.tracking = f("Tracking", 0.0f) / 1000.0f;
    s.leading = f("Leading", 100.0f) / 100.0f;
    s.baseline = f("Baseline", 0.0f) / 1000.0f;
    return s;
}

} // namespace TitleFonts
