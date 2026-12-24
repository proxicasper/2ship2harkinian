#include "ModernControls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>
#include <SDL2/SDL.h>
#include <libultraship/libultraship.h>
#include <ship/window/gui/IconsFontAwesome4.h>
#include "2s2h/BenPort.h"
#include "2s2h/BenGui/HudEditor.h"
#include "2s2h/ShipInit.hpp"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "QuickItems.h"
#include "SwimDash.h"

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
}

namespace {

// ---- Settings it decides ----------------------------------------------------------------------------------------

// A setting Modern Controls holds at a value while it's on. What the player had is kept under kSavedPrefix.
struct TakenOver {
    const char* cvar;
    float value;
    bool isFloat = false;
};
const TakenOver kTakenOver[] = {
    { "gEnhancements.Camera.FreeLook.Enable", 1 },
    { "gEnhancements.Camera.FreeLook.MaxCameraDistance", 185 },
    { "gEnhancements.Camera.FreeLook.TransitionSpeed", 25 },
    { "gEnhancements.Camera.FreeLook.MaxPitch", 72.0f, true },
    { "gEnhancements.Camera.FreeLook.MinPitch", -49.0f, true },
    { "gEnhancements.Camera.DebugCam.Enable", 0 },
    { "gEnhancements.Player.ManualJump", 0 },       // the jump has its own button
    { "gEnhancements.Player.DashAfterRoll", 1 },    // tap A to roll, keep holding to dash
    { "gEnhancements.Dpad.DpadEquips", 1 },         // the ocarina and other items on the D-pad
    { "gEnhancements.Playback.RightStickOcarina", 0 },
    { "gArtistHub.Hud.ModernButtons", 1 }, // the badges show Modern Controls' own buttons
    { "gArtistHub.Hud.QuickItems", 1 },    // the right trigger uses the item chosen in the row
};
constexpr const char* kSavedPrefix = "gArtistHub.ModernControlsSaved.";
constexpr const char* kAppliedCVar = "gArtistHub.ModernControlsSaved.Applied";

bool On() {
    return CVarGetInteger(CVAR_MODERN_CONTROLS, 0) != 0;
}

std::string SavedName(const char* cvar) {
    return std::string(kSavedPrefix) + cvar;
}

void Set(const TakenOver& t, float value) {
    if (t.isFloat) {
        CVarSetFloat(t.cvar, value);
    } else {
        CVarSetInteger(t.cvar, (int32_t)value);
    }
    ShipInit::Init(t.cvar);
}

// Puts each setting at its value, keeping what the player had, or puts theirs back. Only once each way, so the saved
// values aren't overwritten by the forced ones.
void ApplyTakenOver(bool on) {
    const bool applied = CVarGetInteger(kAppliedCVar, 0) != 0;
    if (on == applied) {
        return;
    }
    for (const TakenOver& t : kTakenOver) {
        const std::string saved = SavedName(t.cvar);
        if (on) {
            CVarSetFloat(saved.c_str(), t.isFloat ? CVarGetFloat(t.cvar, t.value) : (float)CVarGetInteger(t.cvar, -9999));
            Set(t, t.value);
        } else {
            const float was = CVarGetFloat(saved.c_str(), -9999.0f);
            if (!t.isFloat && was == -9999.0f) {
                CVarClear(t.cvar); // it was never set: back to the game's own default
                ShipInit::Init(t.cvar);
            } else {
                Set(t, was);
            }
            CVarClear(saved.c_str());
        }
    }
    CVarSetInteger(kAppliedCVar, on);
    Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

// ---- The controller ---------------------------------------------------------------------------------------------

// The four face buttons by where they are, whatever they're labelled.
enum class Face { South, East, West, North };

SDL_GameControllerButton FaceButton(SDL_GameController* pad, Face face) {
    // Nintendo pads report their buttons by label: A is on the right, X at the top.
    const SDL_GameControllerType type = pad != nullptr ? SDL_GameControllerGetType(pad) : SDL_CONTROLLER_TYPE_UNKNOWN;
    const bool nintendo = (type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO ||
                           type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) &&
                          SDL_GetHintBoolean(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, SDL_TRUE);
    static constexpr SDL_GameControllerButton kPlain[] = { SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
                                                           SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y };
    static constexpr SDL_GameControllerButton kNintendo[] = { SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_A,
                                                              SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_X };
    return (nintendo ? kNintendo : kPlain)[(int)face];
}

// One place on the controller. Face buttons by position; the rest are SDL's.
struct Place {
    bool face = false;
    Face where = Face::South;
    int sdl = -1;                       // an SDL_GameControllerButton
    SDL_GameControllerAxis trigger = SDL_CONTROLLER_AXIS_INVALID;
};
constexpr Place FacePlace(Face f) {
    return { true, f, -1, SDL_CONTROLLER_AXIS_INVALID };
}
constexpr Place ButtonPlace(int b) {
    return { false, Face::South, b, SDL_CONTROLLER_AXIS_INVALID };
}
constexpr Place TriggerPlace(SDL_GameControllerAxis a) {
    return { false, Face::South, -1, a };
}

// The item carousel (QuickItems.cpp) keeps the chosen item on C-Left, and the right trigger presses it.
constexpr int kItemButtonSlot = EQUIP_SLOT_C_LEFT;
constexpr uint32_t kItemButton = BTN_CLEFT;

// What each place does: an N64 button, or one of Modern Controls' own.
enum class Does {
    Button, PutAway, NextItem, PreviousItem, BrowseNext, BrowsePrevious, UseItem, Shield, Equip
};
// Where in the pause screen a binding works: anywhere, only on the item and mask pages, or everywhere but there.
enum class Pages { Any, Equip, NotEquip };
struct Binding {
    Place place;
    Does does;
    uint32_t n64 = 0;        // for Does::Button
    Pages pages = Pages::Any;
};

// While playing.
const Binding kPlaying[] = {
    { FacePlace(Face::East), Does::Button, BTN_A },        // talk, open, pick up, roll; hold to dash
    { FacePlace(Face::West), Does::Button, BTN_B },        // attack
    { FacePlace(Face::North), Does::Button, BTN_CUSTOM_JUMP },
    { FacePlace(Face::South), Does::PutAway },
    { TriggerPlace(SDL_CONTROLLER_AXIS_TRIGGERLEFT), Does::Button, BTN_Z },
    { TriggerPlace(SDL_CONTROLLER_AXIS_TRIGGERLEFT), Does::Shield },
    { TriggerPlace(SDL_CONTROLLER_AXIS_TRIGGERRIGHT), Does::UseItem },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), Does::PreviousItem },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), Does::NextItem },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_RIGHTSTICK), Does::Button, BTN_CUSTOM_LOOK }, // look around in first person
    { ButtonPlace(SDL_CONTROLLER_BUTTON_START), Does::Button, BTN_START },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_BACK), Does::Button, BTN_L }, // the map
    { ButtonPlace(SDL_CONTROLLER_BUTTON_MISC1), Does::Button, BTN_L },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_UP), Does::Button, BTN_DUP },    // the chosen mask
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_LEFT), Does::Button, BTN_DLEFT }, // the ocarina
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_RIGHT), Does::Button, BTN_CUP },  // Tatl
    // While the item carousel is open (the world stands still), the D-pad goes along it too.
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_LEFT), Does::BrowsePrevious },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_RIGHT), Does::BrowseNext },
};

