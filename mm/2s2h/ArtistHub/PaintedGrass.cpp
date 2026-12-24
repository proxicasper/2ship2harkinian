#include "PaintedGrass.h"
#include "Effects.h"
#include "GrassSounds.h"
#include "PhotoMode.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <memory>
#include <string>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/type/Blob.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include <spdlog/spdlog.h>
#include <fast/lus_gbi.h>
#include "fast/Grass.h"
#include "fast/Shading.h"
#include "2s2h/resource/type/Array.h"

extern "C" {
#include "functions.h"
#include "macros.h"
#include "variables.h"
}

namespace {

// One of the game's vertex files, for grass that is laid on the player's own ground.
std::vector<Fast::GrassGameVertex> GameVertices(const std::string& path) {
    auto file = std::dynamic_pointer_cast<SOH::Array>(
        Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(path));
    std::vector<Fast::GrassGameVertex> vertices;
    if (file == nullptr) {
        SPDLOG_WARN("Painted grass: the ground in {} is missing", path);
        return vertices;
    }
    for (const Fast::F3DVtx& vertex : file->Vertices) {
        Fast::GrassGameVertex& to = vertices.emplace_back();
        for (int a = 0; a < 3; a++) {
            to.pos[a] = vertex.n.ob[a];
            to.normal[a] = (int8_t)vertex.n.n[a] / 127.0f;
        }
    }
    return vertices;
}

// Where the Blender extension puts it (core/grass.py).
void LoadFor(const char* scene) {
    Fast::GrassField& field = Fast::GetGrassField();
    Fast::ClearGrass(field);
    const std::string path = std::string("scenes/nonmq/") + scene + "/" + scene + "_grass";
    auto manager = Ship::Context::GetRawInstance()->GetResourceManager();
    if (!manager->GetArchiveManager()->HasFile(path)) {
        return;
    }
    auto blob = std::dynamic_pointer_cast<Ship::Blob>(manager->LoadResource(path));
    if (blob == nullptr || !Fast::LoadGrass(field, blob->Data, GameVertices)) {
        SPDLOG_WARN("Painted grass: {} can't be read", path);
        return;
    }
    SPDLOG_INFO("Painted grass: {} triangles of ground in {} cells for {}", field.ground.size(), field.cells.size(), scene);
}

float Brightness(const float color[3]) {
    return color[0] * 0.299f + color[1] * 0.587f + color[2] * 0.114f;
}

float Smoothstep(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// The light on cel shaded ground (celShade in the default shader). Its sun is either there or not, however low it is,
// so without this the grass is far darker than the ground at dawn and dusk.
void LightLikeScenery(Fast::GrassField& field) {
    const Fast::ShadingSettings& shading = Fast::GetShadingSettings();
    const float level[2] = { Brightness(field.sunColor[0]), Brightness(field.sunColor[1]) };
    const int key = level[1] > level[0];
    field.cel = shading.cel && shading.celScenery;
    float even[3];
    if (field.cel) {
        const float share = level[0] / std::max(level[0] + level[1], 0.0001f);
        const float contrast = Smoothstep(0.02f, 0.5f, fabsf(2.0f * share - 1.0f));
        const float strong = Smoothstep(0.4f, 0.8f, level[key]);
        const float* sun = field.sunDirection[key];
        const float length = std::max(sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]), 0.0001f);
        for (int c = 0; c < 3; c++) {
            const float lit = field.ambient[c] + field.sunColor[key][c] * (0.7f + 0.2f * strong);
            const float dark = field.ambient[c] * (1.0f - shading.shadow * contrast * (0.4f + 0.6f * strong)) +
                               field.sunColor[1 - key][c] * (0.9f - 0.45f * contrast);
            field.celLit[c] = even[c] = std::min(lit, 1.0f);
            field.celDark[c] = std::min(dark, 1.0f);
            field.celSun[c] = sun[c] / length;
        }
        field.celEdge = shading.edge;
        field.celSoft = std::max(shading.softness + 0.16f * (1.0f - strong), 0.001f);
    } else {
        for (int c = 0; c < 3; c++) {
            even[c] = std::min(field.ambient[c] + field.sunColor[key][c] * shading.evenLight, 1.0f);
        }
    }
    field.evenLight = shading.tellLight ? std::max(Brightness(even), 0.004f) : 0.0f;
}

} // namespace

static std::string sScene; // whose grass is loaded

extern "C" void PaintedGrass_Reload(void) {
    sScene.clear();
}

