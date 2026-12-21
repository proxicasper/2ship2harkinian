#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Films photo mode into an MP4 in the videos/ folder next to the game: the picture without the menu and signs, 60 times
// a second, with the game's sound (Opus). Written by a thread of its own; a picture it has no time for is left out, and the one
// before stays a little longer, so the film never runs slow or fast.
namespace VideoRecorder {

/// Creates the folder if it isn't there.
std::filesystem::path Folder();
/// Films at this size until Stop. Only OpenGL can.
void Start(uint32_t width, uint32_t height);
void Stop();
/// Before the game closes: waits until the videos are whole.
void Finish();
bool IsRecording();
/// The game's sound as it's played: 32 kHz, stereo. From the sound thread.
void Sound(const int16_t* stereo, size_t frames);
/// How long it has been filming.
double Seconds();
/// What became of the last video, once, in words. Otherwise empty.
std::string News();
/// The small picture (a PNG) and the length that Start and Stop put at the end of a video. False for other videos.
bool ReadCover(const std::filesystem::path& video, std::vector<uint8_t>& png, double& seconds);

} // namespace VideoRecorder
