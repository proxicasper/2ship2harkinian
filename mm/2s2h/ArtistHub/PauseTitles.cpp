#include "PauseTitles.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <libultraship/libultraship.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include <libultraship/bridge/resourcebridge.h>
#include <fast/resource/type/Texture.h>
#include <fast/resource/ResourceType.h>
#include <ship/window/gui/resource/Font.h>
#include <ship/window/gui/resource/FontFactory.h>

// A private copy of stb_truetype, for the letters.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>

extern "C" char* ResourceMgr_LoadTexOrDListByName(const char* filePath);

namespace {

constexpr const char* kFontPath = "fonts/LinBiolinum_Bd.otf";     // like the game's own lettering
constexpr const char* kHdFontPath = "fonts/PatrickHand-Regular.ttf"; // like an HD texture pack's hand-drawn words

// ---- How the game's own titles look (measured from its pictures) -----------------------------------------------

// Page titles: an 80x32 IA8 strip, dark capitals 11 pixels tall standing on row 17, centred on column 44.
struct StripLook {
    int width = 80, height = 32;
    float capHeight = 11.0f, baseline = 17.0f, centre = 44.0f;
    int writingTop = 4, writingBottom = 18; // rows that may hold writing, rubbed out before the new title
    int clearLeft = 22, clearRight = 62;    // the strip is clear stone left and right of these columns
    uint8_t ink = 0;                        // the letters' intensity (of 15)
    // At an HD texture pack's size, matching MM Reloaded's titles: near-black letters with a soft shadow.
    const char* hdFont = kFontPath;
    uint8_t hdInk = 29;          // grey level (of 255)
    float hdShadowOffset = 0.5f; // down and right, in game pixels
    float hdShadowBlur = 0.5f;   // in game pixels
    float hdShadowDarkness = 0.5f;
};
constexpr StripLook kStrip;

// "To <page>" labels: 128x16 IA4, white letters 9 pixels tall standing on row 12, centred, with a black edge.
struct LabelLook {
    int width = 128, height = 16;
    float capHeight = 9.0f, baseline = 12.0f, centre = 64.0f;
    float letterFrom = 0.2f; // coverage from which a pixel is part of a letter
    // At an HD texture pack's size:
    float hdEdge = 1.0f;                // the black edge's width, in game pixels
    float hdCapHeight = 9.0f, hdBaseline = 12.0f;
    float hdBolder = 0.0f;              // how much thicker the letters are drawn, in game pixels
    const char* hdFont = kFontPath;
    float left = -1.0f; // when 0 or more, the text starts at this column instead of being centred on `centre`
};
constexpr LabelLook kLabel;
// The A button's words ("Dash"): 48x16. At an HD pack's size they copy MM Reloaded's "Dive": hand-drawn letters
// 10 pixels tall on row 13, about 1.5 pixels thick, with a 1.75 pixel black edge.
constexpr LabelLook kActionWord = { 48, 16, 9.0f, 12.0f, 24.0f, 0.2f, 1.75f, 10.0f, 13.0f, 0.4f, kHdFontPath };

// ---- Writing --------------------------------------------------------------------------------------------------

// A font shipped in 2ship.o2r, read once (nullptr when it's missing).
const stbtt_fontinfo* LoadFont(const std::string& path) {
    struct Loaded {
        stbtt_fontinfo info;
        std::shared_ptr<Ship::Font> font; // keeps the font's bytes alive
    };
    static std::map<std::string, Loaded> sLoaded;
    auto found = sLoaded.find(path);
    if (found == sLoaded.end()) {
        Loaded loaded{};
        auto init = std::make_shared<Ship::ResourceInitData>();
        init->Format = RESOURCE_FORMAT_BINARY;
        init->Type = static_cast<uint32_t>(RESOURCE_TYPE_FONT);
        init->ResourceVersion = 0;
        init->Path = path;
        auto font = std::static_pointer_cast<Ship::Font>(
            Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(path, false, init));
        if (font != nullptr && font->Data != nullptr) {
            const auto* data = reinterpret_cast<const unsigned char*>(font->Data);
            if (stbtt_InitFont(&loaded.info, data, stbtt_GetFontOffsetForIndex(data, 0))) {
                loaded.font = font;
            }
        }
        found = sLoaded.emplace(path, loaded).first;
    }
    return found->second.font != nullptr ? &found->second.info : nullptr;
}

// How much of each pixel the text covers (0 to 1), `width` x `height`, capitals `capHeight` tall on `baseline`,
// centred on column `centre`. All zero when the font is missing.
std::vector<float> Write(const std::string& text, int width, int height, float capHeight, float baseline,
                         float centre,
                         const char* fontPath = kFontPath, float left = -1.0f) {
    std::vector<float> cover((size_t)width * height, 0.0f);
    const stbtt_fontinfo* font = LoadFont(fontPath);
    if (font == nullptr || text.empty()) {
        return cover;
    }
    int x0, y0, x1, y1;
    stbtt_GetCodepointBox(font, 'H', &x0, &y0, &x1, &y1);
    const float scale = capHeight / std::max(1, y1 - y0);

    float textWidth = 0.0f;
    for (size_t i = 0; i < text.size(); i++) {
        int advance, bearing;
        stbtt_GetCodepointHMetrics(font, text[i], &advance, &bearing);
        textWidth += advance * scale;
        if (i + 1 < text.size()) {
            textWidth += stbtt_GetCodepointKernAdvance(font, text[i], text[i + 1]) * scale;
        }
    }

    float penX = left >= 0.0f ? left : centre - textWidth * 0.5f;
    for (size_t i = 0; i < text.size(); i++) {
        int advance, bearing, w, h, ox, oy;
        stbtt_GetCodepointHMetrics(font, text[i], &advance, &bearing);
        const float shift = penX - std::floor(penX);
        unsigned char* glyph =
            stbtt_GetCodepointBitmapSubpixel(font, scale, scale, shift, 0.0f, text[i], &w, &h, &ox, &oy);
        const int left = (int)std::floor(penX) + ox, top = (int)std::lround(baseline) + oy;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int px = left + x, py = top + y;
                if (px >= 0 && px < width && py >= 0 && py < height) {
                    float& c = cover[(size_t)py * width + px];
                    c = std::min(1.0f, c + glyph[y * w + x] / 255.0f);
                }
            }
        }
        stbtt_FreeBitmap(glyph, nullptr);
        penX += advance * scale;
        if (i + 1 < text.size()) {
            penX += stbtt_GetCodepointKernAdvance(font, text[i], text[i + 1]) * scale;
        }
    }
    return cover;
}

