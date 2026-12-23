// The H.264 encoder's code (lieff's minih264, public domain), built here on its own: minimp4, which
// VideoRecorder.cpp builds, uses some of the same helper names. It is C: as C++ it does not build on Windows.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define MINIH264_IMPLEMENTATION
#include "mp4/minih264e.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
