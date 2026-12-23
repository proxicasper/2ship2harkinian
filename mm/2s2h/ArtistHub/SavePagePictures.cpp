#include "SavePagePictures.h"
#include "PauseTitles.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

// How much of a pixel at (x, y) a shape covers, 0 to 1. Coordinates are in game pixels; `pixel` is how big one of
// the picture's pixels is in them (1 at the game's size, smaller for an HD texture pack), for smooth edges.
using Cover = std::function<float(float x, float y, float pixel)>;

// An edge `distance` game pixels inside a shape (negative outside), smoothed over one of the picture's pixels.
float Edge(float distance, float pixel) {
    return std::clamp(distance / pixel + 0.5f, 0.0f, 1.0f);
}

// A white picture `width` x `height` game pixels: IA8 at the game's size, or raw RGBA at an HD pack's size.
const void* Make(const std::string& name, int width, int height, const Cover& cover) {
    static std::map<std::string, std::vector<uint8_t>> sPixels; // the game's size: the renderer reads them from here
    static std::map<std::string, const void*> sMade;
    const int scale = PauseTitles_HdScale();
    const std::string key = name + "_" + std::to_string(scale);
    if (auto found = sMade.find(key); found != sMade.end()) {
        return found->second;
    }

    const int w = width * scale, h = height * scale;
    const float pixel = 1.0f / scale;
    std::vector<uint8_t> pixels((size_t)w * h * (scale > 1 ? 4 : 1));
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float c = std::clamp(cover((x + 0.5f) * pixel, (y + 0.5f) * pixel, pixel), 0.0f, 1.0f);
            const size_t i = (size_t)y * w + x;
            if (scale > 1) {
                pixels[i * 4 + 0] = pixels[i * 4 + 1] = pixels[i * 4 + 2] = 255;
                pixels[i * 4 + 3] = (uint8_t)std::lround(c * 255.0f);
            } else {
                pixels[i] = (uint8_t)(0xF0 | (uint8_t)std::lround(c * 15.0f)); // white, coverage as alpha
            }
        }
    }

    const void* made = nullptr;
    if (scale > 1) {
        made = PauseTitles_PublishHd("savepage_" + key, std::move(pixels), w, h);
    } else {
        made = (sPixels[key] = std::move(pixels)).data();
    }
    return sMade[key] = made;
}

// How far (x, y) is inside a box with rounded corners (positive inside), in game pixels.
float InsideRoundedBox(float x, float y, float width, float height, float radius) {
    const float dx = std::max(std::fabs(x - width * 0.5f) - (width * 0.5f - radius), 0.0f);
    const float dy = std::max(std::fabs(y - height * 0.5f) - (height * 0.5f - radius), 0.0f);
    return radius - std::hypot(dx, dy);
}

} // namespace

extern "C" const void* SavePagePictures_Dot(void) {
    constexpr float kMiddle = SAVE_PAGE_DOT_SIZE * 0.5f;
    return Make("dot", SAVE_PAGE_DOT_SIZE, SAVE_PAGE_DOT_SIZE, [](float x, float y, float pixel) {
        return Edge(kMiddle - 0.5f - std::hypot(x - kMiddle, y - kMiddle), pixel);
    });
}

// A box with a thin rounded outline, a soft glow and a faint fill, `width` x `height` with room for the glow around it.
static const void* MakeFrame(const std::string& name, int width, int height) {
    constexpr float kRoom = SAVE_PAGE_FRAME_GLOW_ROOM;
    constexpr float kRadius = 4.0f, kLine = 1.25f; // game pixels
    constexpr float kGlowWidth = 1.6f, kGlowStrength = 0.35f, kFill = 0.08f;
    const float boxWidth = width - 2 * kRoom, boxHeight = height - 2 * kRoom;
    return Make(name, width, height, [=](float x, float y, float pixel) {
        const float inside = InsideRoundedBox(x - kRoom, y - kRoom, boxWidth, boxHeight, kRadius);
        const float line = Edge(std::min(inside, kLine - inside), pixel); // along the box's edge
        const float fromLine = std::fabs(inside - kLine * 0.5f);
        const float glow = kGlowStrength * std::exp(-fromLine * fromLine / (2.0f * kGlowWidth * kGlowWidth));
        const float fill = kFill * Edge(inside, pixel); // a faint light inside
        return std::max({ line, glow, fill });
    });
}

extern "C" const void* SavePagePictures_Frame(void) {
    return MakeFrame("frame", SAVE_PAGE_FRAME_WIDTH, SAVE_PAGE_FRAME_HEIGHT);
}

extern "C" const void* SavePagePictures_RowFrame(void) {
    return MakeFrame("rowframe", SAVE_PAGE_ROW_FRAME_WIDTH, SAVE_PAGE_ROW_FRAME_HEIGHT);
}
