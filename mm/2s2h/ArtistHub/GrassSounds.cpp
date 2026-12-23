#include "GrassSounds.h"
#include "PaintedGrass.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/type/Blob.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include <spdlog/spdlog.h>
#include "fast/Grass.h"

namespace {

using Samples = std::shared_ptr<const std::vector<int16_t>>; // one channel, at the game's 32000 a second

// Several sounds of the same thing.
struct Choice {
    std::vector<Samples> sounds;
    size_t last = SIZE_MAX; // the one picked last
};
struct PlantSounds {
    Choice brushes, rustles;
};
std::vector<PlantSounds> sPlants;  // in the order of GrassField::plants
std::vector<float> sPaint;         // for each of GrassField::cells: how much tall grass is there, 1: a whole cell

struct Voice {
    Samples samples;
    double at, pace;
    float left, right;
    double begin, end; // the piece of it that is played
    bool swish;        // a piece from the middle: starts with the step and dies away
};
constexpr size_t kMostVoices = 16;
std::mutex sVoicesMutex; // the game starts voices, the audio thread plays them
std::vector<Voice> sVoices;

// A plant's rustling: its recordings one after another, each fading into the next.
struct Rustle {
    struct Recording {
        Samples samples;
        size_t at, played, in, out; // in, out: how long its fades are
    };
    Choice choice;
    std::vector<Recording> playing; // one, or two while they fade
    float target[2] = {}, level[2] = {};
    bool leaving = false; // its scene is gone
};
std::vector<Rustle> sRustles; // sVoicesMutex; those not leaving are in the order of sPlants
u32 sSinceRustle = 0;         // samples played since the game last said how loud

// Any but the last one, so it never sounds like a machine.
Samples Pick(Choice& choice, std::minstd_rand& random) {
    const size_t count = choice.sounds.size();
    size_t pick = random() % count;
    if (pick == choice.last && count > 1) {
        pick = (pick + 1 + random() % (count - 1)) % count;
    }
    choice.last = pick;
    return choice.sounds[pick];
}

std::minstd_rand sRandom{ std::random_device{}() };       // the game's thread
std::minstd_rand sRustleRandom{ std::random_device{}() }; // the audio thread

// How hard it blows somewhere: as GRASS_WIND in gfx_opengl_postfx.cpp, so what is heard is what is seen.
float Fraction(float x) {
    return x - floorf(x);
}
float Chance(float x, float y) {
    float q[3] = { Fraction(x * 0.1031f), Fraction(y * 0.1031f), Fraction(x * 0.1031f) };
    const float d = q[0] * (q[1] + 33.33f) + q[1] * (q[2] + 33.33f) + q[2] * (q[0] + 33.33f);
    return Fraction((q[0] + q[1] + 2.0f * d) * (q[2] + d));
}
float Hills(float x, float y) {
    const float cx = floorf(x), cy = floorf(y);
    const auto ease = [](float f) { return f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f); };
    const float fx = ease(x - cx), fy = ease(y - cy);
    const float low = Chance(cx, cy) * (1.0f - fx) + Chance(cx + 1.0f, cy) * fx;
    const float high = Chance(cx, cy + 1.0f) * (1.0f - fx) + Chance(cx + 1.0f, cy + 1.0f) * fx;
    return low * (1.0f - fy) + high * fy;
}
float GustAt(const Fast::GrassField& field, float x, float z) {
    const float* wind = field.wind;
    const float along = (x * wind[0] + z * wind[1]) / wind[3], across = (z * wind[0] - x * wind[1]) / wind[3];
    const float time = field.windClock, travel = time * 0.19f;
    const float big = Hills((along - travel) * 1.7f, across * 0.9f + travel * 0.13f);
    const float ripples = Hills((along - travel * 1.5f) * 4.3f + 17.0f, across * 2.6f - travel * 0.31f + 5.0f);
    const float calm = Hills((along - travel * 0.8f) * 0.45f + 41.0f, across * 0.4f + time * 0.035f);
    const float t = std::clamp((big * 0.68f + ripples * 0.32f - 0.25f) / 0.6f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t) * (0.35f + 0.9f * calm);
}

