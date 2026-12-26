#pragma once

#include <ship/window/gui/GuiWindow.h>

// Asks GitHub whether there's a newer Artist Hub, and offers its download page. Nothing is downloaded or changed here.
namespace UpdateCheck {

inline constexpr const char* kCheckAtStart = "gArtistHub.Updates.CheckAtStart";
inline constexpr bool kCheckAtStartDefault = true;

/// Once, when the game opens: looks in the background, if the setting is on. A newer version brings up a popup.
void AtStart();
/// Before the game closes: ends a check that's still going.
void Stop();

/// Settings > General: the version, Check Now, and what the last check found.
void DrawSettings();

/// Draws nothing itself: takes a finished check's answer and asks for the popup.
class Window : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;
    void InitElement() override {
    }
    void DrawElement() override {
    }
    void UpdateElement() override {
    }
    void Draw() override;
};

} // namespace UpdateCheck
