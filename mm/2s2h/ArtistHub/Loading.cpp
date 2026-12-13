#include "Loading.h"

#include <chrono>
#include <fast/ShaderMemory.h>

// The graphics driver keeps the shaders it has built, so this is quick unless the game or the driver was updated.
int ArtistHubLoading_Busy(void) {
    return Fast::ShaderMemory::Left() > 0;
}

float ArtistHubLoading_Progress(void) {
    static const auto sStart = std::chrono::steady_clock::now();
    static bool sShown = false;
    const size_t left = Fast::ShaderMemory::Left(), total = Fast::ShaderMemory::Total();
    // A quick start would only flash the bar, so it's for when there's a while to go at the speed so far.
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - sStart).count();
    if (seconds > 0.7 && seconds * left > 1.5 * (total - left)) {
        sShown = true;
    }
    return sShown && total > 0 ? (float)(total - left) / total : -1.0f;
}