// "GSND", as core/grass.py in the Blender extension writes it (pack_sounds).
bool Read(const std::vector<uint8_t>& data, std::vector<PlantSounds>& plants) {
    size_t at = 4;
    const auto number = [&](uint32_t& value) {
        if (data.size() < at + 4) {
            return false;
        }
        memcpy(&value, data.data() + at, 4);
        at += 4;
        return true;
    };
    uint32_t version, plantCount;
    if (data.size() < 4 || memcmp(data.data(), "GSND", 4) != 0 || !number(version) || version != 2 ||
        !number(plantCount)) {
        return false;
    }
    for (uint32_t p = 0; p < plantCount; p++) {
        PlantSounds& plant = plants.emplace_back();
        for (Choice* choice : { &plant.brushes, &plant.rustles }) {
            uint32_t count;
            if (!number(count)) {
                return false;
            }
            for (uint32_t i = 0; i < count; i++) {
                uint32_t length;
                if (!number(length) || length == 0 || (data.size() - at) / 2 < length) {
                    return false;
                }
                auto samples = std::make_shared<std::vector<int16_t>>(length);
                memcpy(samples->data(), data.data() + at, (size_t)length * 2);
                at += (size_t)length * 2;
                choice->sounds.push_back(std::move(samples));
            }
        }
    }
    return true;
}

// How tall a plant grows there, as GrowGrass sizes them, with the middle of its random part.
float Tall(const Fast::GrassPlant& kind, float where, float height) {
    const float grown = (height + (0.5f - height) * kind.heightVariation) * (0.6f + 0.4f * where);
    return kind.top * (kind.smallest + (kind.largest - kind.smallest) * grown);
}

// The plant painted under a spot, or -1, how tall it grows there, and how thickly: how much of it there is seen from
// the side for the ground it's on, so it's the same for a few big plants as for many small ones.
int PlantAt(const Vec3f& spot, float& tall, float& thick) {
    constexpr float kAbove = 30.0f; // feet are lifted while walking, and slopes are uneven
    const Fast::GrassField& field = Fast::GetGrassField();
    float best = 0.1f; // paint thinner than this hardly grows anything
    int plant = -1;
    for (const Fast::GrassCell& cell : field.cells) {
        if (spot.x < cell.low[0] || spot.x > cell.high[0] || spot.z < cell.low[2] || spot.z > cell.high[2] ||
            spot.y < cell.low[1] - kAbove || spot.y > cell.high[1] + kAbove) {
            continue;
        }
        for (uint32_t i = cell.first; i < cell.first + cell.count; i++) {
            const Fast::GrassGroundCorner* c = field.ground[i].corners;
            const float ux = c[1].pos[0] - c[0].pos[0], uz = c[1].pos[2] - c[0].pos[2];
            const float vx = c[2].pos[0] - c[0].pos[0], vz = c[2].pos[2] - c[0].pos[2];
            const float px = spot.x - c[0].pos[0], pz = spot.z - c[0].pos[2];
            const float area = ux * vz - uz * vx;
            if (fabsf(area) < 1e-6f) {
                continue;
            }
            const float s = (px * vz - pz * vx) / area, t = (ux * pz - uz * px) / area, r = 1.0f - s - t;
            if (s < 0.0f || t < 0.0f || r < 0.0f ||
                fabsf(r * c[0].pos[1] + s * c[1].pos[1] + t * c[2].pos[1] - spot.y) > kAbove) {
                continue;
            }
            const float where = (r * c[0].where + s * c[1].where + t * c[2].where) / 255.0f;
            if (where > best) {
                best = where;
                plant = cell.plant;
                tall = Tall(field.plants[cell.plant], where,
                            (r * c[0].height + s * c[1].height + t * c[2].height) / 255.0f);
                const Fast::GrassPlant& kind = field.plants[cell.plant];
                thick = kind.density / 10000.0f * where * kind.side * SQ(tall / kind.top);
            }
        }
    }
    return plant;
}

} // namespace

