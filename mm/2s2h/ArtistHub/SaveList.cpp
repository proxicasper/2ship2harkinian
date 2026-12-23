#include "SaveList.h"
#include "SaveSlots.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <libultraship/libultraship.h>
#include <fast/resource/type/Texture.h>
#include <fast/resource/ResourceType.h>
#include <stb_image.h>

extern "C" void Gfx_TextureCacheDelete(const uint8_t* texAddr); // BenPort.cpp

namespace {

// The picture's pixels per page unit, so it stays sharp on big screens.
constexpr int kPictureDetail = 6;

struct Entry {
    std::string place, when;
    const void* picture = nullptr;
};
std::vector<Entry> sEntries;

struct Rgba {
    std::vector<uint8_t> pixels;
    int width = 0, height = 0;
};

Rgba ReadPng(const std::filesystem::path& file) {
    Rgba image;
    int channels = 0;
    stbi_uc* pixels = stbi_load(file.string().c_str(), &image.width, &image.height, &channels, 4);
    if (pixels == nullptr) {
        return {};
    }
    image.pixels.assign(pixels, pixels + (size_t)image.width * image.height * 4);
    stbi_image_free(pixels);
    return image;
}

// `image` cut to the shape of a `width` x `height` box from its middle, and shrunk (averaging) to fill it.
std::vector<uint8_t> FitInto(const Rgba& image, int width, int height) {
    const float boxShape = (float)width / height, imageShape = (float)image.width / image.height;
    float cutWidth = (float)image.width, cutHeight = (float)image.height;
    if (imageShape > boxShape) {
        cutWidth = image.height * boxShape;
    } else {
        cutHeight = image.width / boxShape;
    }
    const float left = (image.width - cutWidth) * 0.5f, top = (image.height - cutHeight) * 0.5f;
    const float step = cutWidth / width; // image pixels per box pixel
    std::vector<uint8_t> out((size_t)width * height * 4);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const int x0 = (int)(left + x * step), x1 = std::max(x0 + 1, (int)(left + (x + 1) * step));
            const int y0 = (int)(top + y * step), y1 = std::max(y0 + 1, (int)(top + (y + 1) * step));
            int sum[3] = {}, count = 0;
            for (int sy = y0; sy < std::min(y1, image.height); sy++) {
                for (int sx = x0; sx < std::min(x1, image.width); sx++) {
                    const uint8_t* p = &image.pixels[((size_t)sy * image.width + sx) * 4];
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    count++;
                }
            }
            uint8_t* o = &out[((size_t)y * width + x) * 4];
            for (int c = 0; c < 3; c++) {
                o[c] = (uint8_t)(count > 0 ? sum[c] / count : 0);
            }
            o[3] = 255;
        }
    }
    return out;
}

// Hands the renderer a picture drawn at SAVE_LIST_PICTURE_WIDTH x HEIGHT that has kPictureDetail times the pixels.
const void* Publish(int index, std::vector<uint8_t> rgba) {
    static std::map<int, std::string> sPaths; // display lists keep the path's pointer
    const std::string path = "artisthub/savelist/picture" + std::to_string(index);
    auto init = std::make_shared<Ship::ResourceInitData>();
    init->Path = path;
    init->Format = RESOURCE_FORMAT_BINARY;
    init->Type = static_cast<uint32_t>(Fast::ResourceType::Texture);
    init->IsCustom = true;
    auto texture = std::make_shared<Fast::Texture>(init);
    texture->Type = Fast::TextureType::RGBA32bpp;
    texture->Width = SAVE_LIST_PICTURE_WIDTH * kPictureDetail;
    texture->Height = SAVE_LIST_PICTURE_HEIGHT * kPictureDetail;
    texture->Flags = TEX_FLAG_LOAD_AS_RAW;
    texture->HByteScale = (float)kPictureDetail;
    texture->VPixelScale = (float)kPictureDetail;
    texture->mImageBuffer = std::make_shared<std::vector<char>>(rgba.begin(), rgba.end());
    texture->ImageData = reinterpret_cast<uint8_t*>(texture->mImageBuffer->data());
    texture->ImageDataSize = (uint32_t)texture->mImageBuffer->size();
    if (auto last = sPaths.find(index); last != sPaths.end()) {
        Gfx_TextureCacheDelete(reinterpret_cast<const uint8_t*>(last->second.c_str())); // the slot's last picture
    }
    // Takes the place of the slot's last picture, which is then freed.
    Ship::Context::GetRawInstance()->GetResourceManager()->CacheExternalResource(path, texture);
    return (sPaths[index] = "__OTR__" + path).c_str();
}

const void* MakePicture(int index, const SaveSlots::Slot& slot) {
    if (slot.picture.empty()) {
        return nullptr;
    }
    const Rgba image = ReadPng(slot.picture);
    if (image.pixels.empty()) {
        return nullptr;
    }
    return Publish(index, FitInto(image, SAVE_LIST_PICTURE_WIDTH * kPictureDetail,
                                  SAVE_LIST_PICTURE_HEIGHT * kPictureDetail));
}

// Autosaves say so in place of the year ("2026-"), as the line has room for no more.
std::string When(const SaveSlots::Slot& slot) {
    constexpr size_t kYear = 5;
    return slot.autosave && slot.savedAt.size() > kYear ? "Autosave  " + slot.savedAt.substr(kYear) : slot.savedAt;
}

const Entry* EntryAt(int index) {
    return index >= 0 && index < (int)sEntries.size() ? &sEntries[index] : nullptr;
}

} // namespace

extern "C" int SaveList_Refresh(void) {
    sEntries.clear();
    const std::vector<SaveSlots::Slot> slots = SaveSlots::List();
    for (int i = 0; i < (int)slots.size() && i < SAVE_LIST_MOST; i++) {
        sEntries.push_back({ slots[i].location.empty() ? "Somewhere" : slots[i].location, When(slots[i]),
                             MakePicture(i, slots[i]) });
    }
    return (int)sEntries.size();
}

extern "C" int SaveList_Count(void) {
    return (int)sEntries.size();
}

extern "C" const char* SaveList_Place(int index) {
    const Entry* entry = EntryAt(index);
    return entry != nullptr ? entry->place.c_str() : "";
}

extern "C" const char* SaveList_When(int index) {
    const Entry* entry = EntryAt(index);
    return entry != nullptr ? entry->when.c_str() : "";
}

extern "C" const void* SaveList_Picture(int index) {
    const Entry* entry = EntryAt(index);
    return entry != nullptr ? entry->picture : nullptr;
}