// ---- Title strips (IA8: intensity in the high 4 bits, alpha in the low) -------------------------------------------

uint8_t Intensity(uint8_t ia8) {
    return ia8 >> 4;
}

uint8_t WithIntensity(uint8_t ia8, int intensity) {
    return (uint8_t)((std::clamp(intensity, 0, 15) << 4) | (ia8 & 0x0F));
}

// Covers the old writing with stone from either side of it, fading from the left's into the right's.
void RubOut(std::vector<uint8_t>& strip) {
    const int span = kStrip.clearRight - kStrip.clearLeft;
    const int rightWidth = kStrip.width - kStrip.clearRight;
    for (int y = kStrip.writingTop; y <= kStrip.writingBottom; y++) {
        uint8_t* row = &strip[(size_t)y * kStrip.width];
        for (int x = kStrip.clearLeft; x < kStrip.clearRight; x++) {
            const int step = x - kStrip.clearLeft;
            const float t = (float)step / span;
            const uint8_t left = row[step % kStrip.clearLeft];
            const uint8_t right = row[kStrip.clearRight + step % rightWidth];
            row[x] = WithIntensity(row[x], (int)std::lround(Intensity(left) * (1.0f - t) + Intensity(right) * t));
        }
    }
}

// Texture packs replace the strip with a bigger RGBA picture: average each block of it down to one IA8 pixel.
std::vector<uint8_t> ShrinkRgbaToStrip(const Fast::Texture& texture) {
    std::vector<uint8_t> strip((size_t)kStrip.width * kStrip.height, 0);
    const int blockW = texture.Width / kStrip.width, blockH = texture.Height / kStrip.height;
    for (int y = 0; y < kStrip.height; y++) {
        for (int x = 0; x < kStrip.width; x++) {
            float grey = 0.0f, alpha = 0.0f;
            for (int by = 0; by < blockH; by++) {
                const uint8_t* rgba = &texture.ImageData[(((size_t)(y * blockH + by) * texture.Width) + x * blockW) * 4];
                for (int bx = 0; bx < blockW; bx++, rgba += 4) {
                    grey += 0.299f * rgba[0] + 0.587f * rgba[1] + 0.114f * rgba[2];
                    alpha += rgba[3];
                }
            }
            const float pixels = (float)(blockW * blockH) * 17.0f; // 255 / 15 = 17 per 4-bit step
            strip[(size_t)y * kStrip.width + x] =
                (uint8_t)(std::lround(grey / pixels) << 4 | std::lround(alpha / pixels));
        }
    }
    return strip;
}

