#include "SwimDash.h"
#include "ModernControls.h"

#include <string>
#include <libultraship/libultraship.h>
#include "2s2h/BenPort.h"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/ShipInit.hpp"

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
}

namespace {

constexpr const char* kOtrPrefix = "__OTR__";

bool Swimming(const Player* player) {
    return (player->stateFlags1 & PLAYER_STATE1_8000000) != 0;
}

// The Artist Hub's own dash, in 2ship.o2r under a name of its own: the game's mm.o2r is loaded after 2ship.o2r, so a
// file in both would be the game's.
constexpr const char* kBuiltInDash = "__OTR__objects/gameplay_keep/gPlayerAnim_artisthub_swim_dash";

std::string WithoutPrefix(const std::string& path) {
    return path.rfind(kOtrPrefix, 0) == 0 ? path.substr(std::string(kOtrPrefix).size()) : path;
}

std::shared_ptr<Ship::Archive> ArchiveOf(const std::string& path) {
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->GetArchiveFromFile(
        WithoutPrefix(path));
}

// A mod in mods/ (as the cosmetic editor tells them apart).
bool InModsFolder(const std::shared_ptr<Ship::Archive>& archive) {
    if (archive == nullptr) {
        return false;
    }
    const std::string& path = archive->GetPath();
    return path.find("/mods/") != std::string::npos || path.find("\\mods\\") != std::string::npos;
}

// The dash is part of Modern Controls, for human Link.
bool DashAllowed(const Player* player) {
    return ModernControls_On() && player->transformation == PLAYER_FORM_HUMAN;
}

// In the water, even before he swims (landing in it, sinking after a plunge).
bool InWater(const Player* player) {
    return Swimming(player) || (player->actor.bgCheckFlags & BGCHECKFLAG_WATER);
}

// A press in the water is remembered this many game frames, so one made while he lands or floats back up after a
// plunge dashes as soon as he can. A press before he reaches the water (the jump in) isn't.
constexpr u32 kRememberFrames = 60;
// Presses are ignored while a dash plays, so mashing the button doesn't chain them; at most this many game frames
// (20 a second), in case the dash is cut short without SwimDash_Ended.
constexpr u32 kLongestDashFrames = 60;
u32 sPressedAt = 0;
bool sRemembered = false;
u32 sDashedAt = 0;
bool sDashing = false;

bool Dashing() {
    return sDashing && gPlayState->gameplayFrames - sDashedAt < kLongestDashFrames;
}

// Every game frame, from what Link is given (the game only marks its own N64 buttons as just pressed).
void WatchButton(const Input* input) {
    static bool sWasHeld = true;
    const bool held = CHECK_BTN_ALL(input->cur.button, BTN_CUSTOM_JUMP);
    const Player* player = gPlayState != nullptr ? GET_PLAYER(gPlayState) : nullptr;
    if (player == nullptr || !DashAllowed(player) || !InWater(player)) {
        sRemembered = false;
        sDashing = false;
    } else if (held && !sWasHeld && !Dashing()) {
        sPressedAt = gPlayState->gameplayFrames;
        sRemembered = true;
    }
    sWasHeld = held;
}

void RegisterSwimDash() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPassPlayerInputs>(
        [](Input* input) { WatchButton(input); });
}

RegisterShipInitFunc sInit(RegisterSwimDash);

} // namespace

extern "C" int SwimDash_Available(void) {
    if (gPlayState == nullptr) {
        return false;
    }
    const Player* player = GET_PLAYER(gPlayState);
    return DashAllowed(player) && Swimming(player);
}

extern "C" int SwimDash_Wanted(Player* player) {
    const bool wanted = sRemembered && DashAllowed(player) && Swimming(player) &&
                        gPlayState->gameplayFrames - sPressedAt <= kRememberFrames;
    if (wanted) {
        sRemembered = false; // one press, one dash
        sDashing = true;
        sDashedAt = gPlayState->gameplayFrames;
    }
    return wanted;
}

extern "C" void SwimDash_Ended(void) {
    sDashing = false;
}

extern "C" const char* SwimDash_Animation(const char* slot) {
    if (InModsFolder(ArchiveOf(slot))) {
        return slot;
    }
    return ArchiveOf(kBuiltInDash) != nullptr ? kBuiltInDash : nullptr;
}
