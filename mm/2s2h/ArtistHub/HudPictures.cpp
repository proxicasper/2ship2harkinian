#include "HudPictures.h"
#include "HudButtons.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <fmt/format.h>
#include <libultraship/libultraship.h>
#include <nlohmann/json.hpp>
#include <fast/interpreter.h>
#include <fast/resource/type/Texture.h>
#include <stb_image.h>
#include "2s2h/BenPort.h"

#if __has_include("thirdparty/nanosvg.h")
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "thirdparty/nanosvg.h"
#include "thirdparty/nanosvgrast.h"
#define HUB_SVG 1
#else
#define HUB_SVG 0
#endif

namespace fs = std::filesystem;

namespace {

constexpr const char* kManifest = ".originals.json"; // what Create wrote: name -> hash
constexpr const char* kReadMe = "Read Me.txt";

struct Found {
    fs::path path;
    fs::file_time_type time;
    bool changed = false; // not as Create wrote it
};

// One of the game's own HUD textures, while a player's picture stands in for it.
struct Swapped {
    std::shared_ptr<Fast::Texture> texture;
    Fast::TextureType type;
    uint16_t w, h;
    uint32_t flags;
    float across, down;
    std::shared_ptr<std::vector<char>> data;
    std::shared_ptr<std::vector<char>> own;
    fs::path from;
    fs::file_time_type time;
};

std::map<std::string, Found> sFound;     // by file: "Buttons/Xbox/A.png"
std::map<std::string, std::string> sWritten;
std::map<std::string, Swapped> sSwapped; // by resource
bool sManifestRead = false;

fs::path Root() {
    return Ship::Context::GetPathRelativeToAppDirectory("hud", appShortName);
}

std::vector<uint8_t> Bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
}

std::string Hash(const std::vector<uint8_t>& bytes) {
    uint64_t hash = 0xcbf29ce484222325ull; // FNV-1a
    for (uint8_t b : bytes) {
        hash = (hash ^ b) * 0x100000001b3ull;
    }
    return fmt::format("{:016x}", hash);
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return text;
}

void ReadManifest() {
    sManifestRead = true;
    sWritten.clear();
    std::ifstream in(Root() / kManifest);
    const auto json = nlohmann::json::parse(in, nullptr, false);
    if (json.is_object()) {
        for (const auto& [name, hash] : json.items()) {
            if (hash.is_string()) {
                sWritten[name] = hash.get<std::string>();
            }
        }
    }
}

void Scan() {
    if (!sManifestRead) {
        ReadManifest();
    }
    std::map<std::string, Found> now;
    std::error_code ec;
    const fs::path root = Root();
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::string type = Lower(it->path().extension().string());
        if (type != ".png" && type != ".svg") {
            continue;
        }
        const std::string name = it->path().lexically_relative(root).generic_string();
        Found found{ it->path(), it->last_write_time(ec) };
        const auto before = sFound.find(name);
        if (before != sFound.end() && before->second.time == found.time) {
            found.changed = before->second.changed;
        } else {
            const auto written = sWritten.find(name);
            found.changed = written == sWritten.end() || written->second != Hash(Bytes(it->path()));
        }
        now[name] = found;
    }
    sFound = std::move(now);
}

// ---------------------------------------------------------------------------------------------
// The game's own pictures.

struct Source {
    std::string resource; // "parameter_static/gRupeeCounterIconTex"
    std::string name;     // "Counters/Rupee Counter Icon"
};

// gRupeeCounterIconTex -> Rupee Counter Icon
std::string Words(std::string name) {
    if (name.size() > 1 && name[0] == 'g') {
        name = name.substr(1);
    }
    if (name.ends_with("Tex")) {
        name.resize(name.size() - 3);
    }
    std::string out;
    for (size_t i = 0; i < name.size(); i++) {
        const bool capital = std::isupper((unsigned char)name[i]), digit = std::isdigit((unsigned char)name[i]);
        const bool afterLower = i > 0 && std::islower((unsigned char)name[i - 1]);
        const bool afterDigit = i > 0 && std::isdigit((unsigned char)name[i - 1]);
        const bool startsWord = capital && i > 0 && i + 1 < name.size() && std::islower((unsigned char)name[i + 1]);
        if (i > 0 && ((capital && (afterLower || afterDigit || startsWord)) || (digit && !afterDigit))) {
            out += ' ';
        }
        out += name[i];
    }
    return out;
}