// The game's strip as 80x32 IA8, whether it is the game's own or a texture pack's bigger replacement.
std::vector<uint8_t> LoadStrip(const char* gameStrip) {
    const size_t size = (size_t)kStrip.width * kStrip.height;
    auto texture = std::dynamic_pointer_cast<Fast::Texture>(ResourceLoad(gameStrip));
    if (texture == nullptr || texture->ImageData == nullptr) {
        return std::vector<uint8_t>(size, 0);
    }
    const bool rgba = (texture->Flags & TEX_FLAG_LOAD_AS_RAW) || texture->Type == Fast::TextureType::RGBA32bpp;
    const bool bigEnough = texture->Width >= kStrip.width && texture->Height >= kStrip.height;
    if (rgba && bigEnough && texture->ImageDataSize >= (size_t)texture->Width * texture->Height * 4) {
        return ShrinkRgbaToStrip(*texture);
    }
    if (texture->Type == Fast::TextureType::GrayscaleAlpha8bpp && texture->ImageDataSize >= size) {
        return std::vector<uint8_t>(texture->ImageData, texture->ImageData + size);
    }
    return std::vector<uint8_t>(size, 0);
}

std::vector<uint8_t> MakeStrip(const char* gameStrip, const std::string& title) {
    std::vector<uint8_t> strip = LoadStrip(gameStrip);
    RubOut(strip);
    const std::vector<float> cover =
        Write(title, kStrip.width, kStrip.height, kStrip.capHeight, kStrip.baseline, kStrip.centre);
    for (size_t i = 0; i < strip.size(); i++) {
        const float stone = Intensity(strip[i]);
        strip[i] = WithIntensity(strip[i], (int)std::lround(stone + (kStrip.ink - stone) * cover[i]));
    }
    return strip;
}

// ---- "To <page>" labels (IA4: 3 bits of intensity, then 1 bit of alpha) ------------------------------------------

std::vector<uint8_t> MakeLabel(const std::string& label, const LabelLook& look = kLabel) {
    const int w = look.width, h = look.height;
    const std::vector<float> cover =
        Write(label, w, h, look.capHeight, look.baseline, look.centre, kFontPath, look.left);
    auto letter = [&](int x, int y) {
        return x >= 0 && x < w && y >= 0 && y < h && cover[(size_t)y * w + x] >= look.letterFrom;
    };
    auto nearLetter = [&](int x, int y) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (letter(x + dx, y + dy)) {
                    return true;
                }
            }
        }
        return false;
    };
    std::vector<uint8_t> packed((size_t)w * h / 2, 0);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t nibble = 0; // nothing
            if (letter(x, y)) {
                nibble = (uint8_t)((std::clamp((int)std::lround(cover[(size_t)y * w + x] * 7), 4, 7) << 1) | 1);
            } else if (nearLetter(x, y)) {
                nibble = 1; // the black edge
            }
            uint8_t& byte = packed[((size_t)y * w + x) / 2];
            byte |= (x % 2 == 0) ? (uint8_t)(nibble << 4) : nibble;
        }
    }
    return packed;
}

