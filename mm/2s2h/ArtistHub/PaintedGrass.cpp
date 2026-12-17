#include "PaintedGrass.h"
#include "PhotoMode.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/type/Blob.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include <spdlog/spdlog.h>
#include "fast/Grass.h"

extern "C" {
#include "functions.h"
#include "macros.h"
#include "variables.h"
}

namespace {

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
    if (blob == nullptr || !Fast::LoadGrass(field, blob->Data)) {
        SPDLOG_WARN("Painted grass: {} can't be read", path);
        return;
    }
    SPDLOG_INFO("Painted grass: {} triangles of ground in {} cells for {}", field.ground.size(), field.cells.size(), scene);
}

} // namespace

extern "C" void PaintedGrass_Draw(PlayState* play) {
    static std::string sScene;
    if (play->loadedScene == nullptr || play->loadedScene->segment.fileName == nullptr) {
        return;
    }
    if (sScene != play->loadedScene->segment.fileName) {
        sScene = play->loadedScene->segment.fileName;
        LoadFor(sScene.c_str());
    }
    Fast::GrassField& field = Fast::GetGrassField();
    if (field.cells.empty() || !CVarGetInteger(CVAR_PAINTED_GRASS, 1)) {
        return;
    }
    // Lit like flat ground.
    const LightParams* lights[2] = { &play->envCtx.dirLight1.params, &play->envCtx.dirLight2.params };
    for (int c = 0; c < 3; c++) {
        float light = play->lightCtx.ambientColor[c] / 255.0f;
        field.ambient[c] = light;
        for (int i = 0; i < 2; i++) {
            const auto& dir = lights[i]->dir;
            const float toward[3] = { dir.x / 127.0f, dir.y / 127.0f, dir.z / 127.0f };
            field.sunDirection[i][c] = toward[c];
            field.sunColor[i][c] = dir.color[c] / 255.0f;
            light += field.sunColor[i][c] * std::max(toward[1], 0.0f);
        }
        field.light[c] = std::min(light, 1.0f);
    }
    const float toward = CVarGetFloat(CVAR_GRASS_WIND_DIRECTION, GRASS_WIND_DIRECTION_DEFAULT) * (float)M_PI / 180.0f;
    field.lensReach = PhotoMode_LensReach();
    field.wind[0] = sinf(toward);
    field.wind[1] = cosf(toward);
    field.wind[2] = std::clamp(CVarGetFloat(CVAR_GRASS_WIND, GRASS_WIND_DEFAULT), 0.0f, 2.0f);
    field.windSpeed = std::clamp(CVarGetFloat(CVAR_GRASS_WIND_SPEED, GRASS_WIND_SPEED_DEFAULT), 0.0f, 3.0f);
    field.windShine = std::clamp(CVarGetFloat(CVAR_GRASS_WIND_SHINE, GRASS_WIND_SHINE_DEFAULT), 0.0f, 1.0f);
    field.wind[3] = std::max(CVarGetFloat(CVAR_GRASS_GUST_SIZE, GRASS_GUST_SIZE_DEFAULT), 50.0f);
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, G_SUNSHADOWS_GRASS);
    CLOSE_DISPS(play->state.gfxCtx);
}
