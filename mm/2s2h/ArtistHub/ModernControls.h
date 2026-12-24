#ifndef ARTIST_HUB_MODERN_CONTROLS_H
#define ARTIST_HUB_MODERN_CONTROLS_H

// Modern Controls ("Artist Hub" > "Other"): the controller works like the Ocarina of Time remake's. The left trigger
// targets (and raises the shield), the shoulder buttons turn the item carousel (tap for the next item, hold to open it)
// and the right trigger uses the item, the face buttons act, put away, jump and attack, and the right stick only moves
// the camera (click it to look around in first person). On the D-pad: up the mask chosen in the pause screen, left the
// ocarina, right Tatl. The HUD moves to match. kPlayingJobs (ModernControls.cpp) says it in words for the menu.
//
// It replaces the Input Editor's mappings for controllers (not the keyboard), and takes over the settings in
// kTakenOver (ModernControls.cpp), which are greyed out in the menus while it's on. What they were is put back when
// it's turned off.

#define CVAR_MODERN_CONTROLS "gArtistHub.ModernControls"

#ifdef __cplusplus
#include <string>
#include <vector>

namespace ModernControls {
/// A place on the controller (as ControllerView's drawings name it, such as "RT" or "DpadLeft") and what it does.
struct ButtonJob {
    std::string place;
    std::string does;
};
/// What each place on the controller does while playing with Modern Controls, for the picture in the menu.
std::vector<ButtonJob> WhatButtonsDo();
/// True when this setting is decided by Modern Controls right now.
bool TakesOver(const char* cvar);
/// The controller input (the engine's own name, such as "RT" or "D-Pad Left") that does what this N64 button does,
/// for the HUD. Empty when Modern Controls is off or nothing does.
std::string InputFor(uint32_t n64Button);
/// The same for buttons named in dialogue: what does it while playing, not in the text box that names it.
std::string InputInWords(uint32_t n64Button);
/// The input that plays the ocarina note of this N64 button (BTN_A, BTN_CDOWN…) while playing; empty when off.
std::string OcarinaInputFor(uint32_t n64Button);
/// True while the jump button dashes in water (Zora Link, or human Link with SwimDash.h), for the HUD's "Dash".
bool JumpSwimsFast();
/// Applies or undoes the settings it takes over, after the switch changed.
void Apply();
/// The controller input that turns the item carousel to the next item ("RB"), for the HUD.
std::string TurnInput();
/// The controller input that equips in the pause screen, for its "to Equip" prompt. The same on every page.
std::string PauseEquipInput();
} // namespace ModernControls

extern "C" {
#endif

#include "z64.h"

/// True while Modern Controls is on.
int ModernControls_On(void);
/// Rewrites what the controllers send, once each time they're read. Does nothing while it's off.
void ModernControls_RewritePad(OSContPad* pad);
/// Where the HUD puts this element while Modern Controls is on (a HudEditorElementMode, 320x240 units, a size). False to
/// leave it to the HUD Editor.
int ModernControls_HudPlace(int element, int* mode, int* x, int* y, float* scale);
/// The item button the right trigger uses (EQUIP_SLOT_C_LEFT): the item carousel puts its choice there.
int ModernControls_ItemSlot(void);
/// What A's label shows, given what the game picked: the game's labels that don't say what A does (Attack while
/// running, Put Away with nothing in hand) become no label. Unchanged while Modern Controls is off.
int ModernControls_AButtonLabel(int doAction, int zTargeting, int form, int heldItemAction);

#ifdef __cplusplus
}
#endif

#endif
