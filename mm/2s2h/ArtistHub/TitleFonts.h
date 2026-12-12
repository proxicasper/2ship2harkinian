#ifndef ARTIST_HUB_TITLE_FONTS_H
#define ARTIST_HUB_TITLE_FONTS_H

// Artist Hub > Title Cards: the font scene title cards are drawn in. Players add their own
// .ttf/.otf files to a "fonts" folder in the app directory; they are loaded at startup.

#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <imgui.h>

namespace Ship {
class GameOverlay;
struct TextStyle;
}

namespace TitleFonts {

struct Entry {
    std::string id;         // stored in the CVar
    std::string label;      // shown in the menu
    std::string overlayKey; // GameOverlay font name; empty for the game's own font
};

// CVar holding the chosen entry's id.
constexpr const char* kCVar = "gArtistHub.TitleCards.Font";
// Id of the game's own title card (no custom font).
constexpr const char* kGameFont = "Game";
// Most player fonts loaded, so the font atlas stays a sensible size.
constexpr size_t kMaxFonts = 16;

// The player's fonts folder (created if missing).
std::filesystem::path Folder();
// Loads Hylia Serif and the player's fonts into the overlay. Call once, before the atlas is built.
void LoadAll(Ship::GameOverlay& overlay);
// Game's own font first, then every font that loaded.
const std::vector<Entry>& Entries();
// The chosen entry for a font setting (the game's own font if the chosen file is gone).
const Entry& Active(const char* cvar = kCVar);
// Font files in the folder that weren't there at startup (checked at most once a second).
std::vector<std::string> NewFiles();
// Font files that couldn't be loaded at startup, with the reason.
const std::vector<std::string>& Skipped();

// ---- Banner: the picture behind area title cards ----
struct Banner {
    std::string id;    // stored in kBannerCVar
    std::string label; // shown in the menu
};
constexpr const char* kBannerCVar = "gArtistHub.TitleCards.Banner";
constexpr const char* kGameBanner = "Game"; // the game's purple banner
constexpr const char* kNoBanner = "None";
// Largest picture side accepted, in pixels.
constexpr int kMaxBannerSide = 4096;

// The banners folder (created if missing).
std::filesystem::path BannerFolder();
// Game's Banner, None, then every PNG in the folder (rescanned at most once a second).
const std::vector<Banner>& Banners();
// The chosen banner's id (the game's banner if the chosen picture is gone).
std::string ActiveBanner();
struct BannerImage {
    ImTextureID texture = nullptr;
    float width = 0.0f, height = 0.0f;
    std::string error; // why the picture couldn't be used, for the menu
};
// The chosen picture, loaded on first use and reloaded when its file changes.
const BannerImage& ActiveBannerImage();

// CVar prefix of a text style ("gArtistHub.TitleCards.Style").
constexpr const char* kTitleStyle = "gArtistHub.TitleCards.Style";

// Default values of a text style, in menu units.
struct StyleDefaults {
    bool shadow = false;
    float shadowDistance = 50.0f; // thousandths of an em
    float shadowAngle = 45.0f;    // degrees
    uint8_t shadowAlpha = 190;
};
StyleDefaults DefaultsFor(const char* prefix);
// Reads a text style from its CVars (menu units: percent, thousandths of an em).
Ship::TextStyle ReadStyle(const char* prefix);

// ---- Dialogue ----
constexpr const char* kDialogueOn = "gArtistHub.Dialogue.Custom";
constexpr const char* kDialogueCVar = "gArtistHub.Dialogue.Font";
constexpr const char* kDialogueStyle = "gArtistHub.Dialogue.Style";
constexpr const char* kDialogueSize = "gArtistHub.Dialogue.Size"; // percent of the game's letter size
// The game's dialogue character codes above 0x7E are its own accented set: their Unicode letters.
unsigned int GameCharToUnicode(unsigned char c);
// Overlay font name of the game's own letters (also holds the button icons).
const char* GameFontKey();

} // namespace TitleFonts

#endif
