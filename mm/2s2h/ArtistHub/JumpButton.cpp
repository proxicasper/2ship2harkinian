// The jump button (2S2H Input Editor > Artist Hub Controls > Jump): Link jumps without holding Z, the same jumps the game
// already has. Standing or walking: the hop of Enhancements > Gameplay > Manual Jump. Running: the leap he makes off a
// ledge. Human Link only; other forms can be added to kJumpForms once their jumps are checked.

#include <algorithm>
#include "BenPort.h"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/ShipInit.hpp"

extern "C" {
#include "macros.h"
#include "variables.h"
#include "assets/objects/gameplay_keep/gameplay_keep.h"
void func_80834DB8(Player* player, PlayerAnimationHeader* anim, f32 speed, PlayState* play);
s32 func_808373F8(PlayState* play, Player* player, u16 sfxId);
s32 Player_GetMovementSpeedAndYaw(Player* player, f32* outSpeedTarget, s16* outYawTarget, f32 speedMode, PlayState* play);
}

namespace {

const PlayerTransformation kJumpForms[] = { PLAYER_FORM_HUMAN };

// Carrying something, holding up the shield, riding, or swimming.
constexpr u32 kBusy = PLAYER_STATE1_CARRYING_ACTOR | PLAYER_STATE1_400000 | PLAYER_STATE1_800000 | PLAYER_STATE1_8000000;

bool MayJump(const Player* player) {
    const bool form = std::find(std::begin(kJumpForms), std::end(kJumpForms), player->transformation) !=
                      std::end(kJumpForms);
    return form && (player->actor.bgCheckFlags & BGCHECKFLAG_GROUND) && !(player->stateFlags1 & kBusy);
}

// Faster than this is running (the game's own line between a hop and a leap off a ledge).
float RunningSpeed() {
    return IREG(66) / 100.0f;
}

// Turns Link the way the stick points and gives him its speed, so a jump right after landing still goes forward.
// Not while he's locked on to something: then he keeps facing it.
void FollowStick(Player* player) {
    f32 speed;
    s16 yaw;
    if (player->focusActor == nullptr &&
        Player_GetMovementSpeedAndYaw(player, &speed, &yaw, 0.0f, gPlayState)) {
        player->speedXZ = std::max(player->speedXZ, speed);
        player->yaw = player->actor.shape.rot.y = player->actor.world.rot.y = yaw;
    }
}

void Jump(Player* player) {
    FollowStick(player);
    if (player->speedXZ > RunningSpeed()) {
        func_808373F8(gPlayState, player, NA_SE_VO_LI_SWORD_N);
    } else {
        func_80834DB8(player, (PlayerAnimationHeader*)&gPlayerAnim_link_normal_jump, REG(69) / 100.0f, gPlayState);
    }
}

// A press is remembered this many game frames, so one made just before landing still jumps.
constexpr u32 kRememberFrames = 5;
u32 sPressedAt = 0;
bool sRemembered = false;

// Every game frame, from what Link is given (the game only marks its own N64 buttons as just pressed).
void WatchButton(const Input* input) {
    static bool sWasHeld = true;
    const bool held = CHECK_BTN_ALL(input->cur.button, BTN_CUSTOM_JUMP);
    if (held && !sWasHeld) {
        sPressedAt = gPlayState->gameplayFrames;
        sRemembered = true;
    }
    sWasHeld = held;
}

bool JumpWanted() {
    return sRemembered && gPlayState->gameplayFrames - sPressedAt <= kRememberFrames;
}

void RegisterJumpButton() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPassPlayerInputs>(
        [](Input* input) { WatchButton(input); });
    REGISTER_VB_SHOULD(VB_START_OWN_PLAYER_ACTION, {
        Player* player = va_arg(args, Player*);
        if (!*should && JumpWanted() && MayJump(player)) {
            sRemembered = false;
            Jump(player);
            *should = true;
        }
    });
}

RegisterShipInitFunc sInit(RegisterJumpButton);

} // namespace