// ---- HD texture packs ------------------------------------------------------------------------------------------
// A pack replaces a game picture with a raw RGBA one `scale` times bigger. With "Match HD Texture Pack" on, titles
// and labels are made at that size too, on the pack's own picture, and handed to the renderer like the pack's.

constexpr const char* kMatchHdCVar = "gArtistHub.MatchHdTextures";

struct PackPicture {
    std::shared_ptr<Fast::Texture> texture;
    int scale = 1; // 1: no usable HD replacement
};

// The pack's replacement for `gamePicture` (`width` x `height` in the game), when it is a raw RGBA one that is a
// whole number of times bigger.
PackPicture FindPackPicture(const char* gamePicture, int width, int height) {
    auto texture = std::dynamic_pointer_cast<Fast::Texture>(ResourceLoad(gamePicture));
    if (texture == nullptr || texture->ImageData == nullptr || !(texture->Flags & TEX_FLAG_LOAD_AS_RAW)) {
        return {};
    }
    const int scale = texture->Width / width;
    const bool whole = scale > 1 && texture->Width == width * scale && texture->Height == height * scale;
    if (!whole || texture->ImageDataSize < (size_t)texture->Width * texture->Height * 4) {
        return {};
    }
    return { texture, scale };
}

uint8_t Mix(uint8_t from, uint8_t to, float t) {
    return (uint8_t)std::lround(from + (to - from) * t);
}

// `cover` moved `by` pixels down and right.
std::vector<float> Shifted(const std::vector<float>& cover, int width, int height, int by) {
    std::vector<float> shifted(cover.size(), 0.0f);
    for (int y = by; y < height; y++) {
        for (int x = by; x < width; x++) {
            shifted[(size_t)y * width + x] = cover[(size_t)(y - by) * width + (x - by)];
        }
    }
    return shifted;
}

// The average over a square `radius` pixels around each pixel.
std::vector<float> Blur(const std::vector<float>& cover, int width, int height, int radius) {
    std::vector<float> across(cover.size(), 0.0f), blurred(cover.size(), 0.0f);
    const float count = (float)(2 * radius + 1);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            float sum = 0.0f;
            for (int dx = -radius; dx <= radius; dx++) {
                sum += cover[(size_t)y * width + std::clamp(x + dx, 0, width - 1)];
            }
            across[(size_t)y * width + x] = sum / count;
        }
    }
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            float sum = 0.0f;
            for (int dy = -radius; dy <= radius; dy++) {
                sum += across[(size_t)std::clamp(y + dy, 0, height - 1) * width + x];
            }
            blurred[(size_t)y * width + x] = sum / count;
        }
    }
    return blurred;
}

// One colour channel of an RGBA picture, as floats.
std::vector<float> Channel(const std::vector<uint8_t>& rgba, int channel) {
    std::vector<float> values(rgba.size() / 4);
    for (size_t i = 0; i < values.size(); i++) {
        values[i] = rgba[i * 4 + channel];
    }
    return values;
}