void GrassSounds_Load(const char* scene) {
    sPlants.clear();
    sPaint.clear();
    {
        std::lock_guard<std::mutex> lock(sVoicesMutex);
        for (Rustle& rustle : sRustles) {
            rustle.leaving = true;
        }
    }
    const std::string path = std::string("scenes/nonmq/") + scene + "/" + scene + "_grass_sounds";
    auto manager = Ship::Context::GetRawInstance()->GetResourceManager();
    if (Fast::GetGrassField().plants.empty() || !manager->GetArchiveManager()->HasFile(path)) {
        return;
    }
    auto blob = std::dynamic_pointer_cast<Ship::Blob>(manager->LoadResource(path));
    std::vector<PlantSounds> plants;
    if (blob == nullptr || !Read(blob->Data, plants)) {
        SPDLOG_WARN("Painted grass: {} can't be read", path);
        return;
    }
    sPlants = std::move(plants);
    const Fast::GrassField& field = Fast::GetGrassField();
    for (const Fast::GrassCell& cell : field.cells) {
        float paint = 0.0f;
        for (uint32_t i = cell.first; i < cell.first + cell.count; i++) {
            const Fast::GrassGroundCorner* c = field.ground[i].corners;
            const float area = fabsf((c[1].pos[0] - c[0].pos[0]) * (c[2].pos[2] - c[0].pos[2]) -
                                     (c[1].pos[2] - c[0].pos[2]) * (c[2].pos[0] - c[0].pos[0])) * 0.5f;
            const float where = (c[0].where + c[1].where + c[2].where) / 765.0f;
            const float tall = Tall(field.plants[cell.plant], where, (c[0].height + c[1].height + c[2].height) / 765.0f);
            paint += area * where * std::clamp((tall - 6.0f) / 18.0f, 0.0f, 1.0f); // short grass hardly rustles
        }
        sPaint.push_back(paint / (500.0f * 500.0f));
    }
    std::lock_guard<std::mutex> lock(sVoicesMutex);
    for (const PlantSounds& plant : sPlants) {
        sRustles.emplace_back().choice = plant.rustles;
    }
}

void GrassSounds_Rustle(const float eye[3], const float at[3]) {
    const Fast::GrassField& field = Fast::GetGrassField();
    if (sPlants.empty() || sPaint.size() != field.cells.size()) {
        return;
    }
    const float ahead[2] = { at[0] - eye[0], at[2] - eye[2] };
    const float level = std::max(sqrtf(SQ(ahead[0]) + SQ(ahead[1])), 0.001f);
    std::vector<float> closest(sPlants.size()), all(sPlants.size()), gusts(sPlants.size()), sides(sPlants.size());
    for (size_t i = 0; i < field.cells.size(); i++) {
        const Fast::GrassCell& cell = field.cells[i];
        if (cell.plant >= sPlants.size()) {
            continue;
        }
        // From what the camera looks at, which is where Link is.
        float away = 0.0f;
        for (int c = 0; c < 3; c++) {
            away += SQ(std::max({ cell.low[c] - at[c], at[c] - cell.high[c], 0.0f }));
        }
        away = sqrtf(away);
        if (away > 2500.0f) {
            continue;
        }
        // Half as loud from 350 units away, a tenth from 900, nothing from 2500.
        const float carries = (1.0f - away / 2500.0f) / (1.0f + SQ(away / 350.0f));
        closest[cell.plant] = std::max(closest[cell.plant], carries * (1.0f - expf(-4.0f * sPaint[i])));
        const float x = (cell.low[0] + cell.high[0]) * 0.5f, z = (cell.low[2] + cell.high[2]) * 0.5f;
        const float heard = sPaint[i] * carries * carries;
        const float dx = x - eye[0], dz = z - eye[2];
        all[cell.plant] += heard;
        gusts[cell.plant] += heard * GustAt(field, x, z);
        sides[cell.plant] += heard * (dz * ahead[0] - dx * ahead[1]) / (level * std::max(sqrtf(dx * dx + dz * dz), 200.0f));
    }
    const float wind = sqrtf(field.wind[2]) * std::min(field.windSpeed * 2.0f, 1.0f);
    const float volume = std::clamp(CVarGetFloat(CVAR_GRASS_RUSTLE_VOLUME, GRASS_RUSTLE_VOLUME_DEFAULT), 0.0f, 2.0f) *
                         CVarGetFloat("gSettings.Audio.MasterVolume", 1.0f) *
                         CVarGetFloat("gSettings.Audio.AmbienceVolume", 1.0f) * wind;
    std::lock_guard<std::mutex> lock(sVoicesMutex);
    sSinceRustle = 0;
    size_t p = 0;
    for (Rustle& rustle : sRustles) {
        if (rustle.leaving) {
            continue;
        }
        const float sum = std::max(all[p], 1e-6f);
        const float loud = volume * closest[p] * (0.2f + 0.8f * std::min(gusts[p] / sum, 1.0f));
        const float side = std::clamp(sides[p] / sum, -1.0f, 1.0f) * 0.5f;
        rustle.target[0] = loud * std::min(1.0f - side, 1.0f);
        rustle.target[1] = loud * std::min(1.0f + side, 1.0f);
        p++;
    }
}

