#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// The hud/ folder next to the game: every picture on the HUD under its own name, to be replaced with the
// player's own PNG or SVG. Pictures left as they were written keep the game's own look.
namespace HudPictures {

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba; // straight alpha
};

/// Creates the folder if it isn't there.
std::filesystem::path Folder();
/// Writes every picture that isn't there yet, and never touches one that is. Returns what happened, in words.
std::string Create();
/// The player's own picture for "Buttons/Xbox/A", or an empty path while it's missing or unchanged.
std::filesystem::path Find(const std::string& name);
/// A PNG at its own size, or an SVG drawn `height` pixels tall. False if it can't be read.
bool Load(const std::filesystem::path& path, int height, Image& out);
/// A PNG that's already in memory.
bool Read(const std::vector<uint8_t>& png, Image& out);
/// Once per game frame: notices changed files, and swaps the game's own HUD pictures for the player's.
void Update();

} // namespace HudPictures
