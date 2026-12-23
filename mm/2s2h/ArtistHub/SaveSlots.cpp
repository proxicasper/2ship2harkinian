#include "SaveSlots.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <libultraship/libultraship.h>
#include <fast/Picture.h>
#include "2s2h/BenPort.h"
#include "2s2h/ShipUtils.h"
#include "2s2h/ShipInit.hpp"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/Enhancements/Saving/SavingEnhancements.h"
#include "PhotoAlbum.h"
#include <memory>

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
extern s32 gFlashOwlSaveStartPages[];
extern s32 gFlashOwlSaveNumPages[];
}

namespace fs = std::filesystem;

namespace {

// ---- What's easy to change ------------------------------------------------------------------------------------

constexpr size_t kKeptSaves = 5;          // per playthrough, besides the autosave; older ones go to the trash
constexpr uint32_t kPictureWidth = 320;   // pixels; the height follows the screen's shape
constexpr const char* kFolderName = "Artist Hub Saves";
constexpr const char* kTrashName = "Trash";
constexpr const char* kStateFile = "save.bin";
constexpr const char* kInfoFile = "info.json";
constexpr const char* kPictureFile = "picture.png";

// ---- Where things are -----------------------------------------------------------------------------------------

fs::path SavesRoot() {
    return fs::path(Ship::Context::GetPathRelativeToAppDirectory("saves")) / kFolderName;
}

fs::path PlaythroughFolder() {
    return SavesRoot() / ("File " + std::to_string(gSaveContext.fileNum + 1));
}

// A name that sorts in the order the saves were made: 2026-12-22 18-04-31.
std::string Stamp(const std::tm& when) {
    char text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H-%M-%S", &when);
    return text;
}

// A new folder for a save made now; a second save in the same second gets " 2" added, which still sorts after it.
fs::path NewSaveFolder(const std::tm& when) {
    const fs::path first = PlaythroughFolder() / Stamp(when);
    fs::path folder = first;
    for (int n = 2; fs::exists(folder); n++) {
        folder = first.string() + " " + std::to_string(n);
    }
    return folder;
}

std::string Readable(const std::tm& when) {
    char text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d  %H:%M", &when);
    return text;
}

std::tm Now() {
    const std::time_t now = std::time(nullptr);
    std::tm local = {};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return local;
}

// ---- The game's state ----------------------------------------------------------------------------------------

// Everything a save holds: the game's own save, this cycle's scene flags and event flags (which live beside it),
// and exactly where Link stood.
struct StateHeader {
    char magic[4] = { 'A', 'H', 'S', 'V' };
    uint32_t version = 1;
    uint32_t saveSize = sizeof(gSaveContext.save);
    uint32_t cycleFlagsSize = sizeof(gSaveContext.cycleSceneFlags);
    uint32_t eventInfSize = sizeof(gSaveContext.eventInf);
    int32_t entrance = 0;
    int32_t room = 0;
    Vec3f pos = {};
    int16_t yaw = 0;
};

bool SameShape(const StateHeader& a, const StateHeader& b) {
    return std::memcmp(a.magic, b.magic, 4) == 0 && a.version == b.version && a.saveSize == b.saveSize &&
           a.cycleFlagsSize == b.cycleFlagsSize && a.eventInfSize == b.eventInfSize;
}

bool WriteState(const fs::path& file) {
    const Player* player = GET_PLAYER(gPlayState);
    StateHeader header;
    header.entrance = gSaveContext.save.entrance;
    header.room = gPlayState->roomCtx.curRoom.num;
    header.pos = player->actor.world.pos;
    header.yaw = player->actor.shape.rot.y;
    auto save = gSaveContext.save;
    std::memcpy(&save.shipSaveInfo.respawn, &gSaveContext.respawn, sizeof(save.shipSaveInfo.respawn));
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&save), sizeof(save));
    out.write(reinterpret_cast<const char*>(&gSaveContext.cycleSceneFlags), sizeof(gSaveContext.cycleSceneFlags));
    out.write(reinterpret_cast<const char*>(&gSaveContext.eventInf), sizeof(gSaveContext.eventInf));
    return out.good();
}

