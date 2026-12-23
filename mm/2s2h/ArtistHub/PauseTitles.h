#ifndef ARTIST_HUB_PAUSE_TITLES_H
#define ARTIST_HUB_PAUSE_TITLES_H

// Titles for pause pages the game has no pictures for, written with the Biolinum font (fonts/LinBiolinum_Bd.otf, Open
// Font License) the way the game's own are drawn; the A button's words
// use Patrick Hand (fonts/PatrickHand-Regular.ttf) at an HD texture pack's size, to sit beside its hand-drawn words. Made once, the first time they're asked for.

#ifdef __cplusplus
extern "C" {
#endif

/// A page's title strip (80x32 IA8, the top middle of its background): `strip` with its writing rubbed out and
/// `title` engraved in its place. `strip` is the game's texture; the result is kept for the whole game.
/// With "Match HD Texture Pack" on and a pack that replaces `strip`, it is made at the pack's size.
const void* PauseTitles_TitleStrip(const char* strip, const char* title);
/// A "To <page>" label (128x16 IA4: white letters with a black edge, coloured by the pause screen). `likeLabel` is
/// one of the game's own labels, whose texture-pack replacement sets the size of an HD label.
const void* PauseTitles_ToLabel(const char* label, const char* likeLabel);
/// A word for under the A button (48x16 IA4, the same look as the "To <page>" labels), such as "Dash". `likeWord` is
/// one of the game's own A button words, whose texture-pack replacement sets the size of an HD word.
const void* PauseTitles_ActionWord(const char* word, const char* likeWord);
/// Any words, `width` x 16 IA4 (`width` even), in the "To <page>" label look: white letters with a black edge. At an
/// HD texture pack's size with "Match HD Texture Pack" on.
const void* PauseTitles_Word(const char* text, int width);
/// PauseTitles_Word, starting at the picture's left edge instead of centred.
const void* PauseTitles_LeftWord(const char* text, int width);
/// One of the game's A button words (a do_action_static texture) written again like PauseTitles_ActionWord, so it
/// matches "Dash" beside it. Only with "Match HD Texture Pack" on; otherwise, and for other textures, `gameWord`.
const void* PauseTitles_RedrawnActionWord(const void* gameWord);

#ifdef __cplusplus
}

#include <string>
#include <vector>

/// For other pictures on the pause screen: how many times bigger an HD texture pack's pictures are (1 unless
/// "Match HD Texture Pack" is on with such a pack).
int PauseTitles_HdScale();
/// Hands `rgba` (`width` x `height` pixels, PauseTitles_HdScale times a game picture) to the renderer as an HD
/// picture; nullptr without an HD pack. `name` must be unique.
const void* PauseTitles_PublishHd(const std::string& name, std::vector<uint8_t> rgba, int width, int height);
#endif

#endif