// The pack's stone is lighter in the middle than at the sides, so stone copied in from the sides would show as a
// box. Each pixel of the box gets the grain of the stone either side of it (its difference from the local average,
// kept as strong when two are blended) on top of a brightness blended smoothly in from the stone around the box.
void RubOutHd(std::vector<uint8_t>& rgba, int width, int height, int scale) {
    const int x0 = kStrip.clearLeft * scale, x1 = kStrip.clearRight * scale - 1;
    const int y0 = kStrip.writingTop * scale, y1 = (kStrip.writingBottom + 1) * scale - 1;
    const int rightWidth = width - x1 - 1;
    for (int c = 0; c < 3; c++) {
        const std::vector<float> stone = Channel(rgba, c);
        const std::vector<float> average = Blur(stone, width, height, 2 * scale);
        auto at = [&](const std::vector<float>& values, int x, int y) { return values[(size_t)y * width + x]; };
        // The brightness around the box: its edges just outside it, and its corners.
        const float topLeft = at(average, x0 - 1, y0 - 1), topRight = at(average, x1 + 1, y0 - 1);
        const float bottomLeft = at(average, x0 - 1, y1 + 1), bottomRight = at(average, x1 + 1, y1 + 1);
        for (int y = y0; y <= y1; y++) {
            const float v = (float)(y - y0 + 1) / (y1 - y0 + 2);
            for (int x = x0; x <= x1; x++) {
                const float u = (float)(x - x0 + 1) / (x1 - x0 + 2);
                const float brightness = (1 - u) * at(average, x0 - 1, y) + u * at(average, x1 + 1, y) +
                                         (1 - v) * at(average, x, y0 - 1) + v * at(average, x, y1 + 1) -
                                         ((1 - u) * (1 - v) * topLeft + u * (1 - v) * topRight +
                                          (1 - u) * v * bottomLeft + u * v * bottomRight);
                const int step = x - x0;
                const int fromLeft = step % x0, fromRight = x1 + 1 + step % rightWidth;
                const float leftGrain = at(stone, fromLeft, y) - at(average, fromLeft, y);
                const float rightGrain = at(stone, fromRight, y) - at(average, fromRight, y);
                const float grain = (leftGrain * (1 - u) + rightGrain * u) / std::sqrt((1 - u) * (1 - u) + u * u);
                rgba[((size_t)y * width + x) * 4 + c] = (uint8_t)std::clamp((int)std::lround(brightness + grain), 0, 255);
            }
        }
    }
}

// MakeStrip at the pack's size: its stone rubbed out, then the title in sharp letters with a soft shadow.
std::vector<uint8_t> MakeHdStrip(const PackPicture& pack, const std::string& title) {
    const Fast::Texture& texture = *pack.texture;
    const int s = pack.scale, width = texture.Width, height = texture.Height;
    std::vector<uint8_t> rgba(texture.ImageData, texture.ImageData + (size_t)width * height * 4);
    RubOutHd(rgba, width, height, s);

    const std::vector<float> cover =
        Write(title, width, height, kStrip.capHeight * s, kStrip.baseline * s, kStrip.centre * s, kStrip.hdFont);
    const int offset = (int)std::lround(kStrip.hdShadowOffset * s);
    const std::vector<float> shadow =
        Blur(Shifted(cover, width, height, offset), width, height, (int)std::lround(kStrip.hdShadowBlur * s));
    for (size_t i = 0; i < cover.size(); i++) {
        for (int c = 0; c < 3; c++) {
            const uint8_t shaded = Mix(rgba[i * 4 + c], 0, shadow[i] * kStrip.hdShadowDarkness);
            rgba[i * 4 + c] = Mix(shaded, kStrip.hdInk, cover[i]);
        }
    }
    return rgba;
}

// The largest value within `radius` pixels of each pixel (a disc, so edges stay round), for the labels' black edge.
std::vector<float> Spread(const std::vector<float>& cover, int width, int height, int radius) {
    std::vector<std::pair<int, int>> disc;
    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) {
            if (dx * dx + dy * dy <= radius * radius) {
                disc.push_back({ dx, dy });
            }
        }
    }
    std::vector<float> spread(cover.size(), 0.0f);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const float here = cover[(size_t)y * width + x];
            if (here <= 0.0f) {
                continue;
            }
            for (const auto& [dx, dy] : disc) { // pushes this pixel's coverage out to its neighbours
                const int nx = x + dx, ny = y + dy;
                if (nx >= 0 && nx < width && ny >= 0 && ny < height) {
                    float& there = spread[(size_t)ny * width + nx];
                    there = std::max(there, here);
                }
            }
        }
    }
    return spread;
}

