#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// The pictures taken in photo mode: PNGs in the photos/ folder next to the game, and the album that shows them and the
// videos (VideoRecorder.h).
namespace PhotoAlbum {

#define CVAR_ALBUM_SHOW "gArtistHub.Photo.AlbumShow"
#define CVAR_ALBUM_SORT "gArtistHub.Photo.AlbumSort"

enum Show : int32_t { ALBUM_ALL, ALBUM_PHOTOS, ALBUM_VIDEOS };
enum Sort : int32_t { ALBUM_NEWEST_FIRST, ALBUM_OLDEST_FIRST };

/// Creates the folder if it isn't there.
std::filesystem::path Folder();
void OpenFolder();
/// Opens a file or folder in the program the player uses for it.
void OpenPath(const std::filesystem::path& path);
/// Writes a picture (RGBA, top row first) beside the game.
void Save(std::vector<uint8_t>&& rgba, uint32_t width, uint32_t height);
/// An ordinary PNG file without alpha, from RGBA, top row first.
std::vector<uint8_t> Png(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height);
/// What became of the last picture or video, in words, for a few seconds after it was saved. Otherwise empty.
std::string News();
/// The pictures and videos, to click on. Draw it inside a menu page.
void Draw();

} // namespace PhotoAlbum
