#ifndef ARTIST_HUB_AUTOSAVE_SIGN_H
#define ARTIST_HUB_AUTOSAVE_SIGN_H

#include "GameSign.h"

// The saving spinner and "Autosave" in the bottom left corner of the game, for a few seconds when it autosaves
// (AutoSave.cpp).

namespace AutosaveSign {

/// Shows the sign from now on, for a few seconds.
void Show();

class Window : public GameSign::Window {
  public:
    using GameSign::Window::Window;
    void Draw() override;
};

} // namespace AutosaveSign

#endif