std::string GroupOf(const std::string& archiveFolder, const std::string& name) {
    const auto has = [&](const char* part) { return name.find(part) != std::string::npos; };
    if (archiveFolder == "icon_item_static_yar") {
        return has("ItemIcon") ? "Items" : "";
    }
    if (archiveFolder == "do_action_static" || has("TatlCUp")) {
        return "Action Words";
    }
    if (has("Heart")) {
        return "Hearts/Original";
    }
    if (has("ButtonBackground") || has("EmptyC") || has("EquippedItemOutline")) {
        return "Buttons/Original";
    }
    if (has("Clock")) {
        return "Clock";
    }
    if (has("MagicMeter")) {
        return "Magic";
    }
    if (has("gMap") || has("FairyMap")) {
        return "Map";
    }
    if (has("Ocarina")) {
        return "Ocarina";
    }
    if (has("Countdown") || has("PerfectLetter") || has("Archery") || has("Beaver") || has("Carrot") || has("Torch") ||
        has("SwordTraining") || has("PictoBox")) {
        return "Minigames";
    }
    if (has("Counter") || has("AmmoDigit") || has("StrayFairy")) {
        return "Counters";
    }
    return "Other";
}

const std::vector<Source>& Sources() {
    static std::vector<Source> sSources;
    if (!sSources.empty()) {
        return sSources;
    }
    auto archives = Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager();
    for (const char* folder : { "parameter_static", "icon_item_static_yar", "do_action_static" }) {
        auto files = archives->ListFiles(std::string(folder) + "/*");
        if (files == nullptr) {
            continue;
        }
        for (const std::string& file : *files) {
            const std::string name = file.substr(file.rfind('/') + 1);
            const std::string group = GroupOf(folder, name);
            if (name.ends_with("Tex") && !group.empty()) {
                sSources.push_back({ file, group + "/" + Words(name.starts_with("gItemIcon") ? "g" + name.substr(9) : name) });
            }
        }
    }
    std::sort(sSources.begin(), sSources.end(), [](const Source& a, const Source& b) { return a.name < b.name; });
    return sSources;
}

std::shared_ptr<Fast::Texture> LoadTexture(const std::string& path) {
    auto resource = Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(path);
    return std::dynamic_pointer_cast<Fast::Texture>(resource);
}

int BitsPerPixel(Fast::TextureType type) {
    switch (type) {
        case Fast::TextureType::RGBA32bpp:
            return 32;
        case Fast::TextureType::RGBA16bpp:
        case Fast::TextureType::GrayscaleAlpha16bpp:
            return 16;
        case Fast::TextureType::Grayscale8bpp:
        case Fast::TextureType::GrayscaleAlpha8bpp:
            return 8;
        case Fast::TextureType::Grayscale4bpp:
        case Fast::TextureType::GrayscaleAlpha4bpp:
            return 4;
        default:
            return 0;
    }
}

// Light-only pictures come out white with their light as alpha, so they can be painted over in colour.
bool Decode(const Fast::Texture& t, HudPictures::Image& out) {
    const int bits = BitsPerPixel(t.Type);
    const size_t count = (size_t)t.Width * t.Height;
    if (bits == 0 || count == 0 || t.ImageData == nullptr || t.ImageDataSize * 8ull < count * bits) {
        return false;
    }
    out.w = t.Width;
    out.h = t.Height;
    out.rgba.resize(count * 4);
    for (size_t i = 0; i < count; i++) {
        uint8_t* p = &out.rgba[i * 4];
        const uint8_t* d = t.ImageData + i * bits / 8;
        const int nibble = i % 2 == 0 ? d[0] >> 4 : d[0] & 15;
        switch (t.Type) {
            case Fast::TextureType::RGBA32bpp:
                memcpy(p, d, 4);
                break;
            case Fast::TextureType::RGBA16bpp: {
                const int v = d[0] << 8 | d[1];
                p[0] = (uint8_t)((v >> 11 & 31) * 255 / 31);
                p[1] = (uint8_t)((v >> 6 & 31) * 255 / 31);
                p[2] = (uint8_t)((v >> 1 & 31) * 255 / 31);
                p[3] = (v & 1) ? 255 : 0;
                break;
            }
            case Fast::TextureType::GrayscaleAlpha16bpp:
                p[0] = p[1] = p[2] = d[0];
                p[3] = d[1];
                break;
            case Fast::TextureType::GrayscaleAlpha8bpp:
                p[0] = p[1] = p[2] = (uint8_t)((d[0] >> 4) * 17);
                p[3] = (uint8_t)((d[0] & 15) * 17);
                break;
            case Fast::TextureType::GrayscaleAlpha4bpp:
                p[0] = p[1] = p[2] = (uint8_t)((nibble >> 1) * 255 / 7);
                p[3] = (nibble & 1) ? 255 : 0;
                break;
            case Fast::TextureType::Grayscale8bpp:
            case Fast::TextureType::Grayscale4bpp:
                p[0] = p[1] = p[2] = 255;
                p[3] = t.Type == Fast::TextureType::Grayscale8bpp ? d[0] : (uint8_t)(nibble * 17);
                break;
            default:
                break;
        }
    }
    return true;
}