// What the buttons do while playing, in words, for the picture in the menu (ModernControls::WhatButtonsDo). Places
// without a binding, such as the sticks, are here too. Keep in step with kPlaying.
struct Job {
    const char* place; // as on ControllerView's drawings: Xbox names by position (A at the bottom, Y at the top)
    const char* does;
};
const Job kPlayingJobs[] = {
    { "LeftStick", "Move" },
    { "RightStick", "Camera" },
    { "RS", "Look around" },
    { "B", "Talk, open, roll (hold: dash)" },
    { "X", "Attack" },
    { "Y", "Jump (in water: dash)" },
    { "A", "Put away" },
    { "LT", "Target, shield" },
    { "RT", "Use item" },
    { "LB", "Previous item (hold: all items)" },
    { "RB", "Next item (hold: all items)" },
    { "DpadUp", "Mask" },
    { "DpadLeft", "Ocarina" },
    { "DpadRight", "Tatl" },
    { "Menu", "Pause" },
    { "View", "Map" },
};

// In the pause screen, text boxes, the title and file select: what modern menus do.
const Binding kMenus[] = {
    { FacePlace(Face::East), Does::Button, BTN_A },
    { FacePlace(Face::South), Does::Button, BTN_B },
    { TriggerPlace(SDL_CONTROLLER_AXIS_TRIGGERLEFT), Does::Button, BTN_Z },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), Does::Button, BTN_Z },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), Does::Button, BTN_R },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_START), Does::Button, BTN_START },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_BACK), Does::Button, BTN_START },
};