// MakeLabel at `scale` times the size: smooth white letters on a smooth black edge, as RGBA.
std::vector<uint8_t> MakeHdLabel(int scale, const std::string& label, const LabelLook& look = kLabel) {
    const int width = look.width * scale, height = look.height * scale;
    std::vector<float> cover = Write(label, width, height, look.hdCapHeight * scale, look.hdBaseline * scale,
                                     look.centre * scale, look.hdFont, look.left >= 0.0f ? look.left * scale : -1.0f);
    cover = Spread(cover, width, height, (int)std::lround(look.hdBolder * scale));
    const std::vector<float> edge = Spread(cover, width, height, (int)std::lround(look.hdEdge * scale));
    std::vector<uint8_t> rgba(cover.size() * 4, 0);
    for (size_t i = 0; i < cover.size(); i++) {
        const uint8_t white = (uint8_t)std::lround(255.0f * std::min(1.0f, cover[i] / std::max(0.01f, edge[i])));
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = white;
        rgba[i * 4 + 3] = (uint8_t)std::lround(255.0f * edge[i]);
    }
    return rgba;
}

// Hands `rgba` to the renderer as a texture shaped like the pack's `like`, and returns the path display lists use.
// `width` x `height` pixels in `rgba`; 0 for the size of `like`.
const char* PublishHd(const std::string& name, const Fast::Texture& like, std::vector<uint8_t> rgba, uint32_t width = 0,
                      uint32_t height = 0) {
    static std::map<std::string, std::string> sPaths; // display lists keep the path's pointer
    const std::string path = "artisthub/pause/" + name;
    auto init = std::make_shared<Ship::ResourceInitData>(); // the renderer reads the texture's path from here
    init->Path = path;
    init->Format = RESOURCE_FORMAT_BINARY;
    init->Type = static_cast<uint32_t>(Fast::ResourceType::Texture);
    init->IsCustom = true;
    auto texture = std::make_shared<Fast::Texture>(init);
    texture->Type = like.Type;
    texture->Width = width != 0 ? width : like.Width;
    texture->Height = height != 0 ? height : like.Height;
    texture->Flags = like.Flags;
    texture->HByteScale = like.HByteScale;
    texture->VPixelScale = like.VPixelScale;
    texture->mImageBuffer = std::make_shared<std::vector<char>>(rgba.begin(), rgba.end());
    texture->ImageData = reinterpret_cast<uint8_t*>(texture->mImageBuffer->data());
    texture->ImageDataSize = (uint32_t)texture->mImageBuffer->size();
    Ship::Context::GetRawInstance()->GetResourceManager()->CacheExternalResource(path, texture);
    return (sPaths[name] = "__OTR__" + path).c_str();
}

// Which pictures to make: the game's own, a texture pack's shrunk down to the game's size, or the pack's at full size.
std::string PictureMode() {
    if (!Ship::Context::GetRawInstance()->GetResourceManager()->IsAltAssetsEnabled()) {
        return "game";
    }
    return CVarGetInteger(kMatchHdCVar, 0) ? "hd" : "pack";
}

// Every picture made, kept for the whole game (the renderer refers to them by address).
template <typename Make> const void* Remember(const std::string& key, Make make) {
    static std::map<std::string, const void*> sMade;
    static std::map<std::string, std::vector<uint8_t>> sPixels;
    auto found = sMade.find(key);
    if (found == sMade.end()) {
        found = sMade.emplace(key, make(sPixels[key])).first;
    }
    return found->second;
}

} // namespace

extern "C" const void* PauseTitles_TitleStrip(const char* strip, const char* title) {
    const std::string mode = PictureMode();
    const std::string name = "strip_" + std::string(title) + "_" + mode;
    return Remember(name, [&](std::vector<uint8_t>& pixels) -> const void* {
        if (mode == "hd") {
            if (const PackPicture pack = FindPackPicture(strip, kStrip.width, kStrip.height); pack.scale > 1) {
                return PublishHd(name, *pack.texture, MakeHdStrip(pack, title));
            }
        }
        pixels = MakeStrip(strip, title);
        return pixels.data();
    });
}

extern "C" const void* PauseTitles_ToLabel(const char* label, const char* likeLabel) {
    const std::string mode = PictureMode();
    const std::string name = "label_" + std::string(label) + "_" + mode;
    return Remember(name, [&](std::vector<uint8_t>& pixels) -> const void* {
        if (mode == "hd") {
            if (const PackPicture pack = FindPackPicture(likeLabel, kLabel.width, kLabel.height); pack.scale > 1) {
                return PublishHd(name, *pack.texture, MakeHdLabel(pack.scale, label));
            }
        }
        pixels = MakeLabel(label);
        return pixels.data();
    });
}

