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
void ArtistHubHud_DrawBadges(PlayState* play);
// The rest return 0 when they drew nothing and the game should draw its own.
/// A button icon in a text box, centred in its letter's space.
int ArtistHubHud_DrawTextButton(Gfx** gfxP, u8 character, f32 x, f32 y, f32 cell, f32 advance, u8 alpha);
/// The pause screen's "previous page" (Z) and "next page" (R) tabs, over the tab's `corners`.
int ArtistHubHud_DrawPauseTab(PlayState* play, int right, const Vtx* corners);
/// Plain hearts, with their own switch.
int ArtistHubHud_DrawHearts(PlayState* play);
/// The open quick item row (QuickItems.h): a shade over the world behind the HUD, then the row.
void ArtistHubHud_DimForQuickItems(PlayState* play);
void ArtistHubHud_DrawQuickItems(PlayState* play);

#ifdef __cplusplus
}
#endif

#endif