void PutBack(Swapped& s) {
    Fast::Texture& t = *s.texture;
    t.Type = s.type;
    t.Width = s.w;
    t.Height = s.h;
    t.Flags = s.flags;
    t.HByteScale = s.across;
    t.VPixelScale = s.down;
    t.mImageBuffer = s.data;
    t.ImageData = reinterpret_cast<uint8_t*>(s.data->data());
    t.ImageDataSize = (uint32_t)s.data->size();
}

// Stands the player's picture in for the game's the way high-resolution texture packs do.
bool SwapIn(const std::string& resource, const Found& file) {
    auto texture = LoadTexture(resource);
    if (texture == nullptr || BitsPerPixel(texture->Type) == 0 || texture->ImageData == nullptr) {
        return false;
    }
    Fast::Texture& t = *texture;
    const int shownW = t.Width / std::max(t.HByteScale, 0.01f), shownH = t.Height / std::max(t.VPixelScale, 0.01f);
    HudPictures::Image image;
    if (!HudPictures::Load(file.path, std::min(shownH * 8, 512), image) || image.w > 4096 || image.h > 4096) {
        SPDLOG_ERROR("HUD picture couldn't be used: {}", file.path.string());
        return false;
    }
    Swapped s{ texture, t.Type, t.Width, t.Height, t.Flags, t.HByteScale, t.VPixelScale };
    s.data = std::make_shared<std::vector<char>>(t.ImageData, t.ImageData + t.ImageDataSize);
    if (!t.mImageBuffer) {
        delete[] t.ImageData;
    }
    // The line and row scales are against the picture the game asks for, in bytes across and rows down.
    const float line = (t.Flags & TEX_FLAG_LOAD_AS_RAW) ? t.Width * 4.0f / t.HByteScale : t.Width * BitsPerPixel(t.Type) / 8.0f;
    const float rows = (t.Flags & TEX_FLAG_LOAD_AS_RAW) ? t.Height / t.VPixelScale : t.Height;
    s.own = std::make_shared<std::vector<char>>(image.rgba.begin(), image.rgba.end());
    s.from = file.path;
    s.time = file.time;
    t.Type = Fast::TextureType::RGBA32bpp;
    t.Width = (uint16_t)image.w;
    t.Height = (uint16_t)image.h;
    t.Flags = TEX_FLAG_LOAD_AS_RAW;
    t.HByteScale = image.w * 4.0f / line;
    t.VPixelScale = image.h / rows;
    t.mImageBuffer = s.own;
    t.ImageData = reinterpret_cast<uint8_t*>(s.own->data());
    t.ImageDataSize = (uint32_t)s.own->size();
    sSwapped[resource] = std::move(s);
    return true;
}

} // namespace

fs::path HudPictures::Folder() {
    const fs::path root = Root();
    std::error_code ec;
    fs::create_directories(root, ec);
    return root;
}

fs::path HudPictures::Find(const std::string& name) {
    const Found* best = nullptr;
    for (const char* type : { ".png", ".svg", ".PNG", ".SVG" }) {
        const auto it = sFound.find(name + type);
        if (it != sFound.end() && it->second.changed && (best == nullptr || it->second.time > best->time)) {
            best = &it->second;
        }
    }
    return best != nullptr ? best->path : fs::path();
}

bool HudPictures::Load(const fs::path& path, int height, Image& out) {
    std::vector<uint8_t> bytes = Bytes(path);
    if (Lower(path.extension().string()) == ".svg") {
#if HUB_SVG
        bytes.push_back(0);
        NSVGimage* svg = nsvgParse(reinterpret_cast<char*>(bytes.data()), "px", 96.0f);
        if (svg == nullptr || svg->width <= 0 || svg->height <= 0) {
            nsvgDelete(svg);
            return false;
        }
        const float scale = height / svg->height;
        out.w = std::clamp((int)std::lround(svg->width * scale), 1, 4096);
        out.h = height;
        out.rgba.assign((size_t)out.w * out.h * 4, 0);
        NSVGrasterizer* raster = nsvgCreateRasterizer();
        nsvgRasterize(raster, svg, 0, 0, scale, out.rgba.data(), out.w, out.h, out.w * 4);
        nsvgDeleteRasterizer(raster);
        nsvgDelete(svg);
        return true;
#else
        return false;
#endif
    }
    int channels = 0;
    unsigned char* data =
        bytes.empty() ? nullptr : stbi_load_from_memory(bytes.data(), (int)bytes.size(), &out.w, &out.h, &channels, 4);
    if (data == nullptr) {
        return false;
    }
    out.rgba.assign(data, data + (size_t)out.w * out.h * 4);
    stbi_image_free(data);
    return true;
}