extern "C" const void* PauseTitles_ActionWord(const char* word, const char* likeWord) {
    const std::string mode = PictureMode();
    const std::string name = "action_" + std::string(word) + "_" + mode;
    return Remember(name, [&](std::vector<uint8_t>& pixels) -> const void* {
        if (mode == "hd") {
            if (const PackPicture pack = FindPackPicture(likeWord, kActionWord.width, kActionWord.height);
                pack.scale > 1) {
                return PublishHd(name, *pack.texture, MakeHdLabel(pack.scale, word, kActionWord));
            }
        }
        pixels = MakeLabel(word, kActionWord);
        return pixels.data();
    });
}

// "__OTR__do_action_static/gDoActionPutAwayENGTex" -> "Put Away"; empty for any other texture.
std::string ActionWordText(const std::string& path) {
    const std::string before = "do_action_static/gDoAction", after = "ENGTex";
    const size_t start = path.find(before);
    if (start == std::string::npos || path.size() < start + before.size() + after.size() ||
        path.compare(path.size() - after.size(), after.size(), after) != 0) {
        return "";
    }
    const std::string name = path.substr(start + before.size(), path.size() - after.size() - start - before.size());
    std::string text;
    for (char c : name) {
        if (std::isupper((unsigned char)c) && !text.empty()) {
            text += ' ';
        }
        text += c;
    }
    return text;
}

extern "C" const void* PauseTitles_RedrawnActionWord(const void* gameWord) {
    if (gameWord == nullptr || PictureMode() != "hd") {
        return gameWord;
    }
    const char* path = static_cast<const char*>(gameWord);
    const std::string text = ActionWordText(path);
    return text.empty() ? gameWord : PauseTitles_ActionWord(text.c_str(), path);
}

// One of the game's "To <page>" labels: its texture-pack replacement sets the size of HD words.
constexpr const char* kLikeLabel = "__OTR__icon_item_jpn_static/gPauseToMasksENGTex";

// Any words, `width` x 16; `left` < 0 centres them.
static const void* Word(const char* text, int width, float left) {
    const std::string mode = PictureMode();
    const std::string name = std::string(left >= 0.0f ? "leftword_" : "word_") + text + "_" + std::to_string(width) +
                             "_" + mode;
    return Remember(name, [&](std::vector<uint8_t>& pixels) -> const void* {
        LabelLook look = kLabel;
        look.width = width;
        look.centre = width * 0.5f;
        look.left = left;
        if (mode == "hd") {
            if (const PackPicture pack = FindPackPicture(kLikeLabel, kLabel.width, kLabel.height); pack.scale > 1) {
                return PublishHd(name, *pack.texture, MakeHdLabel(pack.scale, text, look), width * pack.scale,
                                 look.height * pack.scale);
            }
        }
        pixels = MakeLabel(text, look);
        return pixels.data();
    });
}

extern "C" const void* PauseTitles_Word(const char* text, int width) {
    return Word(text, width, -1.0f);
}

extern "C" const void* PauseTitles_LeftWord(const char* text, int width) {
    constexpr float kMargin = 2.0f; // room for the black edge
    return Word(text, width, kMargin);
}

int PauseTitles_HdScale() {
    static std::map<std::string, int> sScales; // per picture mode: looked up once
    const std::string mode = PictureMode();
    auto found = sScales.find(mode);
    if (found == sScales.end()) {
        const int scale = mode == "hd" ? FindPackPicture(kLikeLabel, kLabel.width, kLabel.height).scale : 1;
        found = sScales.emplace(mode, scale).first;
    }
    return found->second;
}

const void* PauseTitles_PublishHd(const std::string& name, std::vector<uint8_t> rgba, int width, int height) {
    const PackPicture pack = FindPackPicture(kLikeLabel, kLabel.width, kLabel.height);
    if (pack.scale <= 1) {
        return nullptr;
    }
    return PublishHd(name, *pack.texture, std::move(rgba), width, height);
}