// The pause screen. On the item and mask pages the button where a Switch pad has A equips what's under the cursor
// (items on the item button, masks on D-pad up), whatever page; the item's description moves to the top face button.
// Nothing else equips here.
const Face kEquipFace = Face::East;
const Binding kPauseScreen[] = {
    { FacePlace(kEquipFace), Does::Button, BTN_A, Pages::NotEquip },
    { FacePlace(kEquipFace), Does::Equip, 0, Pages::Equip },
    { FacePlace(Face::North), Does::Button, BTN_A, Pages::Equip }, // the item's description
    { FacePlace(Face::South), Does::Button, BTN_B },
    { TriggerPlace(SDL_CONTROLLER_AXIS_TRIGGERLEFT), Does::Button, BTN_Z },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), Does::Button, BTN_Z },  // previous page
    { ButtonPlace(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), Does::Button, BTN_R }, // next page
    { ButtonPlace(SDL_CONTROLLER_BUTTON_START), Does::Button, BTN_START },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_BACK), Does::Button, BTN_START },
};

// Playing the ocarina, as the Switch 2's Ocarina of Time: the notes from low to high on L, R, A, Y and X (by position
// on the pad, so Xbox's LB, RB, B, X and Y), B to stop. The D-pad plays the four C notes too.
const Binding kOcarina[] = {
    { ButtonPlace(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), Does::Button, BTN_A },      // D
    { ButtonPlace(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), Does::Button, BTN_CDOWN }, // F
    { FacePlace(Face::East), Does::Button, BTN_CRIGHT },                           // A
    { FacePlace(Face::West), Does::Button, BTN_CLEFT },                            // B
    { FacePlace(Face::North), Does::Button, BTN_CUP },                             // high D
    { FacePlace(Face::South), Does::Button, BTN_B },                               // stop
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_UP), Does::Button, BTN_CUP },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_LEFT), Does::Button, BTN_CLEFT },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_RIGHT), Does::Button, BTN_CRIGHT },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_DPAD_DOWN), Does::Button, BTN_CDOWN },
    { ButtonPlace(SDL_CONTROLLER_BUTTON_START), Does::Button, BTN_START },
};

struct Layout {
    const Binding* bindings;
    size_t count;
};
template <size_t N> constexpr Layout LayoutOf(const Binding (&b)[N]) {
    return { b, N };
}

// The ocarina's own mode stays set for a while after it's put away, so the message box (which plays it) says too.
bool PlayingOcarina() {
    const MessageContext& msg = gPlayState->msgCtx;
    return msg.ocarinaMode != OCARINA_MODE_NONE && msg.ocarinaMode != OCARINA_MODE_END && msg.msgMode != MSGMODE_NONE;
}

Layout CurrentLayout() {
    if (gPlayState == nullptr || gSaveContext.gameMode != GAMEMODE_NORMAL) {
        return LayoutOf(kMenus);
    }
    if (IS_PAUSED(&gPlayState->pauseCtx)) {
        return LayoutOf(kPauseScreen);
    }
    if (PlayingOcarina()) {
        return LayoutOf(kOcarina);
    }
    if (gPlayState->msgCtx.msgMode != MSGMODE_NONE) {
        return LayoutOf(kMenus);
    }
    return LayoutOf(kPlaying);
}

bool OnEquipPage() {
    return gPlayState != nullptr && IS_PAUSED(&gPlayState->pauseCtx) &&
           (gPlayState->pauseCtx.pageIndex == PAUSE_ITEM || gPlayState->pauseCtx.pageIndex == PAUSE_MASK);
}

