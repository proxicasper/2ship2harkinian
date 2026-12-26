#pragma once

#include <functional>
#include <string>
#include <vector>
#include <ship/window/gui/GuiWindow.h>

struct PopupButton {
    std::string label;
    std::function<void()> callback = nullptr; // every button closes the popup, with or without one
};

class BenModalWindow final : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;
    void Draw() override;

    void InitElement() override{};
    void DrawElement() override;
    void UpdateElement() override{};
    void RegisterPopup(std::string title, std::string message, std::string button1 = "OK", std::string button2 = "",
                       std::function<void()> button1callback = nullptr,
                       std::function<void()> button2callback = nullptr, bool destructive = false);
    // With any number of buttons, the main one first.
    void RegisterPopup(std::string title, std::string message, std::vector<PopupButton> buttons,
                       bool destructive = false);
    bool IsPopupOpen(std::string title);
    size_t PopupsQueued();
    void DismissPopup();
};