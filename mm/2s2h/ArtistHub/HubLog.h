#pragma once

#include <filesystem>

// The Artist Hub's own log: when a setting is changed, how fast the game draws, and what was going on
// when it stuttered. Stays on this computer; there to be attached to bug reports.
namespace HubLog {

constexpr const char* kOn = "gArtistHub.Log";

std::filesystem::path File();
/// Once per game frame, before it's drawn.
void GameFrame();

} // namespace HubLog