bool WorksNow(const Binding& b) {
    switch (b.pages) {
        case Pages::Any:
            return true;
        case Pages::Equip:
            return OnEquipPage();
        case Pages::NotEquip:
            return !OnEquipPage();
    }
    return false;
}

// Buttons that do something else while Link swims as one form: as Zora Link, jump becomes the game's A, which swims
// fast. (Human Link's dash is SwimDash.h: his A dives.)
struct InWater {
    PlayerTransformation form;
    uint32_t button, becomes;
};
constexpr InWater kInWater[] = {
    { PLAYER_FORM_ZORA, BTN_CUSTOM_JUMP, BTN_A },
};

bool Swimming() {
    return gPlayState != nullptr && !IS_PAUSED(&gPlayState->pauseCtx) &&
           (GET_PLAYER(gPlayState)->stateFlags1 & PLAYER_STATE1_8000000);
}

// What a binding's game button presses right now.
uint32_t GameButton(uint32_t n64) {
    if (Swimming()) {
        for (const InWater& w : kInWater) {
            if (n64 == w.button && GET_PLAYER(gPlayState)->transformation == w.form) {
                return w.becomes;
            }
        }
    }
    return n64;
}

// What equipping in the pause screen presses for the game: items go on the item button, masks on D-pad up.
uint32_t EquipButton() {
    return gPlayState != nullptr && gPlayState->pauseCtx.pageIndex == PAUSE_MASK ? BTN_DUP : kItemButton;
}

bool Held(SDL_GameController* pad, const Place& place) {
    if (place.trigger != SDL_CONTROLLER_AXIS_INVALID) {
        return SDL_GameControllerGetAxis(pad, place.trigger) > 32767 / 4;
    }
    const int button = place.face ? FaceButton(pad, place.where) : place.sdl;
    // Buttons something else has taken for now (photo mode's camera buttons) don't reach Link.
    if (Ship::Context::GetRawInstance()->GetControlDeck()->ButtonKeptFromGame(button)) {
        return false;
    }
    return SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)button) != 0;
}

std::vector<SDL_GameController*> Pads() {
    std::vector<SDL_GameController*> pads;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_GameController* pad = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i))) {
            pads.push_back(pad);
        }
    }
    return pads;
}

// ---- The item button and the D-pad ------------------------------------------------------------------------------

// What each D-pad direction holds while Modern Controls is on, as in the remake: up the mask you choose in the pause
// screen, left the ocarina, right Tatl (her own button, so the item there is cleared to give her the spot), down
// nothing yet. Indices are the game's: right, left, down, up.
enum class DpadHolds { Chosen, Ocarina, Nothing };
constexpr DpadHolds kDpadHolds[4] = { DpadHolds::Nothing, DpadHolds::Ocarina, DpadHolds::Nothing, DpadHolds::Chosen };

// Puts an item on a D-pad direction, and its icon on the HUD, when it isn't there already.
void PutOnDpad(int direction, u8 item, u8 slot) {
    auto& dpad = gSaveContext.save.shipSaveInfo.dpadEquips;
    if (dpad.dpadItems[0][direction] == item && dpad.dpadSlots[0][direction] == slot) {
        return;
    }
    dpad.dpadItems[0][direction] = item;
    dpad.dpadSlots[0][direction] = slot;
    if (item != ITEM_NONE) {
        Interface_Dpad_LoadItemIcon(gPlayState, EQUIP_SLOT_D_RIGHT + direction);
    }
}

void ArrangeDpad() {
    for (int direction = 0; direction < 4; direction++) {
        switch (kDpadHolds[direction]) {
            case DpadHolds::Chosen:
                break;
            case DpadHolds::Ocarina:
                if (INV_CONTENT(ITEM_OCARINA_OF_TIME) == ITEM_OCARINA_OF_TIME) {
                    PutOnDpad(direction, ITEM_OCARINA_OF_TIME, SLOT_OCARINA);
                }
                break;
            case DpadHolds::Nothing:
                PutOnDpad(direction, ITEM_NONE, SLOT_NONE);
                break;
        }
    }
}

