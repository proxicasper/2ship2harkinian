#ifndef ARTIST_HUB_SAVE_SPINNER_H
#define ARTIST_HUB_SAVE_SPINNER_H

// How the saving spinner looks, on the pause screen's Save page (z_kaleido_save.c) and beside "Autosave"
// (AutosaveSign.cpp): dots in a ring that stay put, each fading out and back in turn, so the brightest one goes round
// clockwise.

#define SAVE_SPINNER_DOTS 8
#define SAVE_SPINNER_DOT 0.45f     // a dot's width, as a share of the ring's radius
#define SAVE_SPINNER_PULSE 1.0f    // seconds for one dot to fade out and back
#define SAVE_SPINNER_FAINTEST 0.15f // a dot's least opacity

#endif
