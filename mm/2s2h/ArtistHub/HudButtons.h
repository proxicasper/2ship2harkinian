#ifndef ARTIST_HUB_HUD_BUTTONS_H
#define ARTIST_HUB_HUD_BUTTONS_H

// The HUD's buttons drawn as plain badges naming the buttons the player really presses: whichever
// controller (or keyboard) was used last, following its mappings. "Artist Hub" > "HUD".

#ifdef __cplusplus
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <imgui.h>
#include "HudPictures.h"

namespace HudButtons {
// Hands over every built-in picture with its name in the hud folder ("Buttons/Xbox/A").
void Originals(const std::function<void(const std::string&, const HudPictures::Image&)>& write);
// Saves a picture as a PNG.
bool SavePicture(const std::filesystem::path& path, int w, int h, const std::vector<uint8_t>& rgba);
// The picture for a button character in custom dialogue text, and its size in the HUD's 320x240
// units. False when the game's own icon should be drawn.
bool TextPicture(unsigned char character, float cell, ImTextureID& texture, ImVec2& size);

// The player's own symbols, one for each place on the controller ("LT", "DpadUp", "LeftStick"…).
struct SymbolGroup {
    std::string title;
    std::vector<std::string> names;
};
std::vector<SymbolGroup> Symbols();
// Holds a symbol's name, "Custom" for the player's own text, or nothing for Automatic.
std::string SymbolCVar(const std::string& place);
std::string TextCVar(const std::string& place);
// Badges for the menu, `face` pixels tall. 0 when there's none.
ImTextureID SymbolPicture(const std::string& name, int face, ImVec2& size);
// The button that does what this N64 button does, on whichever controller or keyboard is being used.
ImTextureID ButtonPicture(uint32_t n64Button, int face, ImVec2& size);
ImTextureID PlacePicture(const std::string& place, int face, ImVec2& size);
// Whether that button is being pressed right now.
bool IsHeld(const std::string& place, int port = 0);

// For the pictures of controllers (ControllerView.h).
constexpr uint32_t kStickInput = 0xFFFFFFFF; // the N64 stick, among its buttons
bool HasPad(int port);
// The drawing that looks like the controller that's plugged in ("PS5"); nothing without one.
std::string PadDrawing(int port);
// Where on the controller an N64 button is: the places it's mapped to.
std::vector<std::string> PlacesFor(uint32_t button, int port);
// The symbol of what an N64 button is mapped to, on the controller or the keyboard.
ImTextureID InputPicture(uint32_t button, int port, bool keys, int face, ImVec2& size);
} // namespace HudButtons

extern "C" {
#endif

#include "z64.h"

/// True when the buttons below replace the game's own.
int ArtistHubHud_On(void);
/// Behind the items: the see-through round slots, the Start and Tatl (C-Up) prompts. `tatlAlpha`
/// is 0 when the Tatl prompt isn't showing.
void ArtistHubHud_DrawSlots(PlayState* play, int tatlAlpha, TexturePtr tatlLabel);
/// Over the items: each slot's button, and the A button with what it does now.
/// True while the pause screen's prompts (Start, B and A with their words) are drawn in one row by the HUD, so the game
/// leaves out its own B word.
int ArtistHubHud_DrawsPausePrompts(PlayState* play);
void ArtistHubHud_DrawBadges(PlayState* play);
// The rest return 0 when they drew nothing and the game should draw its own.
/// A button icon in a text box, centred in its letter's space.
int ArtistHubHud_DrawTextButton(Gfx** gfxP, u8 character, f32 x, f32 y, f32 cell, f32 advance, u8 alpha);
/// The pause screen's "previous page" (Z) and "next page" (R) tabs, over the tab's `corners`.
int ArtistHubHud_DrawPauseTab(PlayState* play, int right, const Vtx* corners);
/// Modern Controls' button for putting the item under the cursor in the carousel, instead of the C buttons before
/// "to Equip" (over `corners`).
int ArtistHubHud_DrawEquipPrompt(PlayState* play, const Vtx* corners);
/// An ocarina note (`note` is OCARINA_BTN_A…C_UP) as the button that plays it, with Modern Controls or the HUD's
/// badges: on the pause screen over the note icon's `corners`, or in a text box in the screen's own space (a `cell`
/// wide square at x, y). `greyedOut` draws it grey, as the game does with notes still to play.
int ArtistHubHud_DrawOcarinaNote(PlayState* play, int note, const Vtx* corners, int greyedOut, int alpha);
int ArtistHubHud_DrawOcarinaNoteOnScreen(Gfx** gfxP, int note, f32 x, f32 y, f32 cell, int greyedOut, int alpha);
/// The open quick item row (QuickItems.h): a shade over the world behind the HUD, then the row.
void ArtistHubHud_DimForQuickItems(PlayState* play);
void ArtistHubHud_DrawQuickItems(PlayState* play);

#ifdef __cplusplus
}
#endif

#endif