void KeepDpadArranged() {
    if (On() && gPlayState != nullptr && gSaveContext.gameMode == GAMEMODE_NORMAL) {
        ArrangeDpad();
    }
}

// ---- Turning presses into what the game sees ----------------------------------------------------------------------

struct Edges {
    std::array<bool, 32> was = {};
    bool Pressed(size_t i, bool now) {
        const bool pressed = now && !was[i];
        was[i] = now;
        return pressed;
    }
};

constexpr int kShieldDelayPolls = 3;
constexpr uint32_t kAttackButtons = BTN_A | BTN_B | BTN_CUSTOM_JUMP | kItemButton;    // game frames between the target button and the shield
constexpr uint32_t kHoldForRow = 200; // milliseconds a shoulder button is held before the item carousel opens; shorter is a tap

// The left stick, pushed sideways, goes along the open item carousel: one step, then repeating while held.
constexpr float kBrowsePush = 0.5f;          // of the stick's reach
constexpr uint32_t kBrowseFirstRepeat = 260; // milliseconds
constexpr uint32_t kBrowseNextRepeat = 90;

// Either stick browses the open carousel; whichever is pushed furthest counts.
constexpr SDL_GameControllerAxis kBrowseAxes[] = { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_RIGHTX };

void BrowseWithStick(const std::vector<SDL_GameController*>& pads) {
    static int sDirection = 0;
    static uint32_t sNextStep = 0;
    float x = 0.0f;
    for (SDL_GameController* pad : pads) {
        for (SDL_GameControllerAxis stick : kBrowseAxes) {
            const float axis = SDL_GameControllerGetAxis(pad, stick) / 32767.0f;
            x = std::fabs(axis) > std::fabs(x) ? axis : x;
        }
    }
    const int direction = QuickItems_View() == nullptr ? 0 : x > kBrowsePush ? 1 : x < -kBrowsePush ? -1 : 0;
    const uint32_t now = SDL_GetTicks();
    if (direction != sDirection) {
        sDirection = direction;
        sNextStep = now + kBrowseFirstRepeat;
        if (direction != 0) {
            QuickItems_Browse(direction);
        }
    } else if (direction != 0 && now >= sNextStep) {
        sNextStep = now + kBrowseNextRepeat;
        QuickItems_Browse(direction);
    }
}

uint32_t Rewrite(const Layout& layout, const std::vector<SDL_GameController*>& pads) {
    static Edges sEdges;
    static std::array<uint32_t, 32> sHeldSince = {};
    uint32_t buttons = 0;
    bool attacking = false, shield = false;
    for (size_t i = 0; i < layout.count && i < sEdges.was.size(); i++) {
        const Binding& b = layout.bindings[i];
        bool held = false;
        for (SDL_GameController* pad : pads) {
            held = held || Held(pad, b.place);
        }
        held = held && WorksNow(b);
        const bool pressed = sEdges.Pressed(i, held);
        switch (b.does) {
            case Does::Button:
                buttons |= held ? GameButton(b.n64) : 0;
                attacking = attacking || (held && (b.n64 & (BTN_A | BTN_B | BTN_CUSTOM_JUMP)));
                break;
            case Does::PutAway:
                // The game puts things away with A when that's what A would do.
                if (held && gPlayState != nullptr && gPlayState->interfaceCtx.aButtonDoAction == DO_ACTION_PUTAWAY) {
                    buttons |= BTN_A;
                }
                break;
            case Does::BrowseNext:
            case Does::BrowsePrevious:
                if (pressed && QuickItems_View() != nullptr) {
                    QuickItems_Browse(b.does == Does::BrowseNext ? 1 : -1);
                }
                break;
            case Does::NextItem:
            case Does::PreviousItem:
                // The other shoulder button, while one holds the carousel open, goes along it.
                if (pressed && QuickItems_View() != nullptr) {
                    QuickItems_Browse(b.does == Does::NextItem ? 1 : -1);
                    sHeldSince[i] = 0;
                    break;
                }
                // Tapped: the next item in the carousel. Held: the carousel opens (QuickItems.cpp), and letting
                // go takes the item chosen there.
                if (pressed) {
                    sHeldSince[i] = SDL_GetTicks();
                } else if (!held && sHeldSince[i] != 0) {
                    if (SDL_GetTicks() - sHeldSince[i] < kHoldForRow) {
                        if (gPlayState != nullptr) {
                            QuickItems_Step(gPlayState, b.does == Does::NextItem ? 1 : -1);
                        }
                    }
                    sHeldSince[i] = 0;
                }
                if (held && sHeldSince[i] != 0 && SDL_GetTicks() - sHeldSince[i] >= kHoldForRow) {
                    buttons |= BTN_CUSTOM_QUICK_ITEMS;
                }
                break;
            case Does::UseItem:
                buttons |= held ? kItemButton : 0;
                attacking = attacking || held;
                break;
            case Does::Shield:
                shield = held;
                break;
            case Does::Equip:
                buttons |= held ? EquipButton() : 0;
                break;
        }
    }
    // The shield comes up a moment after the target button, so Link locks on to an enemy first (the game doesn't
    // lock on while the shield is up). It goes down for anything else he does.
    static int sShieldPolls = 0;
    static bool sShieldWasUp = false;
    sShieldPolls = shield ? sShieldPolls + 1 : 0;
    const bool shieldUp = sShieldPolls > kShieldDelayPolls && !attacking;
    if (shieldUp) {
        buttons |= BTN_R;
    } else if (sShieldWasUp) {
        // The game drops an attack pressed on the frame the shield goes down (as when the target dies and the
        // shield stays up): it's held back one poll, so it arrives as a fresh press.
        buttons &= ~kAttackButtons;
    }
    sShieldWasUp = shieldUp;
    BrowseWithStick(pads);
    return buttons;
}