struct State {
    StateHeader header;
    decltype(gSaveContext.save) save;
    decltype(gSaveContext.cycleSceneFlags) cycleFlags;
    decltype(gSaveContext.eventInf) eventInf;
};

// False when the file is missing, cut short, or from a build whose save looks different.
bool ReadState(const fs::path& file, State& state) {
    std::ifstream in(file, std::ios::binary);
    in.read(reinterpret_cast<char*>(&state.header), sizeof(state.header));
    if (!in.good() || !SameShape(state.header, StateHeader())) {
        return false;
    }
    in.read(reinterpret_cast<char*>(&state.save), sizeof(state.save));
    in.read(reinterpret_cast<char*>(&state.cycleFlags), sizeof(state.cycleFlags));
    in.read(reinterpret_cast<char*>(&state.eventInf), sizeof(state.eventInf));
    return in.good();
}

// The game's own save: an owl save of where Link is.
void UpdateGameSave() {
    const bool wasOwlSave = gSaveContext.save.isOwlSave;
    gSaveContext.save.isOwlSave = true;
    SavingEnhancements_PersistSaveEntranceInfo();
    func_8014546C(&gPlayState->sramCtx);
    Sram_SetFlashPagesOwlSave(&gPlayState->sramCtx,
                              gFlashOwlSaveStartPages[gSaveContext.fileNum * FLASH_SAVE_MAIN_MULTIPLIER],
                              gFlashOwlSaveNumPages[gSaveContext.fileNum * FLASH_SAVE_MAIN_MULTIPLIER]);
    Sram_StartWriteToFlashOwlSave(&gPlayState->sramCtx);
    gSaveContext.save.isOwlSave = wasOwlSave;
    SavingEnhancements_ClearSaveEntranceInfo();
}

// Ways back out of grottos and the like. Saves made before these were kept have none: the ones of now stay.
void RestoreRespawns(const State& state) {
    const auto& saved = state.save.shipSaveInfo.respawn;
    const bool kept = std::any_of(std::begin(saved), std::end(saved),
                                  [](const RespawnData& respawn) { return respawn.entrance != 0; });
    if (kept) {
        std::memcpy(&gSaveContext.respawn, &saved, sizeof(saved));
    }
}

// Puts everything back, with Link where he stood once the scene starts, the way Warp Points do (WarpPoint.cpp).
void ApplyState(const State& state) {
    gSaveContext.save = state.save;
    std::memcpy(&gSaveContext.cycleSceneFlags, &state.cycleFlags, sizeof(state.cycleFlags));
    std::memcpy(&gSaveContext.eventInf, &state.eventInf, sizeof(state.eventInf));
    RestoreRespawns(state);
    const StateHeader& at = state.header;
    gSaveContext.save.entrance = at.entrance;
    RespawnData& respawn = gSaveContext.respawn[RESPAWN_MODE_DOWN];
    respawn.entrance = at.entrance;
    respawn.roomIndex = at.room;
    respawn.pos = at.pos;
    respawn.yaw = at.yaw;
    respawn.playerParams = PLAYER_PARAMS(0xFF, PLAYER_START_MODE_D);
    gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK_FAST;
    gSaveContext.respawnFlag = -8;
}

void LeaveForState(const State& state) {
    ApplyState(state);
    gPlayState->nextEntrance = state.header.entrance;
    gPlayState->transitionTrigger = TRANS_TRIGGER_START;
    gPlayState->transitionType = TRANS_TYPE_FADE_BLACK;
}

// ---- The picture ---------------------------------------------------------------------------------------------

// The world as it was when the pause screen was opened, already made small.
struct Picture {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
};
Picture sLastPicture;

