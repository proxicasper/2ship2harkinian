#include "BenModals.h"
#include <imgui.h>
#include <vector>
#include <string>
#include "UIWidgets.hpp"
#include "BenGui.hpp"
#include "BenPort.h"
#include "MenuTypes.h"
#include <algorithm>

// Same font and size as the menu's pages (Settings > Accessibility > Menu Text Size), so a popup
// is never smaller than the text around it. Returns whether a font was pushed.
static bool PushModalFont() {
    ImFont* normal = OTRGlobals::Instance->fontMenuText;
    ImFont* big = OTRGlobals::Instance->fontMenuTextBig;
    if (normal == nullptr) {
        return false;
    }
    const float textScale = std::clamp(CVarGetInteger(CVAR_MENU_TEXT_SCALE, MENU_TEXT_SCALE_DEFAULT), MENU_TEXT_SCALE_MIN,
                                         MENU_TEXT_SCALE_MAX) / 100.0f;
    ImFont* font = normal;
    if (big != nullptr && textScale > 1.25f) {
        big->Scale = textScale * 0.5f;
        font = big;
    } else {
        normal->Scale = textScale;
    }
    ImGui::PushFont(font);
    return true;
}

struct BenModal {
    std::string title_;
    std::string message_;
    std::vector<PopupButton> buttons_;
    bool destructive_ = false; // first button deletes or overwrites something: shown in red
};
std::vector<BenModal> modals;

bool closePopup = false;

// The main button is filled in, the others are plain. Returns whether it was pressed.
static bool DrawPopupButton(const PopupButton& button, bool main, bool destructive) {
    if (main) {
        UIWidgets::PushStyleSolidButton(destructive ? UIWidgets::Colors::Red : THEME_COLOR);
    } else {
        UIWidgets::PushStyleButton(THEME_COLOR);
    }
    const bool pressed = ImGui::Button(button.label.c_str());
    if (main) {
        UIWidgets::PopStyleSolidButton();
    } else {
        UIWidgets::PopStyleButton();
    }
    return pressed;
}

void BenModalWindow::Draw() {
    if (!IsVisible()) {
        return;
    }
    DrawElement();
    // Sync up the IsVisible flag if it was changed by ImGui
    SyncVisibilityConsoleVariable();
}

void BenModalWindow::DrawElement() {
    if (modals.size() > 0) {
        BenModal curModal = modals.at(0);
        if (!ImGui::IsPopupOpen(curModal.title_.c_str())) {
            ImGui::OpenPopup(curModal.title_.c_str());
        }
        if (closePopup) {
            ImGui::CloseCurrentPopup();
            modals.erase(modals.begin());
            closePopup = false;
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        // Pushed before the window opens so its title bar uses the same size as its message.
        const bool pushedFont = PushModalFont();
        // Room around the text, sized from the font so it grows with Menu Text Size.
        const float em = ImGui::GetFontSize();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.0f, em * 0.85f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(em * 0.7f, em * 0.4f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(em * 0.6f, em * 0.6f));
        if (ImGui::BeginPopupModal(curModal.title_.c_str(), NULL,
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                       ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::Text("%s", curModal.message_.c_str());
            ImGui::Dummy(ImVec2(0.0f, em * 0.25f));
            const PopupButton* chosen = nullptr;
            for (const PopupButton& button : curModal.buttons_) {
                const bool main = &button == &curModal.buttons_.front();
                if (!main) {
                    ImGui::SameLine();
                }
                if (DrawPopupButton(button, main, curModal.destructive_)) {
                    chosen = &button;
                }
            }
            if (chosen != nullptr) {
                if (chosen->callback != nullptr) {
                    chosen->callback();
                }
                ImGui::CloseCurrentPopup();
                modals.erase(modals.begin());
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(3);
        if (pushedFont) {
            ImGui::PopFont();
        }
    }
}

void BenModalWindow::RegisterPopup(std::string title, std::string message, std::string button1, std::string button2,
                                   std::function<void()> button1callback, std::function<void()> button2callback,
                                   bool destructive) {
    std::vector<PopupButton> buttons = { { button1, button1callback } };
    if (button2 != "") {
        buttons.push_back({ button2, button2callback });
    }
    RegisterPopup(title, message, std::move(buttons), destructive);
}

void BenModalWindow::RegisterPopup(std::string title, std::string message, std::vector<PopupButton> buttons,
                                   bool destructive) {
    modals.push_back({ title, message, std::move(buttons), destructive });
}

size_t BenModalWindow::PopupsQueued() {
    return modals.size();
}

bool BenModalWindow::IsPopupOpen(std::string title) {
    return !modals.empty() && modals.at(0).title_ == title;
}

void BenModalWindow::DismissPopup() {
    closePopup = true;
}