void Register() {
    // Saved settings are put back in place at start, in case the game was closed with it on.
    ApplyTakenOver(On());
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnGameStateUpdate>([]() { KeepDpadArranged(); });
    // No black bars while targeting, as in the remake; cutscenes keep theirs.
    REGISTER_VB_SHOULD(VB_DISABLE_LETTERBOX, {
        if (On() && gPlayState != nullptr && !Play_InCsMode(gPlayState)) {
            *should = true;
        }
    });
}

RegisterShipInitFunc sInit(Register);

} // namespace

bool ModernControls::TakesOver(const char* cvar) {
    if (!On() || cvar == nullptr) {
        return false;
    }
    for (const TakenOver& t : kTakenOver) {
        if (strcmp(t.cvar, cvar) == 0) {
            return true;
        }
    }
    return false;
}

void ModernControls::Apply() {
    ApplyTakenOver(On());
    KeepDpadArranged();
}

namespace {
// The engine's name for a place on the controller, as the HUD draws it.
std::string NameOf(const Place& place, SDL_GameController* pad) {
    if (place.trigger != SDL_CONTROLLER_AXIS_INVALID) {
        return place.trigger == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? "LT" : "RT";
    }
    const int button = place.face ? FaceButton(pad, place.where) : place.sdl;
    const char* name = SDL_GameControllerGetStringForButton((SDL_GameControllerButton)button);
    static const std::pair<const char*, const char*> kNames[] = {
        { "a", "A" },          { "b", "B" },          { "x", "X" },
        { "y", "Y" },          { "start", ICON_FA_BARS }, { "back", "View" },
        { "leftshoulder", "LB" }, { "rightshoulder", "RB" }, { "rightstick", "RS" },
        { "dpup", "D-Pad Up" }, { "dpdown", "D-Pad Down" }, { "dpleft", "D-Pad Left" },
        { "dpright", "D-Pad Right" }, { "misc1", "Share" },
    };
    for (const auto& [sdl, engine] : kNames) {
        if (name != nullptr && strcmp(name, sdl) == 0) {
            return engine;
        }
    }
    return "";
}
} // namespace

std::string ModernControls::TurnInput() {
    const std::vector<SDL_GameController*> pads = Pads();
    for (const Binding& b : kPlaying) {
        if (b.does == Does::NextItem) {
            return NameOf(b.place, pads.empty() ? nullptr : pads.front());
        }
    }
    return "";
}

std::string ModernControls::PauseEquipInput() {
    const std::vector<SDL_GameController*> pads = Pads();
    return On() ? NameOf(FacePlace(kEquipFace), pads.empty() ? nullptr : pads.front()) : "";
}