Picture Shrink(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
    Picture out;
    if (rgba.empty() || w == 0 || h == 0) {
        return out;
    }
    out.w = std::min(kPictureWidth, w);
    out.h = std::max<uint32_t>(1, h * out.w / w);
    out.rgba.resize((size_t)out.w * out.h * 4);
    for (uint32_t y = 0; y < out.h; y++) {
        for (uint32_t x = 0; x < out.w; x++) {
            // The average of the screen pixels this one covers.
            const uint32_t x0 = x * w / out.w, x1 = std::max(x0 + 1, (x + 1) * w / out.w);
            const uint32_t y0 = y * h / out.h, y1 = std::max(y0 + 1, (y + 1) * h / out.h);
            uint32_t sum[4] = {};
            for (uint32_t sy = y0; sy < y1; sy++) {
                for (uint32_t sx = x0; sx < x1; sx++) {
                    for (int c = 0; c < 4; c++) {
                        sum[c] += rgba[((size_t)sy * w + sx) * 4 + c];
                    }
                }
            }
            const uint32_t n = (x1 - x0) * (y1 - y0);
            for (int c = 0; c < 4; c++) {
                out.rgba[((size_t)y * out.w + x) * 4 + c] = (uint8_t)(sum[c] / n);
            }
        }
    }
    return out;
}

void WritePicture(const fs::path& folder) {
    if (sLastPicture.rgba.empty()) {
        return;
    }
    const std::vector<uint8_t> png = PhotoAlbum::Png(sLastPicture.rgba, sLastPicture.w, sLastPicture.h);
    std::ofstream(folder / kPictureFile, std::ios::binary)
        .write(reinterpret_cast<const char*>(png.data()), png.size());
}

// The renderer answers a frame or two after it's asked (Fast::PictureRequest).
enum class Asking { No, Asked, Waiting };
Asking sAsking = Asking::No;

// Takes the picture, then calls `then`. Not while another picture is being taken, or a film: it would change size.
void AskForPicture(std::function<void()> then) {
    Fast::PictureRequest& picture = Fast::GetPictureRequest();
    if (sAsking != Asking::No || picture.width != 0 || Fast::GetFilmRequest().width != 0) {
        return;
    }
    const auto window = Ship::Context::GetRawInstance()->GetWindow();
    picture.width = window->GetWidth();
    picture.height = window->GetHeight();
    picture.ready = false;
    picture.done = [then](std::vector<uint8_t>&& rgba, uint32_t w, uint32_t h) {
        sLastPicture = Shrink(rgba, w, h);
        then();
    };
    sAsking = Asking::Asked;
}

void FollowUpPicture() {
    Fast::PictureRequest& picture = Fast::GetPictureRequest();
    if (sAsking == Asking::Asked) {
        picture.ready = true;
        sAsking = Asking::Waiting;
    } else if (sAsking == Asking::Waiting && picture.width == 0) {
        sAsking = Asking::No;
    }
}

// On the update the pause screen starts opening the world still shows, for a few frames.
void TakePictureAsPauseOpens() {
    static bool sWasPaused = false;
    const bool paused = IS_PAUSED(&gPlayState->pauseCtx);
    if (paused && !sWasPaused) {
        AskForPicture([]() {});
    }
    sWasPaused = paused;
}

// ---- The list of saves ---------------------------------------------------------------------------------------

std::vector<fs::path> SaveFoldersOldestFirst() {
    std::vector<fs::path> folders;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(PlaythroughFolder(), ec)) {
        if (entry.is_directory() && fs::exists(entry.path() / kStateFile)) {
            folders.push_back(entry.path());
        }
    }
    std::sort(folders.begin(), folders.end()); // the names are dates and times
    return folders;
}

void WriteInfo(const fs::path& file, const std::tm& when, bool autosave) {
    nlohmann::json info;
    info["location"] = Ship_GetSceneName(gPlayState->sceneId);
    info["savedAt"] = Readable(when);
    info["day"] = gSaveContext.save.day;
    info["minutes"] = (int)(TIME_TO_MINUTES_F(gSaveContext.save.time));
    info["autosave"] = autosave;
    std::ofstream(file) << info.dump(2);
}

SaveSlots::Slot ReadSlot(const fs::path& folder) {
    SaveSlots::Slot slot;
    slot.folder = folder;
    try {
        const nlohmann::json info = nlohmann::json::parse(std::ifstream(folder / kInfoFile));
        slot.location = info.value("location", "");
        slot.savedAt = info.value("savedAt", "");
        slot.day = info.value("day", 0);
        slot.minutes = info.value("minutes", 0);
        slot.autosave = info.value("autosave", false);
    } catch (...) {
        slot.savedAt = folder.filename().string(); // the info file is missing or broken: the folder's date will do
    }
    if (fs::exists(folder / kPictureFile)) {
        slot.picture = folder / kPictureFile;
    }
    return slot;
}