extern "C" void GrassSounds_Step(const Vec3f* foot, const Vec3f* projected, f32 speed) {
    if (sPlants.empty() || !CVarGetInteger(CVAR_PAINTED_GRASS, 1)) {
        return;
    }
    float tall = 0.0f, thick = 0.0f;
    const int index = PlantAt(*foot, tall, thick);
    if (index < 0 || (size_t)index >= sPlants.size() || sPlants[index].brushes.sounds.empty()) {
        return;
    }
    // Nothing below Link's knees, all of it from his waist up (as a child; he is about 45 tall).
    // Nothing either where only a few plants stand: he walks between them.
    const float brush = std::clamp((tall - 14.0f) / 10.0f, 0.0f, 1.0f) * std::clamp((thick - 0.05f) / 0.1f, 0.0f, 1.0f);
    if (brush <= 0.0f) {
        return;
    }
    // Much quieter at a slow walk, and lower, as Audio_SetSyncedSfxFreqAndVolume does it for the game's own.
    const float run = std::clamp(speed / 6.0f, 0.0f, 1.0f);
    const float distance = sqrtf(SQ(projected->x) + SQ(projected->y) + SQ(projected->z));
    const float away = std::max(distance - 400.0f, 0.0f) / 600.0f;
    const float volume = std::clamp(CVarGetFloat(CVAR_GRASS_BRUSH_VOLUME, GRASS_BRUSH_VOLUME_DEFAULT), 0.0f, 2.0f) *
                         2.0f * brush * // one short piece is quiet next to the footstep
                         CVarGetFloat("gSettings.Audio.MasterVolume", 1.0f) *
                         CVarGetFloat("gSettings.Audio.SoundEffectsVolume", 1.0f) * (0.3f + 0.7f * run) /
                         (1.0f + away * away);
    const float side = std::clamp(projected->x / std::max(distance, 200.0f), -1.0f, 1.0f) * 0.5f;
    const double vary = 0.95 + 0.1 * (sRandom() % 1000) / 999.0; // up to 5% higher or lower each time
    const Samples samples = Pick(sPlants[index].brushes, sRandom);
    // Steps come four times a second, so each plays only a short piece, every time from another place. Whole
    // recordings would pile up into a drone and go on after Link has stopped.
    const size_t length = samples->size(), piece = 16000 - (size_t)(4000.0f * run);
    const bool swish = length > piece;
    const double begin = swish ? (double)(sRandom() % (length - piece)) : 0.0;
    Voice voice = { samples, begin, (0.9 + 0.2 * run) * vary, volume * std::min(1.0f - side, 1.0f),
                    volume * std::min(1.0f + side, 1.0f),
                    begin, swish ? begin + (double)piece : (double)length, swish };
    std::lock_guard<std::mutex> lock(sVoicesMutex);
    if (sVoices.size() >= kMostVoices) {
        sVoices.erase(sVoices.begin());
    }
    sVoices.push_back(std::move(voice));
}