bool ModernControls::JumpSwimsFast() {
    return On() && (GameButton(BTN_CUSTOM_JUMP) == BTN_A || SwimDash_Available());
}

std::vector<ModernControls::ButtonJob> ModernControls::WhatButtonsDo() {
    std::vector<ButtonJob> jobs;
    for (const Job& job : kPlayingJobs) {
        jobs.push_back({ job.place, job.does });
    }
    return jobs;
}

namespace {
// The input in `layout` that sends this N64 button, by its name; empty when none does.
std::string InputIn(const Layout& layout, uint32_t n64Button) {
    const std::vector<SDL_GameController*> pads = Pads();
    SDL_GameController* pad = pads.empty() ? nullptr : pads.front();
    for (size_t i = 0; i < layout.count; i++) {
        const Binding& b = layout.bindings[i];
        const bool match = WorksNow(b) && ((b.does == Does::Button && b.n64 == n64Button) ||
                                           (b.does == Does::UseItem && kItemButton == n64Button) ||
                                           (b.does == Does::Equip && EquipButton() == n64Button));
        if (!match) {
            continue;
        }
        return NameOf(b.place, pad);
    }
    return "";
}
} // namespace

std::string ModernControls::InputFor(uint32_t n64Button) {
    return On() ? InputIn(CurrentLayout(), n64Button) : "";
}

std::string ModernControls::InputInWords(uint32_t n64Button) {
    if (!On()) {
        return "";
    }
    return InputIn(gPlayState != nullptr && PlayingOcarina() ? LayoutOf(kOcarina) : LayoutOf(kPlaying), n64Button);
}

std::string ModernControls::OcarinaInputFor(uint32_t n64Button) {
    return On() ? InputIn(LayoutOf(kOcarina), n64Button) : "";
}


// Where the HUD goes, as in the remake: hearts, the sword and the D-pad items top left, one item slot top right with
// the row's dots above it, the map bottom right.
struct HudSpot {
    HudEditorElementID element;
    HudEditorElementMode mode;
    int x, y; // 320x240 units, from the edge the mode names
};
// Top left, close to the edges: hearts, magic, then the D-pad (mask above, ocarina left, Tatl right). Top right: the
// sword and the action beside the one item slot.
const HudSpot kHudSpots[] = {
    { HUD_EDITOR_ELEMENT_HEARTS, HUD_EDITOR_ELEMENT_MODE_MOVABLE_LEFT, 14, 12 },
    { HUD_EDITOR_ELEMENT_MAGIC_METER, HUD_EDITOR_ELEMENT_MODE_MOVABLE_LEFT, 2, 20 },
    { HUD_EDITOR_ELEMENT_D_PAD, HUD_EDITOR_ELEMENT_MODE_MOVABLE_LEFT, 20, 45 }, // just under the magic meter
    { HUD_EDITOR_ELEMENT_C_UP, HUD_EDITOR_ELEMENT_MODE_HIDDEN, 0, 0 }, // Tatl is drawn beside the D-pad instead
    { HUD_EDITOR_ELEMENT_B, HUD_EDITOR_ELEMENT_MODE_MOVABLE_RIGHT, 262, 17 },
    { HUD_EDITOR_ELEMENT_A, HUD_EDITOR_ELEMENT_MODE_MOVABLE_RIGHT, 236, 14 },
    { HUD_EDITOR_ELEMENT_START, HUD_EDITOR_ELEMENT_MODE_HIDDEN, 0, 0 },
};
constexpr float kHudScale = 0.75f; // the buttons, smaller than the game's
constexpr int kItemX = 296, kItemY = 16; // the one item slot

