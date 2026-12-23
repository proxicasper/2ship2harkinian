#ifndef ARTIST_HUB_TATL_SIGN_H
#define ARTIST_HUB_TATL_SIGN_H

// "Use LT to lock on first" at the top of the game, when Tatl is asked (z_player.c) and there's nothing for her to talk
// about. It shows the button that locks on, on the controller or keyboard being used.

#ifdef __cplusplus
#include "GameSign.h"

namespace TatlSign {

class Window : public GameSign::Window {
  public:
    using GameSign::Window::Window;
    void Draw() override;
};

} // namespace TatlSign

extern "C" {
#endif

/// Shows the sign from now on, for a few seconds.
void TatlSign_Show(void);

#ifdef __cplusplus
}
#endif

#endif