namespace {

void Add(s16* sample, float value) {
    *sample = (s16)std::clamp(*sample + value, -32768.0f, 32767.0f);
}

void MixRustle(Rustle& rustle, bool silent, s16* samples, u32 frames) {
    constexpr size_t kFade = 48000; // a second and a half, or a third of a shorter recording
    const float target[2] = { silent ? 0.0f : rustle.target[0], silent ? 0.0f : rustle.target[1] };
    if (rustle.choice.sounds.empty() || std::max({ target[0], target[1], rustle.level[0], rustle.level[1] }) < 1e-4f) {
        return; // waits where it is
    }
    for (u32 i = 0; i < frames; i++) {
        if (rustle.playing.empty()) {
            // Somewhere in the middle, so it doesn't begin the same way every time.
            Samples next = Pick(rustle.choice, sRustleRandom);
            const size_t fade = std::min(kFade, next->size() / 3);
            rustle.playing.push_back({ next, sRustleRandom() % (next->size() / 2 + 1), 0, fade, fade });
        }
        if (rustle.playing.size() == 1) {
            Rustle::Recording& now = rustle.playing[0];
            const size_t left = now.samples->size() - now.at;
            if (left <= now.out) {
                Samples next = Pick(rustle.choice, sRustleRandom);
                now.out = left;
                rustle.playing.push_back({ next, 0, 0, left, std::min(kFade, next->size() / 3) });
            }
        }
        float value = 0.0f;
        for (Rustle::Recording& now : rustle.playing) {
            const size_t left = now.samples->size() - now.at;
            float gain = now.played < now.in ? (float)now.played / now.in : 1.0f;
            gain *= left < now.out ? (float)left / now.out : 1.0f;
            value += (*now.samples)[now.at] * sqrtf(gain); // as loud halfway
            now.at++;
            now.played++;
        }
        std::erase_if(rustle.playing, [](const Rustle::Recording& r) { return r.at >= r.samples->size(); });
        for (int c = 0; c < 2; c++) {
            rustle.level[c] += (target[c] - rustle.level[c]) * (1.0f / 6400.0f); // a fifth of a second
            Add(&samples[i * 2 + c], value * rustle.level[c]);
        }
    }
}

} // namespace

extern "C" void GrassSounds_Mix(s16* samples, u32 frames) {
    std::lock_guard<std::mutex> lock(sVoicesMutex);
    const bool gone = sSinceRustle > 8000; // a quarter of a second without grass: another screen, or it's turned off
    sSinceRustle += gone ? 0 : frames;
    for (Rustle& rustle : sRustles) {
        MixRustle(rustle, gone || rustle.leaving, samples, frames);
    }
    std::erase_if(sRustles, [](const Rustle& r) { return r.leaving && std::max(r.level[0], r.level[1]) < 1e-4f; });
    for (Voice& voice : sVoices) {
        const std::vector<int16_t>& from = *voice.samples;
        for (u32 i = 0; i < frames && voice.at < voice.end; i++, voice.at += voice.pace) {
            const size_t k = (size_t)voice.at;
            const float next = k + 1 < from.size() ? from[k + 1] : 0.0f;
            float value = from[k] + (next - from[k]) * (float)(voice.at - (double)k);
            if (voice.swish) {
                const float part = (float)((voice.at - voice.begin) / (voice.end - voice.begin));
                // There at once, or the grass seems to lag behind his feet.
                value *= std::min(part / 0.02f, 1.0f) * (1.0f - part) * (1.0f - part);
            }
            Add(&samples[i * 2], value * voice.left);
            Add(&samples[i * 2 + 1], value * voice.right);
        }
    }
    std::erase_if(sVoices, [](const Voice& voice) { return voice.at >= voice.end; });
}