std::vector<fs::path> SaveFoldersOldestFirst(bool autosaves) {
    std::vector<fs::path> folders = SaveFoldersOldestFirst();
    std::erase_if(folders, [&](const fs::path& folder) { return ReadSlot(folder).autosave != autosaves; });
    return folders;
}

void DeleteOldAutosaves() {
    const std::vector<fs::path> folders = SaveFoldersOldestFirst(true);
    std::error_code ec;
    for (size_t i = 0; i + 1 < folders.size(); i++) {
        fs::remove_all(folders[i], ec);
    }
}

// Moves all but the newest kKeptSaves to the trash, named so the playthrough can still be told.
void MoveOldSavesToTrash() {
    const std::vector<fs::path> folders = SaveFoldersOldestFirst(false);
    std::error_code ec;
    fs::create_directories(SaveSlots::TrashFolder(), ec);
    for (size_t i = 0; i + kKeptSaves < folders.size(); i++) {
        const fs::path to = SaveSlots::TrashFolder() / (PlaythroughFolder().filename().string() + " - " +
                                                       folders[i].filename().string());
        fs::rename(folders[i], to, ec);
    }
}

// Makes a save of now: an entry on the list, and the game's own save. The folder it's in, or nothing.
fs::path MakeSave(bool autosave) {
    const std::tm when = Now();
    const fs::path folder = NewSaveFolder(when);
    std::error_code ec;
    fs::create_directories(folder, ec);
    SavingEnhancements_AdvancePlaytime();
    gSaveContext.save.saveInfo.playerData.savedSceneId = gPlayState->sceneId;
    Play_SaveCycleSceneFlags(gPlayState); // this scene's flags, into the cycle's
    const bool written = WriteState(folder / kStateFile);
    if (written) {
        WriteInfo(folder / kInfoFile, when, autosave);
    } else {
        fs::remove_all(folder, ec);
    }
    if (written || autosave) { // an autosave can't tell the player it didn't work, so the game's own is made anyway
        UpdateGameSave();
    }
    return written ? folder : fs::path();
}

// ---- Opening the file at its newest save -----------------------------------------------------------------------

// Made in the same playthrough, at the same moment of it.
bool IsSameSave(const decltype(gSaveContext.save)& a, const decltype(gSaveContext.save)& b) {
    return a.shipSaveInfo.fileCreatedAt == b.shipSaveInfo.fileCreatedAt && a.day == b.day && a.time == b.time;
}

// The game starts its own save at an entrance, mostly South Clock Town. When that save was made together with the
// newest on the list, Link starts where he stood instead. When it wasn't (he has since used an owl statue, or played the
// Song of Time), the game's own is the one to go on with.
void StartAtNewestSave() {
    const int pauseSaveEntrance = gSaveContext.save.shipSaveInfo.pauseSaveEntrance;
    const std::vector<fs::path> folders = SaveFoldersOldestFirst();
    if (pauseSaveEntrance == -1 || folders.empty()) {
        return;
    }
    const auto state = std::make_unique<State>();
    if (!ReadState(folders.back() / kStateFile, *state) || !IsSameSave(state->save, gSaveContext.save)) {
        return;
    }
    ApplyState(*state);
    gSaveContext.save.saveInfo.playerData.magicLevel = 0; // the magic meter is set up from nothing, as Sram_OpenSave does
    // For what else reads these as the file opens (SavingEnhancements.cpp), before or after this.
    gSaveContext.save.shipSaveInfo.pauseSaveEntrance = pauseSaveEntrance;
    std::memcpy(&gSaveContext.save.shipSaveInfo.respawn, &gSaveContext.respawn, sizeof(gSaveContext.respawn));
}

// ---- Loading once the pause screen has closed ------------------------------------------------------------------

std::unique_ptr<State> sPendingLoad;

void LoadWhenPlaying() {
    if (sPendingLoad != nullptr && !IS_PAUSED(&gPlayState->pauseCtx) && gSaveContext.gameMode == GAMEMODE_NORMAL &&
        gPlayState->transitionTrigger == TRANS_TRIGGER_OFF) {
        LeaveForState(*sPendingLoad);
        sPendingLoad.reset();
    }
}