extern "C" void PaintedGrass_Draw(PlayState* play) {
    if (play->loadedScene == nullptr || play->loadedScene->segment.fileName == nullptr) {
        return;
    }
    if (sScene != play->loadedScene->segment.fileName) {
        sScene = play->loadedScene->segment.fileName;
        LoadFor(sScene.c_str());
        GrassSounds_Load(sScene.c_str());
    }
    Fast::GrassField& field = Fast::GetGrassField();
    if (field.cells.empty() || !CVarGetInteger(CVAR_PAINTED_GRASS, 1)) {
        return;
    }
    // Lit like flat ground.
    const LightParams* lights[2] = { &play->envCtx.dirLight1.params, &play->envCtx.dirLight2.params };
    for (int i = 0; i < 2; i++) {
        ArtistHubEffects_LightDirection(lights[i], field.sunDirection[i]);
    }
    for (int c = 0; c < 3; c++) {
        float light = play->lightCtx.ambientColor[c] / 255.0f;
        field.ambient[c] = light;
        for (int i = 0; i < 2; i++) {
            field.sunColor[i][c] = lights[i]->dir.color[c] / 255.0f;
            light += field.sunColor[i][c] * std::max(field.sunDirection[i][1], 0.0f);
        }
        field.light[c] = std::min(light, 1.0f);
    }
    LightLikeScenery(field);
    const float toward = CVarGetFloat(CVAR_GRASS_WIND_DIRECTION, GRASS_WIND_DIRECTION_DEFAULT) * std::numbers::pi_v<float> / 180.0f;
    field.lensReach = PhotoMode_LensReach();
    field.wind[0] = sinf(toward);
    field.wind[1] = cosf(toward);
    field.wind[2] = std::clamp(CVarGetFloat(CVAR_GRASS_WIND, GRASS_WIND_DEFAULT), 0.0f, 2.0f);
    field.windSpeed = std::clamp(CVarGetFloat(CVAR_GRASS_WIND_SPEED, GRASS_WIND_SPEED_DEFAULT), 0.0f, 3.0f);
    field.windShine = std::clamp(CVarGetFloat(CVAR_GRASS_WIND_SHINE, GRASS_WIND_SHINE_DEFAULT), 0.0f, 1.0f);
    field.windLoose = std::clamp(CVarGetFloat(CVAR_GRASS_LOOSE, GRASS_LOOSE_DEFAULT), 0.0f, 1.5f);
    field.contrast = std::clamp(CVarGetFloat(CVAR_GRASS_CONTRAST, GRASS_CONTRAST_DEFAULT), GRASS_CONTRAST_LOWEST,
                                GRASS_CONTRAST_HIGHEST);
    field.saturation =
        std::clamp(CVarGetFloat(CVAR_GRASS_SATURATION, GRASS_SATURATION_DEFAULT), 0.0f, GRASS_SATURATION_HIGHEST);
    field.wind[3] = std::max(CVarGetFloat(CVAR_GRASS_GUST_SIZE, GRASS_GUST_SIZE_DEFAULT), 50.0f);
    // Grass leans out of Link's way, and of Epona's when he rides her.
    const Player* player = GET_PLAYER(play);
    field.walker.here = player != nullptr && player->actor.draw != nullptr;
    if (field.walker.here) {
        const Vec3f& feet = player->actor.world.pos;
        const bool rides = (player->stateFlags1 & PLAYER_STATE1_800000) && player->rideActor != nullptr;
        const Vec3f& ground = rides ? player->rideActor->world.pos : feet;
        field.walker.feet[0] = ground.x;
        // The floor below, so the grass stays up when he jumps over it.
        const float floor = rides ? ground.y : player->actor.floorHeight;
        field.walker.feet[1] = floor > BGCHECK_Y_MIN ? floor : ground.y;
        field.walker.above = ground.y - field.walker.feet[1];
        field.walker.feet[2] = ground.z;
        field.walker.width = rides ? 30.0f : (float)player->cylinder.dim.radius;
    }
    const float eye[3] = { play->view.eye.x, play->view.eye.y, play->view.eye.z };
    const float at[3] = { play->view.at.x, play->view.at.y, play->view.at.z };
    GrassSounds_Rustle(eye, at);
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, G_SUNSHADOWS_GRASS);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_GRASS_GROUND); // everything solid is drawn by then
    CLOSE_DISPS(play->state.gfxCtx);
}