std::string HudPictures::Create() {
    const fs::path root = Folder();
    Scan();
    int made = 0, kept = 0, failed = 0;
    auto write = [&](const std::string& name, const Image& image) {
        const fs::path path = root / (name + ".png");
        std::error_code ec;
        if (fs::exists(path, ec)) {
            kept++;
            return;
        }
        fs::create_directories(path.parent_path(), ec);
        if (!HudButtons::SavePicture(path, image.w, image.h, image.rgba)) {
            failed++;
            return;
        }
        sWritten[name + ".png"] = Hash(Bytes(path));
        made++;
    };
    HudButtons::Originals(write);
    for (const Source& source : Sources()) {
        Image image;
        const auto swapped = sSwapped.find(source.resource);
        if (swapped != sSwapped.end()) {
            PutBack(swapped->second);
            sSwapped.erase(swapped); // Update brings it back
            gfx_texture_cache_clear();
        }
        auto texture = LoadTexture(source.resource);
        if (texture != nullptr && Decode(*texture, image)) {
            write(source.name, image);
        }
    }
    std::ofstream(root / kManifest) << nlohmann::json(sWritten).dump(1);
    std::ofstream(root / kReadMe)
        << "Every picture on the HUD, for replacing with your own.\n\n"
           "1. Open a picture in your image editor, or draw a new one.\n"
           "2. Save it here under exactly the same name, as a PNG"
#if HUB_SVG
           " or an SVG"
#endif
           ". Any size works; keep the shape.\n"
           "3. It shows up in the game within a couple of seconds.\n\n"
           "Pictures you haven't changed keep the game's own look. To go back to one, delete yours and press\n"
           "Create HUD Folder again.\n\n"
           "Buttons/Xbox, PlayStation, Nintendo and Keyboard are used with Modern Buttons, Hearts/Heart and\n"
           "Heart Empty with Modern Hearts. The Original folders hold the game's older ones.\n"
           "White pictures (numbers, words, the clock) are coloured by the game.\n";
    sFound.clear();
    Scan();
    if (failed > 0 || (made == 0 && kept == 0)) {
        return "Couldn't write to the hud folder next to the game.";
    }
    if (made == 0) {
        return "Everything is already there. Nothing was changed.";
    }
    return fmt::format("Wrote {} pictures{}.", made, kept > 0 ? fmt::format(" and left {} as they were", kept) : "");
}

void HudPictures::Update() {
    static auto sLast = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - sLast < std::chrono::milliseconds(1500)) {
        return;
    }
    sLast = now;
    std::error_code ec;
    if (!fs::is_directory(Root(), ec)) {
        sFound.clear();
        sManifestRead = false;
        if (sSwapped.empty()) {
            return;
        }
    } else {
        Scan();
    }
    static std::map<std::string, fs::file_time_type> sRefused; // pictures that can't be used, until they change
    bool changed = false;
    for (const Source& source : Sources()) {
        const fs::path file = Find(source.name);
        auto swapped = sSwapped.find(source.resource);
        if (file.empty() && swapped == sSwapped.end()) {
            continue;
        }
        const fs::file_time_type time = file.empty() ? fs::file_time_type{} : fs::last_write_time(file, ec);
        if (swapped != sSwapped.end()) {
            const Swapped& s = swapped->second;
            // The game may have loaded it afresh, as when texture packs are switched.
            const bool here = LoadTexture(source.resource) == s.texture && s.texture->mImageBuffer == s.own;
            if (here && s.from == file && s.time == time) {
                continue;
            }
            if (s.texture->mImageBuffer == s.own) {
                PutBack(swapped->second);
            }
            sSwapped.erase(swapped);
            changed = true;
        }
        if (!file.empty()) {
            const auto refused = sRefused.find(file.string());
            if (refused != sRefused.end() && refused->second == time) {
                continue;
            }
            if (SwapIn(source.resource, { file, time, true })) {
                changed = true;
            } else {
                sRefused[file.string()] = time;
            }
        }
    }
    if (changed) {
        gfx_texture_cache_clear();
    }
}
