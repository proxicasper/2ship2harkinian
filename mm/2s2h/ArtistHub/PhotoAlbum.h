#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// The pictures taken in photo mode: PNGs in the photos/ folder next to the game, and the album that shows them.
namespace PhotoAlbum {

/// Creates the folder if it isn't there.
std::filesystem::path Folder();
void OpenFolder();
/// Opens a file or folder in the program the player uses for it.
void OpenPath(const std::filesystem::path& path);
/// Writes a picture (RGBA, top row first) beside the game.
void Save(std::vector<uint8_t>&& rgba, uint32_t width, uint32_t height);
/// What became of the last picture, in words, for a few seconds after it was saved. Otherwise empty.
std::string News();
/// The newest pictures, to click on. Draw it inside a menu page.
void Draw();

} // namespace PhotoAlbum
