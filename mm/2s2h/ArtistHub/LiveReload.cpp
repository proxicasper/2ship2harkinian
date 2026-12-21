#include "LiveReload.h"
#include "PaintedGrass.h"
#include "Water.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <set>
#include <libultraship/libultraship.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/archive/O2rArchive.h>
#include <spdlog/spdlog.h>
#include "2s2h/BenGui/Notification.h"
#include "2s2h/Enhancements/GfxPatcher/PlayerCustomFlipbooks.h"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/ShipInit.hpp"

extern "C" void gfx_texture_cache_clear();

// How it works:
//   1. Update() looks at the time and size of each mod file (HasSettledChange).
//   2. When one has changed, CompareWithGame() finds out which files inside it differ, on a thread of its own.
//   3. Apply() makes the game read those from the new mod, and drops the old ones it had loaded.

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Checksums = std::unordered_map<std::string, uint64_t>; // by the path inside the mod

namespace {

// ---- What can be swapped while the game runs. To add a kind, add a line here. ----

// Textures are told apart by their type, as they can have any name.
constexpr char kTextureType[] = "XETO"; // "OTEX" as it's stored
constexpr size_t kTypeOffset = 4;

// The rest by how their names end, each with what makes the game load it again.
struct LiveKind {
    const char* nameEnd;
    void (*reload)();
};
constexpr LiveKind kLiveKinds[] = {
    { "_grass", PaintedGrass_Reload },
    { "_grass_sounds", PaintedGrass_Reload },
    { "_water", ArtistHubWater_Reload },
};

// The game's own files, which aren't mods.
constexpr const char* kNotMods[] = { "mm.o2r", "2ship.o2r" };

constexpr auto kTimeBetweenLooks = std::chrono::milliseconds(500);
constexpr float kMessageSeconds = 5.0f;

// ---- What's known about each mod ----

struct FileState {
    fs::file_time_type time;
    uintmax_t size = 0;
    bool operator==(const FileState&) const = default;
};

struct Mod {
    fs::path path;
    std::shared_ptr<Ship::Archive> mounted; // the one the game started with
    std::shared_ptr<Ship::Archive> newest;  // the one swapped in last
    Checksums inGame;
    FileState loadedState;   // of the file when it was last loaded
    FileState lastSeenState; // of the file when it was last looked at
};

struct Difference {
    size_t modIndex = 0;
    FileState state;
    std::shared_ptr<Ship::Archive> archive;
    Checksums checksums;
    std::vector<std::string> liveFiles; // these can be swapped
    size_t otherFiles = 0;              // these can't: models, collision and the like
    bool complete = false;              // false when the file couldn't be read, or was still being written
};

std::vector<Mod> sMods;
bool sModsListed = false;
bool sCheckAsked = false;
std::future<Difference> sComparing;

// Something in the area may still point to what was swapped out, so it's kept until the area after the next.
std::vector<std::shared_ptr<Ship::IResource>> sSwappedOut, sSwappedOutBefore;

// ---- Small helpers ----

bool ReadFileState(const fs::path& path, FileState& state) {
    std::error_code error;
    state.time = fs::last_write_time(path, error);
    if (error) {
        return false;
    }
    state.size = fs::file_size(path, error);
    return !error;
}

const LiveKind* FindLiveKind(const std::string& name) {
    for (const LiveKind& kind : kLiveKinds) {
        if (name.ends_with(kind.nameEnd)) {
            return &kind;
        }
    }
    return nullptr;
}

bool IsTexture(Ship::Archive& archive, const std::string& name) {
    const size_t typeLength = strlen(kTextureType);
    const auto file = archive.LoadFile(name);
    return file != nullptr && file->Buffer != nullptr && file->Buffer->size() >= kTypeOffset + typeLength &&
           memcmp(file->Buffer->data() + kTypeOffset, kTextureType, typeLength) == 0;
}

void ShowMessage(const std::string& message) {
    Notification::Emit({ .message = message, .remainingTime = kMessageSeconds, .mute = true });
    SPDLOG_INFO("Live reload: {}", message);
}

// ---- 1. Looking for changes ----

void ListMods() {
    auto archives = Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->GetArchives();
    for (const auto& archive : *archives) {
        Mod mod;
        mod.path = archive->GetPath();
        const std::string fileName = mod.path.filename().string();
        const bool isGameFile = std::any_of(std::begin(kNotMods), std::end(kNotMods),
                                            [&](const char* notMod) { return fileName == notMod; });
        if (isGameFile || !ReadFileState(mod.path, mod.loadedState)) {
            continue;
        }
        mod.inGame = archive->Checksums();
        if (mod.inGame.empty()) {
            continue; // a kind of archive that can't be compared
        }
        // Reading one file keeps the mod open as it is now, for what the game only loads later.
        archive->LoadFile(mod.inGame.begin()->first);
        mod.mounted = mod.newest = archive;
        mod.lastSeenState = mod.loadedState;
        sMods.push_back(std::move(mod));
    }
}

// Changed, and the same twice in a row: whoever writes the file is done.
bool HasSettledChange(Mod& mod) {
    FileState state;
    if (!ReadFileState(mod.path, state)) {
        return false;
    }
    const bool settled = state == mod.lastSeenState;
    mod.lastSeenState = state;
    return settled && !(state == mod.loadedState);
}

// ---- 2. Finding out what changed ----

void Sort(Difference& difference, Ship::Archive& archive, const std::string& name) {
    if (FindLiveKind(name) != nullptr || IsTexture(archive, name)) {
        difference.liveFiles.push_back(name);
    } else {
        difference.otherFiles++;
    }
}

Difference CompareWithGame(size_t modIndex, Mod mod) {
    Difference difference;
    difference.modIndex = modIndex;
    difference.state = mod.lastSeenState;
    try {
        difference.archive = std::make_shared<Ship::O2rArchive>(mod.path.generic_string());
        difference.archive->Load();
        difference.checksums = difference.archive->Checksums();
        FileState stateNow;
        if (difference.checksums.empty() || !ReadFileState(mod.path, stateNow) || !(stateNow == difference.state)) {
            return difference;
        }
        for (const auto& [name, checksum] : difference.checksums) {
            const auto inGame = mod.inGame.find(name);
            if (inGame == mod.inGame.end() || inGame->second != checksum) {
                Sort(difference, *difference.archive, name);
            }
        }
        for (const auto& [name, checksum] : mod.inGame) {
            if (!difference.checksums.contains(name)) {
                Sort(difference, *mod.newest, name);
            }
        }
        difference.complete = true;
    } catch (const std::exception& e) { SPDLOG_WARN("Live reload: {}", e.what()); }
    return difference;
}

// ---- 3. Swapping ----

void SwapFiles(Mod& mod, const Difference& difference) {
    auto resources = Ship::Context::GetRawInstance()->GetResourceManager();
    resources->GetArchiveManager()->TakeFiles(difference.archive, mod.mounted, difference.liveFiles);

    std::set<void (*)()> reloads;
    for (const std::string& name : difference.liveFiles) {
        if (auto old = resources->GetCachedResource(name, true); old != nullptr) {
            sSwappedOut.push_back(old);
        }
        resources->UnloadResource(name);
        if (const LiveKind* kind = FindLiveKind(name); kind != nullptr) {
            reloads.insert(kind->reload);
        }
        if (const auto now = difference.checksums.find(name); now != difference.checksums.end()) {
            mod.inGame[name] = now->second;
        } else {
            mod.inGame.erase(name);
        }
    }
    mod.newest = difference.archive;

    gfx_texture_cache_clear();
    PlayerCustomFlipbooks_Patch();
    for (const auto reload : reloads) {
        reload();
    }
}

void Apply(const Difference& difference) {
    if (!difference.complete) {
        return; // it's tried again at the next look
    }
    Mod& mod = sMods[difference.modIndex];
    const std::string modName = mod.path.stem().string();
    const bool swapped = !difference.liveFiles.empty();
    const bool needsRestart = difference.otherFiles > 0;

    mod.loadedState = difference.state;
    if (swapped) {
        SwapFiles(mod, difference);
    }
    if (swapped && needsRestart) {
        ShowMessage(modName + " updated. Restart for the rest");
    } else if (swapped) {
        ShowMessage(modName + " updated");
    } else if (needsRestart) {
        ShowMessage(modName + " changed. Restart to see it");
    }
}

void ForgetSwappedOutOnAreaChange() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](s16, s8) {
        sSwappedOutBefore = std::move(sSwappedOut);
        sSwappedOut.clear();
    });
}

RegisterShipInitFunc sInit(ForgetSwappedOutOnAreaChange);

} // namespace

void LiveReload::CheckNow() {
    sCheckAsked = true;
}

void LiveReload::Update() {
    if (!sModsListed) {
        ListMods();
        sModsListed = true;
    }
    if (sComparing.valid()) {
        if (sComparing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Apply(sComparing.get());
        }
        return;
    }

    static Clock::time_point sLastLook;
    const bool watching = CVarGetInteger(CVAR_LIVE_RELOAD, 1);
    if ((!watching && !sCheckAsked) || Clock::now() - sLastLook < kTimeBetweenLooks) {
        return;
    }
    sLastLook = Clock::now();

    bool changePending = false;
    for (size_t i = 0; i < sMods.size(); i++) {
        if (HasSettledChange(sMods[i])) {
            sComparing = std::async(std::launch::async, CompareWithGame, i, sMods[i]);
            return;
        }
        changePending |= !(sMods[i].lastSeenState == sMods[i].loadedState);
    }
    if (sCheckAsked && !changePending) {
        sCheckAsked = false;
        ShowMessage("Your mods are up to date");
    }
}