extern "C" int ModernControls_HudPlace(int element, int* mode, int* x, int* y, float* scale) {
    *scale = kHudScale;
    if (!On() || gPlayState == nullptr) {
        return false;
    }
    if (IS_PAUSED(&gPlayState->pauseCtx)) {
        // The pause screen keeps the game's HUD, without what Modern Controls doesn't use there.
        static constexpr int kHiddenWhilePaused[] = { HUD_EDITOR_ELEMENT_D_PAD, HUD_EDITOR_ELEMENT_C_DOWN,
                                                      HUD_EDITOR_ELEMENT_C_RIGHT };
        for (int hidden : kHiddenWhilePaused) {
            if (element == hidden) {
                *mode = HUD_EDITOR_ELEMENT_MODE_HIDDEN;
                *x = *y = 0;
                return true;
            }
        }
        return false;
    }
    static constexpr int kSlots[] = { HUD_EDITOR_ELEMENT_C_LEFT, HUD_EDITOR_ELEMENT_C_DOWN, HUD_EDITOR_ELEMENT_C_RIGHT };
    for (int i = 0; i < 3; i++) {
        if (element == kSlots[i]) {
            const bool chosen = ModernControls_ItemSlot() == EQUIP_SLOT_C_LEFT + i;
            *mode = chosen ? HUD_EDITOR_ELEMENT_MODE_MOVABLE_RIGHT : HUD_EDITOR_ELEMENT_MODE_HIDDEN;
            *x = kItemX;
            *y = kItemY;
            return true;
        }
    }
    for (const HudSpot& spot : kHudSpots) {
        if (spot.element == element) {
            *mode = spot.mode;
            *x = spot.x;
            *y = spot.y;
            return true;
        }
    }
    return false;
}

extern "C" int ModernControls_On(void) {
    return On();
}

extern "C" int ModernControls_ItemSlot(void) {
    return kItemButtonSlot;
}

extern "C" int ModernControls_AButtonLabel(int doAction, int zTargeting, int form, int heldItemAction) {
    if (!On()) {
        return doAction;
    }
    // A attacks only while targeting, or as Deku (the spin); running forward it rolls, which has no label.
    const bool attacks = zTargeting || form == PLAYER_FORM_DEKU;
    // Only something in hand can be put away; with nothing in hand the game still says so after A was pressed.
    const bool holdsSomething = heldItemAction >= PLAYER_IA_SWORD_MIN;
    if ((doAction == DO_ACTION_ATTACK && !attacks) || (doAction == DO_ACTION_PUTAWAY && !holdsSomething)) {
        return DO_ACTION_NONE;
    }
    return doAction;
}

// In the pause screen and other menus the D-pad moves the cursor like the left stick, while the stick is left alone.
struct DpadPush {
    SDL_GameControllerButton button;
    int8_t x, y; // which way it pushes the stick
};
constexpr DpadPush kDpadPushes[] = {
    { SDL_CONTROLLER_BUTTON_DPAD_UP, 0, 1 },
    { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0, -1 },
    { SDL_CONTROLLER_BUTTON_DPAD_LEFT, -1, 0 },
    { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 1, 0 },
};
constexpr int8_t kDpadStickPush = 70; // of the N64 stick's +-80 or so: well past where menus move

bool DpadSteers() {
    const Layout layout = CurrentLayout();
    return layout.bindings == kPauseScreen || layout.bindings == kMenus;
}

void SteerWithDpad(OSContPad* pad, const std::vector<SDL_GameController*>& pads) {
    if (pad->stick_x != 0 || pad->stick_y != 0) {
        return;
    }
    for (const DpadPush& push : kDpadPushes) {
        for (SDL_GameController* controller : pads) {
            if (Held(controller, ButtonPlace(push.button))) {
                pad->stick_x = (int8_t)(push.x * kDpadStickPush);
                pad->stick_y = (int8_t)(push.y * kDpadStickPush);
                return;
            }
        }
    }
}

extern "C" void ModernControls_RewritePad(OSContPad* pad) {
    if (!On()) {
        return;
    }
    const std::vector<SDL_GameController*> pads = Pads();
    if (pads.empty()) {
        return; // the keyboard keeps its own mappings
    }
    // Everything the Input Editor mapped to buttons is replaced while a controller is plugged in; the sticks are kept.
    pad->button = Rewrite(CurrentLayout(), pads);
    if (DpadSteers()) {
        SteerWithDpad(pad, pads);
    }
    if (QuickItems_View() != nullptr) {
        // The right stick is browsing the carousel, so the camera stays put.
        pad->right_stick_x = 0;
        pad->right_stick_y = 0;
    }
}
