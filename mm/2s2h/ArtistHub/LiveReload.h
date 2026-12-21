#ifndef ARTIST_HUB_LIVE_RELOAD_H
#define ARTIST_HUB_LIVE_RELOAD_H

// Watches the mods the game was started with. When one is exported again, its textures (normal and other maps
// included), painted grass and drawn water are swapped in the running game. "Artist Hub" > "General".

#define CVAR_LIVE_RELOAD "gArtistHub.LiveReload"

namespace LiveReload {

/// Once per game frame, between two pictures and while no sound is being made: nothing uses the archives then.
void Update();
/// Looks at every mod now, also while watching is off.
void CheckNow();

} // namespace LiveReload

#endif