void Register() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnGameStateUpdate>([]() {
        if (gPlayState != nullptr) {
            FollowUpPicture();
            TakePictureAsPauseOpens();
            LoadWhenPlaying();
        }
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSaveLoad>([](s16) { StartAtNewestSave(); });
}

RegisterShipInitFunc sInit(Register);

} // namespace

// ---- The outside ---------------------------------------------------------------------------------------------

fs::path SaveSlots::TrashFolder() {
    return SavesRoot() / kTrashName;
}

std::vector<SaveSlots::Slot> SaveSlots::List() {
    std::vector<Slot> slots;
    const std::vector<fs::path> folders = SaveFoldersOldestFirst();
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        slots.push_back(ReadSlot(*it));
    }
    return slots;
}

namespace {

bool InGame() {
    return gPlayState != nullptr && GET_PLAYER(gPlayState) != nullptr;
}

// Why the game won't save, in the order it checks (SavingEnhancements_CanSave), for the player to read.
struct Refusal {
    bool (*applies)();
    const char* words;
};
const Refusal kRefusals[] = {
    { [] { return !InGame(); }, "Can't save here" },
    { [] { return !gSaveContext.flashSaveAvailable || gSaveContext.fileNum == 255; }, "No save file is open" },
    { [] { return Play_InCsMode(gPlayState) || Player_InBlockingCsMode(gPlayState, GET_PLAYER(gPlayState)); },
      "Can't save during a cutscene" },
    { [] { return gPlayState->msgCtx.msgMode != 0; }, "Can't save while talking" },
    { [] {
         return gPlayState->sceneId == SCENE_SPOT00 || gPlayState->sceneId == SCENE_LOST_WOODS ||
                gPlayState->sceneId == SCENE_OPENINGDAN;
     },
      "Can't save before Clock Town" },
    { [] {
         return CHECK_WEEKEVENTREG(WEEKEVENTREG_08_01) || CHECK_WEEKEVENTREG(WEEKEVENTREG_PLAYING_SWORDSMAN_MINIGAME) ||
                CHECK_WEEKEVENTREG(WEEKEVENTREG_90_20) || CHECK_WEEKEVENTREG(WEEKEVENTREG_KICKOUT_WAIT) ||
                CHECK_EVENTINF(EVENTINF_34) || CHECK_EVENTINF(EVENTINF_41);
     },
      "Can't save during a minigame" },
};

} // namespace

const char* SaveSlots::WhyNot() {
    for (const Refusal& refusal : kRefusals) {
        if (refusal.applies()) {
            return refusal.words;
        }
    }
    return SavingEnhancements_CanSave() ? nullptr : "Can't save here"; // a reason this list doesn't know yet
}

bool SaveSlots::CanSave() {
    return WhyNot() == nullptr;
}

bool SaveSlots::Save() {
    if (!CanSave()) {
        return false;
    }
    const fs::path folder = MakeSave(false);
    if (folder.empty()) {
        return false;
    }
    WritePicture(folder);
    MoveOldSavesToTrash();
    return true;
}

void SaveSlots::Autosave() {
    const fs::path folder = MakeSave(true);
    if (!folder.empty()) {
        AskForPicture([folder]() { WritePicture(folder); });
        DeleteOldAutosaves();
    }
}

void SaveSlots::Load(const Slot& slot) {
    auto state = std::make_unique<State>();
    if (!ReadState(slot.folder / kStateFile, *state)) {
        Audio_PlaySfx(NA_SE_SY_ERROR);
        return;
    }
    sPendingLoad = std::move(state);
}

extern "C" const char* SaveSlots_WhyNot(void) {
    return SaveSlots::WhyNot();
}

extern "C" int SaveSlots_Save(void) {
    return SaveSlots::Save();
}

extern "C" void SaveSlots_Load(int index) {
    const std::vector<SaveSlots::Slot> slots = SaveSlots::List();
    if (index >= 0 && index < (int)slots.size()) {
        SaveSlots::Load(slots[index]);
    }
}
