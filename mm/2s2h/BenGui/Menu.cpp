#include <algorithm>
#include <unordered_set>
#include "Menu.h"
#include "UIWidgets.hpp"
#include "BenPort.h"
#include "BenInputEditorWindow.h"
#include <ship/window/gui/GuiElement.h>
#include "BenModals.h"
#include "Notification.h"
#include <variant>
#include <fast/PostFx.h>
#include <spdlog/fmt/fmt.h>
#include "variables.h"
#include <tuple>
#include <ship/config/Config.h>

#include <fast/Fast3dWindow.h>

extern "C" {
#include "z64.h"
#include "functions.h"
extern PlayState* gPlayState;
}
std::vector<ImVec2> windowTypeSizes = { {} };

extern std::unordered_map<s16, const char*> warpPointSceneList;
extern void Warp();

namespace BenGui {
extern std::shared_ptr<BenModalWindow> mModalWindow;
}
std::vector<SearchWidget> extraSearchWidgets = {};

namespace Ship {
std::string disabledTempTooltip;
const char* disabledTooltip;
bool disabledValue = false;

bool operator==(Color_RGB8 const& l, Color_RGB8 const& r) noexcept {
    return l.r == r.r && l.g == r.g && l.b == r.b;
}

bool operator==(Color_RGBA8 const& l, Color_RGBA8 const& r) noexcept {
    return l.r == r.r && l.g == r.g && l.b == r.b && l.a == r.a;
}

bool operator<(Color_RGB8 const& l, Color_RGB8 const& r) noexcept {
    return (l.r < r.r && l.g <= r.g && l.b <= r.b) || (l.r <= r.r && l.g < r.g && l.b <= r.b) ||
           (l.r <= r.r && l.g <= r.g && l.b < r.b);
}

bool operator<(Color_RGBA8 const& l, Color_RGBA8 const& r) noexcept {
    return (l.r < r.r && l.g <= r.g && l.b <= r.b && l.a <= r.a) ||
           (l.r <= r.r && l.g < r.g && l.b <= r.b && l.a <= r.a) ||
           (l.r <= r.r && l.g <= r.g && l.b < r.b && l.a <= r.a) ||
           (l.r <= r.r && l.g <= r.g && l.b <= r.b && l.a < r.a);
}

bool operator>(Color_RGB8 const& l, Color_RGB8 const& r) noexcept {
    return (l.r > r.r && l.g >= r.g && l.b >= r.b) || (l.r >= r.r && l.g > r.g && l.b >= r.b) ||
           (l.r >= r.r && l.g >= r.g && l.b > r.b);
}

bool operator>(Color_RGBA8 const& l, Color_RGBA8 const& r) noexcept {
    return (l.r > r.r && l.g >= r.g && l.b >= r.b && l.a >= r.a) ||
           (l.r >= r.r && l.g > r.g && l.b >= r.b && l.a >= r.a) ||
           (l.r >= r.r && l.g >= r.g && l.b > r.b && l.a >= r.a) ||
           (l.r >= r.r && l.g >= r.g && l.b >= r.b && l.a > r.a);
}

uint32_t GetVectorIndexOf(std::vector<std::string>& vector, std::string value) {
    return std::distance(vector.begin(), std::find(vector.begin(), vector.end(), value));
}

void Menu::InsertSidebarSearch() {
    menuEntries["Settings"].sidebars.emplace("Search", searchSidebarEntry);
    uint32_t curIndex = 0;
    if (!Ship_IsCStringEmpty(CVarGetString(menuEntries["Settings"].sidebarCvar, ""))) {
        curIndex = GetVectorIndexOf(menuEntries["Settings"].sidebarOrder,
                                    CVarGetString(menuEntries["Settings"].sidebarCvar, ""));
    }
    menuEntries["Settings"].sidebarOrder.insert(menuEntries["Settings"].sidebarOrder.begin() + searchSidebarIndex,
                                                "Search");
    if (curIndex > searchSidebarIndex) {
        CVarSetString(menuEntries["Settings"].sidebarCvar, menuEntries["Settings"].sidebarOrder.at(curIndex).c_str());
    }
}

void Menu::RemoveSidebarSearch() {
    uint32_t curIndex =
        GetVectorIndexOf(menuEntries["Settings"].sidebarOrder, CVarGetString(menuEntries["Settings"].sidebarCvar, ""));
    menuEntries["Settings"].sidebars.erase("Search");
    std::erase_if(menuEntries["Settings"].sidebarOrder, [](std::string& name) { return name == "Search"; });
    if (curIndex > searchSidebarIndex) {
        curIndex--;
    } else if (curIndex >= menuEntries["Settings"].sidebarOrder.size()) {
        curIndex = menuEntries["Settings"].sidebarOrder.size() - 1;
    }
    CVarSetString(menuEntries["Settings"].sidebarCvar, menuEntries["Settings"].sidebarOrder.at(curIndex).c_str());
}

void Menu::UpdateWindowBackendObjects() {
    int32_t runningWindowBackend = Ship::Context::GetRawInstance()->GetWindow()->GetWindowBackend();
    int32_t configWindowBackendId = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.Backend.Id", -1);
    if (Ship::Context::GetRawInstance()->GetWindow()->IsAvailableWindowBackend(configWindowBackendId)) {
        configWindowBackend = static_cast<Fast::WindowBackend>(configWindowBackendId);
    } else {
        configWindowBackend = static_cast<Fast::WindowBackend>(runningWindowBackend);
    }

    availableWindowBackends = Ship::Context::GetRawInstance()->GetWindow()->GetAvailableWindowBackends();
    for (auto& backend : *availableWindowBackends) {
        availableWindowBackendsMap[backend] = windowBackendsMap.at(backend);
    }
}

bool Menu::IsMenuPopped() {
    return popped;
}

UIWidgets::Colors Menu::GetMenuThemeColor() {
    return menuThemeIndex;
}

Menu::Menu(const std::string& cVar, const std::string& name, uint8_t searchSidebarIndex_,
           UIWidgets::Colors defaultThemeIndex_)
    : GuiWindow(cVar, name), searchSidebarIndex(searchSidebarIndex_), defaultThemeIndex(defaultThemeIndex_) {
}

void Menu::InitElement() {
    popped = CVarGetInteger("gSettings.Menu.Popout", 0);
    poppedSize.x = CVarGetInteger("gSettings.Menu.PoppedWidth", 1280);
    poppedSize.y = CVarGetInteger("gSettings.Menu.PoppedHeight", 800);
    poppedPos.x = CVarGetInteger("gSettings.Menu.PoppedPos.x", 0);
    poppedPos.y = CVarGetInteger("gSettings.Menu.PoppedPos.y", 0);

    UpdateWindowBackendObjects();
}

void Menu::UpdateElement() {
    menuThemeIndex = static_cast<UIWidgets::Colors>(CVarGetInteger("gSettings.Menu.Theme", defaultThemeIndex));
}

// indent: pages inside a sidebar group are centred in the space right of this many pixels.
// arrow: a group entry's arrow after the label (-1 none, 0 closed, 1 open).
bool ModernMenuSidebarEntry(std::string label, float indent = 0.0f, int arrow = -1) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 pos = window->DC.CursorPos;
    const ImGuiID sidebarId = window->GetID(std::string(label + "##Sidebar").c_str());
    ImVec2 labelSize = ImGui::CalcTextSize(label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    const float textWidth = labelSize.x;
    const float arrowSize = ImGui::GetFontSize();
    if (arrow >= 0) {
        labelSize.x += style.ItemInnerSpacing.x + arrowSize;
    }
    pos.y += style.FramePadding.y;
    pos.x = window->WorkRect.GetCenter().x + indent * 0.5f - labelSize.x / 2;
    if (indent > 0.0f) {
        // A guide line down the left of the group's pages.
        const float lineX = window->WorkRect.Min.x + indent * 0.45f;
        window->DrawList->AddRectFilled(ImVec2(lineX, pos.y - style.FramePadding.y - style.ItemSpacing.y * 0.5f),
                                        ImVec2(lineX + 2.0f, pos.y + labelSize.y + style.FramePadding.y +
                                                                 style.ItemSpacing.y * 0.5f),
                                        ImGui::GetColorU32(ImVec4(0.45f, 0.46f, 0.60f, 1.0f)));
    }
    ImRect bb = { pos - style.FramePadding, pos + labelSize + style.FramePadding };
    ImGui::ItemSize(bb, style.FramePadding.y);
    ImGui::ItemAdd(bb, sidebarId);
    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(bb, sidebarId, &hovered, &held);
    if (pressed) {
        ImGui::MarkItemEdited(sidebarId);
    }
    window->DrawList->AddRectFilled(pos - style.FramePadding, pos + labelSize + style.FramePadding,
                                    ImGui::GetColorU32((held && hovered) ? ImGuiCol_ButtonActive
                                                       : hovered         ? ImGuiCol_ButtonHovered
                                                                         : ImGuiCol_Button),
                                    3.0f);
    UIWidgets::RenderText(pos, label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    if (arrow >= 0) {
        ImGui::RenderArrow(window->DrawList, ImVec2(pos.x + textWidth + style.ItemInnerSpacing.x, pos.y),
                           ImGui::GetColorU32(ImGuiCol_Text), arrow == 1 ? ImGuiDir_Down : ImGuiDir_Right, 1.0f);
    }
    return pressed;
}

bool ModernMenuHeaderEntry(std::string label) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 pos = window->DC.CursorPos;
    const ImGuiID headerId = window->GetID(std::string(label + "##Header").c_str());
    ImVec2 labelSize = ImGui::CalcTextSize(label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    ImRect bb = { pos, pos + labelSize + style.FramePadding * 2 };
    ImGui::ItemSize(bb, style.FramePadding.y);
    ImGui::ItemAdd(bb, headerId);
    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(bb, headerId, &hovered, &held);
    window->DrawList->AddRectFilled(bb.Min, bb.Max,
                                    ImGui::GetColorU32((held && hovered) ? ImGuiCol_ButtonActive
                                                       : hovered         ? ImGuiCol_ButtonHovered
                                                                         : ImGuiCol_Button),
                                    3.0f);
    pos += style.FramePadding;
    UIWidgets::RenderText(pos, label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    return pressed;
}

uint32_t Menu::DrawSearchResults(std::string& menuSearchText) {
    auto menuThemeIndex = static_cast<UIWidgets::Colors>(CVarGetInteger("gSettings.Menu.Theme", defaultThemeIndex));
    ImGui::BeginChild("Search Results");
    int searchCount = 0;
    for (auto& menuLabel : menuOrder) {
        auto& menuEntry = menuEntries.at(menuLabel);
        for (auto& sidebarLabel : menuEntry.sidebarOrder) {
            auto& sidebar = menuEntry.sidebars[sidebarLabel];
            for (size_t i = 0; i < sidebar.columnWidgets.size(); i++) {
                auto& column = sidebar.columnWidgets.at(i);
                for (auto& info : column) {
                    if (info.type == WIDGET_SEARCH || info.type == WIDGET_SEPARATOR ||
                        info.type == WIDGET_SEPARATOR_TEXT || info.isHidden || info.hideInSearch) {
                        continue;
                    }
                    const char* tooltip = info.options->tooltip;
                    std::string widgetStr = std::string(info.name) + std::string(tooltip != nullptr ? tooltip : "");
                    std::transform(menuSearchText.begin(), menuSearchText.end(), menuSearchText.begin(), ::tolower);
                    menuSearchText.erase(std::remove(menuSearchText.begin(), menuSearchText.end(), ' '),
                                         menuSearchText.end());
                    std::transform(widgetStr.begin(), widgetStr.end(), widgetStr.begin(), ::tolower);
                    widgetStr.erase(std::remove(widgetStr.begin(), widgetStr.end(), ' '), widgetStr.end());
                    if (widgetStr.find(menuSearchText) != std::string::npos) {
                        MenuDrawItem(info, 90 / sidebar.columnCount, menuThemeIndex);
                        ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(UIWidgets::Colors::Gray));
                        std::string origin = fmt::format("  ({} -> {}, Col {})", menuEntry.label, sidebarLabel, i + 1);
                        ImGui::Text("%s", origin.c_str());
                        ImGui::PopStyleColor();
                        searchCount++;
                    }
                }
            }
        }
    }
    for (auto& entry : extraSearchWidgets) {
        if (entry.info.type == WIDGET_SEARCH || entry.info.type == WIDGET_SEPARATOR ||
            entry.info.type == WIDGET_SEPARATOR_TEXT || entry.info.isHidden || entry.info.hideInSearch) {
            continue;
        }
        std::string widgetStr = entry.info.name + entry.info.options->tooltip + entry.extraTerms + entry.sidebarName;
        std::transform(widgetStr.begin(), widgetStr.end(), widgetStr.begin(), ::tolower);
        widgetStr.erase(std::remove(widgetStr.begin(), widgetStr.end(), ' '), widgetStr.end());
        if (widgetStr.find(menuSearchText) != std::string::npos) {
            MenuDrawItem(entry.info, 400, menuThemeIndex);
            ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(UIWidgets::Colors::Gray));
            std::string origin = fmt::format("  ({} -> {}, {})", entry.menuName, entry.sidebarName, entry.location);
            ImGui::Text("%s", origin.c_str());
            ImGui::PopStyleColor();
            searchCount++;
        }
    }
    return searchCount;
}

void Menu::AddMenuEntry(std::string entryName, const char* entryCvar) {
    menuEntries.emplace(entryName, MainMenuEntry{ entryName, entryCvar });
    menuOrder.push_back(entryName);
}

void Menu::AddSearchWidget(SearchWidget widget) {
    extraSearchWidgets.push_back(widget);
}

std::unordered_map<uint32_t, disabledInfo>& Menu::GetDisabledMap() {
    return disabledMap;
}

void Menu::MenuDrawItem(WidgetInfo& widget, uint32_t width, UIWidgets::Colors menuThemeIndex) {
    disabledTempTooltip = "This setting is disabled because: \n\n";
    disabledValue = false;
    disabledTooltip = " ";

    if (widget.preFunc != nullptr) {
        widget.ResetDisables();
        widget.preFunc(widget);
        if (widget.isHidden) {
            return;
        }
        if (!widget.activeDisables.empty()) {
            widget.options->disabled = true;
            for (auto option : widget.activeDisables) {
                disabledTempTooltip += std::string("- ") + disabledMap.at(option).reason + std::string("\n");
            }
            widget.options->disabledTooltip = disabledTempTooltip.c_str();
        }
    }

    if (widget.sameLine) {
        ImGui::SameLine();
    }

    try {
        switch (widget.type) {
            case WIDGET_CHECKBOX: {
                bool* pointer = std::get<bool*>(widget.valuePointer);
                if (pointer == nullptr) {
                    SPDLOG_ERROR("Checkbox Widget requires a value pointer, currently nullptr");
                    assert(false);
                    return;
                }
                auto options = std::static_pointer_cast<UIWidgets::CheckboxOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::Checkbox(UIWidgets::WrappedText(widget.name.c_str(), width).c_str(), pointer,
                                        *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_CVAR_CHECKBOX: {
                auto options = std::static_pointer_cast<UIWidgets::CheckboxOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::CVarCheckbox(UIWidgets::WrappedText(widget.name.c_str(), width).c_str(), widget.cVar,
                                            *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                };
            } break;
            case WIDGET_AUDIO_BACKEND: {
                auto currentAudioBackend = Ship::Context::GetRawInstance()->GetAudio()->GetCurrentAudioBackend();
                UIWidgets::ComboboxOptions options = {};
                options.color = menuThemeIndex;
                options.tooltip = "Sets the audio API used by the game. Requires a relaunch to take effect.";
                options.disabled =
                    Ship::Context::GetRawInstance()->GetAudio()->GetAvailableAudioBackends()->size() <= 1;
                options.disabledTooltip = "Only one audio API is available on this platform.";
                if (UIWidgets::Combobox("Audio API", &currentAudioBackend, &audioBackendsMap, options)) {
                    Ship::Context::GetRawInstance()->GetAudio()->SetCurrentAudioBackend(currentAudioBackend);
                }
            } break;
            case WIDGET_VIDEO_BACKEND: {
                UIWidgets::ComboboxOptions options = {};
                options.color = menuThemeIndex;
                options.tooltip = "Sets the renderer API used by the game.";
                options.disabled = availableWindowBackends->size() <= 1;
                options.disabledTooltip = "Only one renderer API is available on this platform.";
                if (UIWidgets::Combobox("Renderer API (Needs reload)", &configWindowBackend,
                                        &availableWindowBackendsMap, options)) {
                    Ship::Context::GetRawInstance()->GetConfig()->SetInt("Window.Backend.Id", configWindowBackend);
                    Ship::Context::GetRawInstance()->GetConfig()->SetString("Window.Backend.Name",
                                                                            windowBackendsMap.at(configWindowBackend));
                    Ship::Context::GetRawInstance()->GetConfig()->Save();
                    UpdateWindowBackendObjects();
                }
            } break;
            case WIDGET_SEPARATOR: {
                ImGui::Separator();
            } break;
            case WIDGET_SEPARATOR_TEXT: {
                if (widget.options->color != UIWidgets::Colors::NoColor) {
                    ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(widget.options->color));
                }
                UIWidgets::SeparatorText(widget.name.c_str());
                if (widget.options->color != UIWidgets::Colors::NoColor) {
                    ImGui::PopStyleColor();
                }
            } break;
            case WIDGET_TEXT: {
                if (widget.options->color != UIWidgets::Colors::NoColor) {
                    ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(widget.options->color));
                }
                ImGui::AlignTextToFramePadding();
                ImGui::TextWrapped("%s", widget.name.c_str());
                if (widget.options->color != UIWidgets::Colors::NoColor) {
                    ImGui::PopStyleColor();
                }
            } break;
            case WIDGET_COMBOBOX: {
                int32_t* pointer = std::get<int32_t*>(widget.valuePointer);
                if (pointer == nullptr) {
                    SPDLOG_ERROR("Combobox Widget requires a value pointer, currently nullptr");
                    assert(false);
                    return;
                }
                auto options = std::static_pointer_cast<UIWidgets::ComboboxOptions>(widget.options);
                options->color = menuThemeIndex;
                bool result = false;
                if (std::holds_alternative<UIWidgets::ComboVec_t>(options->comboVariant)) {
                    result = UIWidgets::Combobox(widget.name.c_str(), pointer,
                                                 *std::get<UIWidgets::ComboVec_t>(options->comboVariant), *options);
                } else if (std::holds_alternative<UIWidgets::ComboMap_t>(options->comboVariant)) {
                    result = UIWidgets::Combobox(widget.name.c_str(), pointer,
                                                 std::get<UIWidgets::ComboMap_t>(options->comboVariant), *options);
                }
                if (result) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                };
            } break;
            case WIDGET_CVAR_COMBOBOX: {
                auto options = std::static_pointer_cast<UIWidgets::ComboboxOptions>(widget.options);
                options->color = menuThemeIndex;
                bool result = false;
                if (std::holds_alternative<UIWidgets::ComboVec_t>(options->comboVariant)) {
                    result = UIWidgets::CVarCombobox(widget.name.c_str(), widget.cVar,
                                                     *std::get<UIWidgets::ComboVec_t>(options->comboVariant), *options);
                } else if (std::holds_alternative<UIWidgets::ComboMap_t>(options->comboVariant)) {
                    result = UIWidgets::CVarCombobox(widget.name.c_str(), widget.cVar,
                                                     std::get<UIWidgets::ComboMap_t>(options->comboVariant), *options);
                }
                if (result) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_SLIDER_INT: {
                int32_t* pointer = std::get<int32_t*>(widget.valuePointer);
                if (pointer == nullptr) {
                    SPDLOG_ERROR("int32 Slider Widget requires a value pointer, currently nullptr");
                    assert(false);
                    return;
                }
                auto options = std::static_pointer_cast<UIWidgets::IntSliderOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::SliderInt(widget.name.c_str(), pointer, *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                };
            } break;
            case WIDGET_CVAR_SLIDER_INT: {
                auto options = std::static_pointer_cast<UIWidgets::IntSliderOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::CVarSliderInt(widget.name.c_str(), widget.cVar, *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                };
            } break;
            case WIDGET_SLIDER_FLOAT: {
                float* pointer = std::get<float*>(widget.valuePointer);

                if (pointer == nullptr) {
                    SPDLOG_ERROR("float Slider Widget requires a value pointer, currently nullptr");
                    assert(false);
                    return;
                }
                auto options = std::static_pointer_cast<UIWidgets::FloatSliderOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::SliderFloat(widget.name.c_str(), pointer, *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_CVAR_SLIDER_FLOAT: {
                auto options = std::static_pointer_cast<UIWidgets::FloatSliderOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::CVarSliderFloat(widget.name.c_str(), widget.cVar, *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_CVAR_BTN_SELECTOR: {
                auto options = std::static_pointer_cast<UIWidgets::BtnSelectorOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::CVarBtnSelector(widget.name.c_str(), widget.cVar, *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_BUTTON: {
                auto options = std::static_pointer_cast<UIWidgets::ButtonOptions>(widget.options);
                options->color = menuThemeIndex;
                if (UIWidgets::Button(widget.name.c_str(), *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_CUSTOM: {
                if (widget.customFunction != nullptr) {
                    widget.customFunction(widget);
                }
            } break;
            case WIDGET_WINDOW_BUTTON: {
                if (widget.windowName == nullptr || widget.windowName[0] == '\0') {
                    std::string msg =
                        fmt::format("Error drawing window contents for {}: windowName not defined", widget.name);
                    SPDLOG_ERROR(msg.c_str());
                    break;
                }
                auto window = Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetGuiWindow(widget.windowName);
                if (!window) {
                    std::string msg =
                        fmt::format("Error drawing window contents: windowName {} does not exist", widget.windowName);
                    SPDLOG_ERROR(msg.c_str());
                    break;
                }
                auto options = std::static_pointer_cast<UIWidgets::WindowButtonOptions>(widget.options);
                options->color = menuThemeIndex;
                UIWidgets::WindowButton(widget.name.c_str(), widget.cVar, window, *options);
                if (!window->IsVisible()) {
                    window->DrawElement();
                }
            } break;
            case WIDGET_SEARCH: {
                UIWidgets::PushStyleButton(menuThemeIndex);
                if (ImGui::Button("Clear")) {
                    menuSearch.Clear();
                }
                ImGui::SameLine();
                if (CVarGetInteger("gSettings.Menu.SearchAutofocus", 0) &&
                    ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() &&
                    !ImGui::IsMouseClicked(0)) {
                    ImGui::SetKeyboardFocusHere(0);
                }
                UIWidgets::PushStyleCombobox(menuThemeIndex);
                ImGui::PushStyleColor(ImGuiCol_Border, UIWidgets::ColorValues.at(menuThemeIndex));
                menuSearch.Draw();
                ImGui::PopStyleColor();
                UIWidgets::PopStyleCombobox();
                UIWidgets::PopStyleButton();
                std::string menuSearchText(menuSearch.InputBuf);

                if (menuSearchText == "") {
                    ImGui::Text("Start typing to see results.");
                    return;
                }
                DrawSearchResults(menuSearchText);
                ImGui::EndChild();
            } break;
            default:
                break;
        }
        if (widget.postFunc != nullptr) {
            widget.postFunc(widget);
        }
    } catch (const std::bad_variant_access& e) {
        SPDLOG_ERROR("Failed to draw menu item \"{}\" due to: {}", widget.name, e.what());
        assert(false);
    }
}

void Menu::Draw() {
    if (!IsVisible()) {
        return;
    }
    DrawElement();
    // Sync up the IsVisible flag if it was changed by ImGui
    SyncVisibilityConsoleVariable();
}

static bool freshOpen = true;
// Settings > Accessibility > Menu Text Size: picks the baked font closest to the wanted size
// (the double-size copy above 125%, so big text stays sharp) and scales it the rest of the way.
static ImFont* MenuFont(ImFont* normal, ImFont* big, float textScale) {
    if (big != nullptr && textScale > 1.25f) {
        big->Scale = textScale * 0.5f;
        return big;
    }
    normal->Scale = textScale;
    return normal;
}

void Menu::DrawElement() {
    if (OTRGlobals::Instance->fontStandardLargest == nullptr) {
        return;
    }
    if (gGameState == nullptr) {
        return;
    }
    for (auto& [reason, info] : disabledMap) {
        info.active = info.evaluation(info);
    }
    UIWidgets::UsePalette(CVarGetInteger("gSettings.Menu.ColourBlind", 0) != 0);
    const bool reduceMotion = CVarGetInteger("gSettings.Menu.ReduceMotion", 0) != 0;
    const float textScale = std::clamp(CVarGetInteger("gSettings.Menu.TextScale", 100), 80, 200) / 100.0f;
    auto menuThemeIndex = static_cast<UIWidgets::Colors>(CVarGetInteger("gSettings.Menu.Theme", defaultThemeIndex));

    windowHeight = ImGui::GetMainViewport()->WorkSize.y;
    windowWidth = ImGui::GetMainViewport()->WorkSize.x;
    // The menu frame itself never scrolls (the header must stay put); its pages scroll inside.
    auto windowFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoScrollWithMouse;
    bool popout = CVarGetInteger("gSettings.Menu.Popout", 0) && allowPopout;
    if (popout) {
        windowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollWithMouse;
    }
    if (popout != popped) {
        if (popout) {
            windowHeight = poppedSize.y;
            windowWidth = poppedSize.x;
            ImGui::SetNextWindowSize({ static_cast<float>(windowWidth), static_cast<float>(windowHeight) },
                                     ImGuiCond_Always);
            ImGui::SetNextWindowPos(poppedPos, ImGuiCond_Always);
        } else if (popped) {
            CVarSetFloat("gSettings.Menu.PoppedWidth", poppedSize.x);
            CVarSetFloat("gSettings.Menu.PoppedHeight", poppedSize.y);
            CVarSave();
        }
    }
    popped = popout;
    auto windowCond = ImGuiCond_Always;
    if (!popout) {
        ImGui::SetNextWindowSize({ static_cast<float>(windowWidth), static_cast<float>(windowHeight) }, windowCond);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), windowCond, { 0.5f, 0.5f });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    }
    // Softer, rounder shapes throughout the menu.
    ImGuiStyle& roundStyle = ImGui::GetStyle();
    roundStyle.WindowRounding = 12.0f;
    roundStyle.ChildRounding = 12.0f;
    roundStyle.FrameRounding = 8.0f;
    roundStyle.PopupRounding = 10.0f;
    roundStyle.GrabRounding = 8.0f;
    roundStyle.ScrollbarRounding = 8.0f;
    roundStyle.TabRounding = 8.0f;

    roundStyle.Colors[ImGuiCol_Text] = ImVec4(0.92f, 0.92f, 0.96f, 1.0f);
    roundStyle.Colors[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.56f, 0.66f, 1.0f);
    roundStyle.Colors[ImGuiCol_Border] = ImVec4(0.30f, 0.31f, 0.41f, 0.6f);
    // Scroll bars in the menu's navy greys, a little thicker so they are easy to grab.
    roundStyle.ScrollbarSize = 16.0f;
    roundStyle.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.07f, 0.07f, 0.11f, 0.35f);
    roundStyle.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.30f, 0.31f, 0.41f, 1.0f);
    roundStyle.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.40f, 0.41f, 0.53f, 1.0f);
    roundStyle.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.50f, 0.51f, 0.64f, 1.0f);

    // While a slider on the Artist Hub page is dragged, the menu fades almost away so the
    // change can be seen on the game; it comes back when the slider is let go.
    static float sMenuFade = 1.0f;
    // Only while a value is really changing: pressing a greyed-out slider makes ImGui treat the
    // press as a drag on the window background, which edits nothing.
    // Only on the pages that change the picture (Screen Effects, Colour): the font pages have
    // their own previews, so fading there just hides the slider.
    bool picturePage = false;
    if (std::string(CVarGetString("gSettings.Menu.ActiveHeader", "")) == "Artist Hub" &&
        menuEntries.contains("Artist Hub")) {
        const std::string page = CVarGetString(menuEntries.at("Artist Hub").sidebarCvar, "");
        picturePage = page == "Screen Effects" || page == "Colour";
    }
    const bool draggingLook = ImGui::IsAnyItemActive() && GImGui->ActiveIdHasBeenEditedBefore &&
                              ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && picturePage;
    const float fadeTarget = draggingLook ? 0.08f : 1.0f;
    static double sLastMenuDraw = -1.0;
    if (ImGui::GetTime() - sLastMenuDraw > 0.2 && !reduceMotion) {
        sMenuFade = 0.0f; // fade in when the menu opens
    }
    sLastMenuDraw = ImGui::GetTime();
    if (reduceMotion) {
        sMenuFade = fadeTarget; // Reduce Motion: change at once, no fading
    } else {
        sMenuFade += (fadeTarget - sMenuFade) * std::fminf(1.0f, ImGui::GetIO().DeltaTime * 12.0f);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, sMenuFade);

    // Frosted background: the renderer keeps a blurred copy of the game while the menu asks
    // for it, drawn behind the menu's tint (plain tint when the renderer can't blur).
    Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    fx.menuBlurRequest++;
    const float menuOpacity = CVarGetFloat("gSettings.Menu.BackgroundOpacity", 0.85f);
    const bool frosted = fx.menuBackdrop != 0 && fx.gameImageMax[0] > fx.gameImageMin[0] &&
                         fx.gameImageMax[1] > fx.gameImageMin[1];
    const ImVec4 menuTint(0.07f, 0.07f, 0.12f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(menuTint.x, menuTint.y, menuTint.z, frosted ? 0.0f : menuOpacity));
    if (!ImGui::Begin("Main Menu", NULL, windowFlags)) {
        // The fade alpha, plus the border size when not popped out.
        ImGui::PopStyleVar(popout ? 1 : 2);
        freshOpen = true;
        ImGui::PopStyleColor();
        ImGui::End();
        return;
    }
    ImGui::PopStyleColor();
    if (popped != popout) {
        // The fade alpha, plus the border size when not popped out.
        ImGui::PopStyleVar(popout ? 1 : 2);
        CVarSetInteger("gSettings.Menu.Popout", popped);
        CVarSetFloat("gSettings.Menu.PoppedWidth", poppedSize.x);
        CVarSetFloat("gSettings.Menu.PoppedHeight", poppedSize.y);
        CVarSetFloat("gSettings.Menu.PoppedPos.x", poppedSize.x);
        CVarSetFloat("gSettings.Menu.PoppedPos.y", poppedSize.y);
        CVarSave();
        ImGui::End();
        return;
    }
    // Header and sidebar titles in bold (the search box switches back to regular).
    ImGui::PushFont(OTRGlobals::Instance->fontStandardBold != nullptr
                        ? MenuFont(OTRGlobals::Instance->fontStandardBold, OTRGlobals::Instance->fontStandardBoldBig,
                                   textScale)
                        : MenuFont(OTRGlobals::Instance->fontStandardLargest,
                                   OTRGlobals::Instance->fontStandardLargestBig, textScale));
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiStyle& style = ImGui::GetStyle();
    if (frosted) {
        const ImVec2 gameMin(fx.gameImageMin[0], fx.gameImageMin[1]);
        const ImVec2 gameSize(fx.gameImageMax[0] - fx.gameImageMin[0], fx.gameImageMax[1] - fx.gameImageMin[1]);
        const ImVec2 wMin = window->Pos;
        const ImVec2 wMax = window->Pos + window->Size;
        const ImVec2 uv0((wMin.x - gameMin.x) / gameSize.x, (wMin.y - gameMin.y) / gameSize.y);
        const ImVec2 uv1((wMax.x - gameMin.x) / gameSize.x, (wMax.y - gameMin.y) / gameSize.y);
        const float rounding = popout ? style.WindowRounding : 0.0f;
        window->DrawList->AddImageRounded(reinterpret_cast<ImTextureID>(fx.menuBackdrop), wMin, wMax, uv0, uv1,
                                          ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), rounding);
        window->DrawList->AddRectFilled(
            wMin, wMax, ImGui::GetColorU32(ImVec4(menuTint.x, menuTint.y, menuTint.z, menuOpacity * 0.7f)), rounding);
    }
    windowHeight = window->WorkRect.GetHeight();
    windowWidth = window->WorkRect.GetWidth();

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 8.0f));
    const char* headerCvar = "gSettings.Menu.ActiveHeader";
    std::string headerIndex = CVarGetString(headerCvar, "Settings");
    if (GetVectorIndexOf(menuOrder, headerIndex) == menuOrder.size()) {
        headerIndex = menuOrder.at(0);
    }
    ImVec2 pos = window->DC.CursorPos;
    float centerX = pos.x + windowWidth / 2 - (style.ItemSpacing.x * (menuEntries.size() + 1));
    std::vector<ImVec2> headerSizes;
    // The header row's real width: the child window's padding, each entry, and the gap
    // between entries (it is used as the row's maximum width, so it must not come up short).
    float headerWidth = style.WindowPadding.x * 2;
    float headerTextWidth = 0.0f; // the part of headerWidth that grows with the text size
    bool headerSearch = !CVarGetInteger("gSettings.Menu.SidebarSearch", 0);
    for (auto& label : menuOrder) {
        ImVec2 size = ImGui::CalcTextSize(label.c_str());
        headerSizes.push_back(size);
        headerWidth += size.x + style.FramePadding.x * 2;
        headerTextWidth += size.x;
        if (headerSizes.size() > 1) {
            headerWidth += style.ItemSpacing.x;
        }
    }
    // Full screen menu with widths below 1280, heights below 800.
    // 5% of screen width/height padding on both sides above those resolutions.
    // Menu width will never exceed a 16:9 aspect ratio.
    ImVec2 menuSize = { windowWidth, windowHeight };
    if (windowWidth > 1280) {
        menuSize.x = std::fminf(windowWidth * 0.9f, (windowHeight * 1.77f));
    }
    if (windowHeight > 800) {
        menuSize.y = windowHeight * 0.9f;
    }
    pos += window->WorkRect.GetSize() / 2 - menuSize / 2;
    ImGui::SetNextWindowPos(pos);
    // ImGui rounds a scroll bar's track only on the window's outer corners; inside the menu its
    // track is hidden and a full pill is drawn behind it instead (see the end of DrawElement).
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("Menu Block", menuSize,
                      ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    std::unordered_map<std::string, SidebarEntry>* sidebar;
    float headerHeight = headerSizes.at(0).y + style.FramePadding.y * 2;
    ImVec2 buttonSize = ImGui::CalcTextSize(ICON_FA_TIMES_CIRCLE) + style.FramePadding * 2;
    // The search box takes the room the headers leave (up to 200), so the header row fits
    // without a scroll bar.
    float searchWidth = 0.0f;
    if (headerSearch) {
        float room = menuSize.x - buttonSize.x * 3 - style.ItemSpacing.x * 3 - headerWidth - style.ItemSpacing.x;
        // Never narrower than its "Search..." placeholder.
        const float searchMin = ImGui::CalcTextSize("Search...").x + style.FramePadding.x * 2;
        searchWidth = std::fmaxf(searchMin, std::fminf(std::fmaxf(200.0f, searchMin), room));
        headerWidth += searchWidth + style.ItemSpacing.x;
    }
    // When the headers don't fit (big menu text, narrow window), their text shrinks until they
    // do, instead of the row scrolling sideways.
    const float headerRoom = menuSize.x - buttonSize.x * 3 - style.ItemSpacing.x * 3;
    ImFont* headerFont = ImGui::GetFont();
    const float headerFontScale = headerFont->Scale;
    float headerFit = 1.0f;
    if (headerWidth > headerRoom && headerTextWidth > 0.0f) {
        headerFit = std::clamp((headerRoom - (headerWidth - headerTextWidth)) / headerTextWidth, 0.4f, 1.0f);
        headerWidth -= headerTextWidth * (1.0f - headerFit);
        headerHeight = headerSizes.at(0).y * headerFit + style.FramePadding.y * 2;
        headerFont->Scale = headerFontScale * headerFit;
    }
    ImGui::PushFont(headerFont);
    ImGui::SameLine();
    ImGui::SetNextWindowSizeConstraints({ 0, headerHeight }, { headerWidth, headerHeight });
    ImVec2 headerSelSize = { headerRoom, headerHeight };
    bool autoFocus = CVarGetInteger("gSettings.Menu.SearchAutofocus", 0);
    ImGui::BeginChild("Header Selection", headerSelSize,
                      ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar);
    uint8_t curIndex = 0;
    for (auto& label : menuOrder) {
        if (curIndex != 0) {
            ImGui::SameLine();
        }
        auto& entry = menuEntries.at(label);
        std::string nextIndex = label;
        UIWidgets::PushStyleButton(menuThemeIndex);
        if (headerIndex != label) {
            ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        }
        if (ModernMenuHeaderEntry(entry.label)) {
            if (headerSearch) {
                menuSearch.Clear();
            }
            CVarSetString(headerCvar, label.c_str());
            CVarSave();
            nextIndex = label;
        }
        if (headerIndex != label) {
            ImGui::PopStyleColor();
        }
        UIWidgets::PopStyleButton();
        if (headerIndex == label) {
            sidebar = &entry.sidebars;
        }
        if (nextIndex != label) {
            headerIndex = nextIndex;
        }
        curIndex++;
    }
    std::string menuSearchText = "";
    if (headerSearch) {
        ImGui::SameLine();
        if (autoFocus && freshOpen) {
            ImGui::SetKeyboardFocusHere();
        }
        auto color = UIWidgets::ColorValues.at(menuThemeIndex);
        color.w = 0.6f;
        ImGui::PushStyleColor(ImGuiCol_FrameBg, color);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
        // Typed text in the regular font, at the headers' current size.
        ImFont* searchFont = MenuFont(OTRGlobals::Instance->fontStandardLargest,
                                      OTRGlobals::Instance->fontStandardLargestBig, textScale);
        const float searchFontScale = searchFont->Scale;
        searchFont->Scale = searchFontScale * headerFit;
        ImGui::PushFont(searchFont);
        menuSearch.Draw("##search", searchWidth);
        menuSearchText = menuSearch.InputBuf;
        menuSearchText.erase(std::remove(menuSearchText.begin(), menuSearchText.end(), ' '), menuSearchText.end());
        if (menuSearchText.length() < 1) {
            // Placeholder drawn inside the box itself, clipped to it.
            const ImVec2 boxMin = ImGui::GetItemRectMin();
            const ImVec2 boxMax = ImGui::GetItemRectMax();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.55f));
            ImGui::RenderTextClipped(ImVec2(boxMin.x + style.FramePadding.x, boxMin.y),
                                     ImVec2(boxMax.x - style.FramePadding.x * 0.5f, boxMax.y), "Search...", nullptr,
                                     nullptr, ImVec2(0.0f, 0.5f));
            ImGui::PopStyleColor();
        }
        ImGui::PopFont();
        searchFont->Scale = searchFontScale;
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    headerFont->Scale = headerFontScale; // restored before the pop so the sidebar keeps its size
    ImGui::PopFont();
    ImGui::SameLine(menuSize.x - (buttonSize.x * 3) - style.ItemSpacing.x * 3);
    UIWidgets::ButtonOptions options = {};
    options.color = UIWidgets::Colors::Red;
    options.size = UIWidgets::Sizes::Inline;
    options.tooltip = "Quit 2S2H";
    if (UIWidgets::Button(ICON_FA_POWER_OFF, options)) {
        BenGui::mModalWindow->RegisterPopup(
            "Quit 2S2H", "Are you sure you want to quit 2S2H?", "Quit", "Cancel",
            []() {
                std::shared_ptr<Menu> menu =
                    static_pointer_cast<Menu>(Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetMenu());
                if (!menu->IsMenuPopped()) {
                    menu->ToggleVisibility();
                }
                Ship::Context::GetRawInstance()->GetWindow()->Close();
            },
            nullptr);
    }
    ImGui::PopStyleVar();
    ImGui::SameLine();
    UIWidgets::ButtonOptions options2 = {};
    options2.color = UIWidgets::Colors::Red;
    options2.size = UIWidgets::Sizes::Inline;
    options2.tooltip = "Reset"
#ifdef __APPLE__
                       " (Command-R)"
#elif !defined(__SWITCH__) && !defined(__WIIU__)
                       " (Ctrl+R)"
#else
                       ""
#endif
        ;
    if (UIWidgets::Button(ICON_FA_UNDO, options2)) {
        std::reinterpret_pointer_cast<Ship::ConsoleWindow>(
            Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetGuiWindow("Console"))
            ->Dispatch("reset");
    }
    ImGui::SameLine();
    UIWidgets::ButtonOptions options3 = {};
    options3.size = UIWidgets::Sizes::Inline;
    options3.tooltip = "Close Menu (Esc)";
    if (UIWidgets::Button(ICON_FA_TIMES_CIRCLE, options3)) {
        ToggleVisibility();

        // Update gamepad navigation after close based on if other menus are still visible
        auto mImGuiIo = &ImGui::GetIO();
        if (CVarGetInteger(CVAR_IMGUI_CONTROLLER_NAV, 0) &&
            Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetMenuOrMenubarVisible()) {
            mImGuiIo->ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        } else {
            mImGuiIo->ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        }
    }

    pos.y += headerHeight + style.ItemSpacing.y;
    pos.x = centerX - menuSize.x / 2 + (style.ItemSpacing.x * (menuEntries.size() + 1));
    window->DrawList->AddRectFilled(pos, pos + ImVec2{ menuSize.x, 4 }, ImGui::GetColorU32(ImVec4(0.30f, 0.31f, 0.41f, 1.0f)),
                                    true, style.WindowRounding);
    pos.y += style.ItemSpacing.y;
    float sectionHeight = menuSize.y - headerHeight - 4 - style.ItemSpacing.y * 2;
    float columnHeight = sectionHeight - style.ItemSpacing.y * 4;
    ImGui::SetNextWindowPos(pos + style.ItemSpacing * 2);
    // Wide enough for the longest entry (fonts differ in width), within a third of the menu.
    float sidebarWidth = 200 - style.ItemSpacing.x;
    const float groupIndent = ImGui::GetFontSize() * 1.5f;
    auto groupOf = [&](const std::string& label) -> std::string {
        const auto& sidebars = menuEntries.at(headerIndex).sidebars;
        auto it = sidebars.find(label);
        return it == sidebars.end() ? "" : it->second.group;
    };
    for (auto& label : menuEntries.at(headerIndex).sidebarOrder) {
        const std::string group = groupOf(label);
        const float extra = group.empty() ? 0.0f : groupIndent;
        sidebarWidth = std::fmaxf(sidebarWidth, ImGui::CalcTextSize(label.c_str()).x + extra +
                                                     style.FramePadding.x * 2 + style.WindowPadding.x * 2 +
                                                     style.ItemSpacing.x);
        if (!group.empty()) {
            sidebarWidth = std::fmaxf(sidebarWidth, ImGui::CalcTextSize(group.c_str()).x + style.FramePadding.x * 2 +
                                                         style.WindowPadding.x * 2 + style.ItemSpacing.x);
        }
    }
    sidebarWidth = std::fminf(sidebarWidth, menuSize.x / 3.0f);

    const char* sidebarCvar = menuEntries.at(headerIndex).sidebarCvar;

    std::string sectionIndex = CVarGetString(sidebarCvar, "");
    if (GetVectorIndexOf(menuEntries[headerIndex].sidebarOrder, sectionIndex) ==
        menuEntries[headerIndex].sidebarOrder.size()) {
        sectionIndex = menuEntries[headerIndex].sidebarOrder.at(0);
    }
    float sectionCenterX = pos.x + (sidebarWidth / 2);
    float topY = pos.y;
    ImGui::SetNextWindowSizeConstraints({ sidebarWidth, 0 }, { sidebarWidth, columnHeight });
    ImGui::BeginChild((menuEntries.at(headerIndex).label + " Section").c_str(), { sidebarWidth, columnHeight * 3 },
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize, ImGuiWindowFlags_NoTitleBar);
    const std::string openGroup = groupOf(sectionIndex);
    // Groups closed by clicking them while open (their page stays shown; the group is highlighted).
    static std::unordered_set<std::string> sCollapsedGroups;
    std::string lastGroup = "";
    for (auto& sidebarLabel : menuEntries.at(headerIndex).sidebarOrder) {
        std::string nextIndex = "";
        const std::string group = groupOf(sidebarLabel);
        if (!group.empty() && group != lastGroup) {
            // The group's own entry: opens its first page; clicking it again folds its pages away.
            const bool active = group == openGroup;
            const bool expanded = active && !sCollapsedGroups.contains(group);
            UIWidgets::PushStyleButton(menuThemeIndex);
            if (!(active && !expanded)) {
                ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 }); // highlighted only when folded over the open page
            }
            if (ModernMenuSidebarEntry(group, 0.0f, expanded ? 1 : 0)) {
                if (active) {
                    if (expanded) {
                        sCollapsedGroups.insert(group);
                    } else {
                        sCollapsedGroups.erase(group);
                    }
                } else {
                    if (headerSearch) {
                        menuSearch.Clear();
                    }
                    sCollapsedGroups.erase(group);
                    CVarSetString(sidebarCvar, sidebarLabel.c_str());
                    CVarSave();
                    nextIndex = sidebarLabel;
                }
            }
            if (!(active && !expanded)) {
                ImGui::PopStyleColor();
            }
            UIWidgets::PopStyleButton();
        }
        lastGroup = group;
        if (!group.empty() && (group != openGroup || sCollapsedGroups.contains(group))) {
            if (nextIndex != "") {
                sectionIndex = nextIndex;
            }
            continue;
        }
        UIWidgets::PushStyleButton(menuThemeIndex);
        if (sectionIndex != sidebarLabel) {
            ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        }
        if (ModernMenuSidebarEntry(sidebarLabel, group.empty() ? 0.0f : groupIndent)) {
            if (headerSearch) {
                menuSearch.Clear();
            }
            CVarSetString(sidebarCvar, sidebarLabel.c_str());
            CVarSave();
            nextIndex = sidebarLabel;
        }
        if (sectionIndex != sidebarLabel) {
            ImGui::PopStyleColor();
        }
        UIWidgets::PopStyleButton();
        if (nextIndex != "") {
            sectionIndex = nextIndex;
        }
    }
    ImGui::EndChild();

    ImGui::PushFont(
        MenuFont(OTRGlobals::Instance->fontMonoLarger, OTRGlobals::Instance->fontMonoLargerBig, textScale));
    pos = ImVec2{ sectionCenterX + (sidebarWidth / 2), topY } + style.ItemSpacing * 2;
    window->DrawList->AddRectFilled(pos, pos + ImVec2{ 4, sectionHeight - style.FramePadding.y * 2 },
                                    ImGui::GetColorU32(ImVec4(0.30f, 0.31f, 0.41f, 1.0f)), true, style.WindowRounding);
    pos.x += 4 + style.ItemSpacing.x;
    // Page transition: when the page changes, its content fades in while rising a few pixels.
    static std::string sShownPage;
    static float sPageAnim = 1.0f;
    const std::string shownPage = headerIndex + "/" + sectionIndex;
    if (shownPage != sShownPage) {
        sShownPage = shownPage;
        sPageAnim = 0.0f;
    }
    sPageAnim = reduceMotion ? 1.0f : std::fminf(1.0f, sPageAnim + ImGui::GetIO().DeltaTime / 0.18f);
    const float pageEase = 1.0f - (1.0f - sPageAnim) * (1.0f - sPageAnim) * (1.0f - sPageAnim);
    pos.y += (1.0f - pageEase) * 12.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, sMenuFade * pageEase);
    ImGui::SetNextWindowPos(pos + style.ItemSpacing);
    float sectionWidth = menuSize.x - sidebarWidth - 4 - style.ItemSpacing.x * 4;
    std::string sectionMenuId = sectionIndex + " Settings";
    int columns = sidebar->at(sectionIndex).columnCount;
    size_t columnFuncs = sidebar->at(sectionIndex).columnWidgets.size();
    if (windowWidth < 800) {
        columns = 1;
    }
    // A page only gets as many columns as it fills: when nothing sits beside a column, it
    // takes the whole width instead of leaving an empty one next to it.
    int filledColumns = 0;
    for (auto& column : sidebar->at(sectionIndex).columnWidgets) {
        if (!column.empty()) {
            filledColumns++;
        }
    }
    columns = std::max(1, std::min(columns, filledColumns));
    // Fewer columns when they would get too narrow for the text (big menu text sizes).
    while (columns > 1 && (sectionWidth - style.ItemSpacing.x * columns) / columns < 360.0f * textScale) {
        columns--;
    }
    float columnWidth = (sectionWidth - style.ItemSpacing.x * columns) / columns;
    bool useColumns = columns > 1;
    if (!useColumns || (headerSearch && menuSearchText.length() > 0)) {
        ImGui::SameLine();
        // Pages scroll sideways (bar shown only when needed) if fixed-position rows run past the edge.
        ImGui::SetNextWindowSizeConstraints({ sectionWidth, 0 }, { sectionWidth, columnHeight });
        ImGui::BeginChild(sectionMenuId.c_str(), { sectionWidth, windowHeight * 4 }, ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_HorizontalScrollbar);
    }
    if (headerSearch && menuSearchText.length() > 0) {
        uint32_t searchCount = DrawSearchResults(menuSearchText);
        if (searchCount == 0) {
            ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize("No results found").x) / 2);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10.0f);
            ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 0.4f), "No results found");
        }
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize("Clear Search").x) / 2 - 10.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10.0f);
        UIWidgets::ButtonOptions clearBtnOpts = {};
        clearBtnOpts.size = UIWidgets::Sizes::Inline;
        if (UIWidgets::Button("Clear Search", clearBtnOpts)) {
            menuSearch.Clear();
        }

        ImGui::EndChild();
    } else {
        std::string menuLabel = menuEntries.at(headerIndex).label;
        if (MenuInit::GetUpdateFuncs().contains(menuLabel)) {
            if (MenuInit::GetUpdateFuncs()[menuLabel].contains(sectionIndex)) {
                for (auto& updateFunc : MenuInit::GetUpdateFuncs()[menuLabel][sectionIndex]) {
                    updateFunc();
                }
            }
        }
        // The page's filled columns, dealt into the columns that fit: when there is room for
        // fewer than the page has, a dropped column's widgets go into a remaining column
        // (never below the others, off screen), so each column still scrolls on its own.
        std::vector<size_t> filled;
        for (size_t i = 0; i < columnFuncs; i++) {
            if (!sidebar->at(sectionIndex).columnWidgets.at(i).empty()) {
                filled.push_back(i);
            }
        }
        const size_t drawColumns = useColumns ? static_cast<size_t>(columns) : 1;
        for (size_t c = 0; c < drawColumns; c++) {
            std::string sectionId = fmt::format("{} Column {}", sectionMenuId, c);
            if (useColumns) {
                ImGui::SetNextWindowSizeConstraints({ columnWidth, 0 }, { columnWidth, columnHeight });
                ImGui::BeginChild(sectionId.c_str(), { columnWidth, windowHeight * 4 }, ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_HorizontalScrollbar);
            }
            for (size_t k = c; k < filled.size(); k += drawColumns) {
                for (auto& entry : sidebar->at(sectionIndex).columnWidgets.at(filled[k])) {
                    MenuDrawItem(entry, 90 / sidebar->at(sectionIndex).columnCount, menuThemeIndex);
                }
            }
            if (useColumns) {
                ImGui::EndChild();
            }
            if (c + 1 < drawColumns) {
                ImGui::SameLine();
            }
        }
    }
    if (!useColumns || menuSearchText.length() > 0) {
        ImGui::EndChild();
    }
    ImGui::PopStyleVar(); // page transition
    ImGui::PopFont();
    ImGui::PopFont();
    // The text size applies to this menu only; other windows share these fonts.
    OTRGlobals::Instance->fontStandardLargest->Scale = 1.0f;
    OTRGlobals::Instance->fontMonoLarger->Scale = 1.0f;

    // The fade alpha, plus the border size when not popped out.
    ImGui::PopStyleVar(popout ? 1 : 2);
    ImGui::EndChild();
    ImGui::PopStyleColor(); // scroll bar track
    // Pill-shaped scroll bar tracks, drawn into each scrolling box's parent so they sit behind
    // the bar itself.
    ImGuiWindow* menuWindow = ImGui::GetCurrentWindow();
    const ImVec4 trackColour(0.07f, 0.07f, 0.11f, 0.35f * sMenuFade);
    for (ImGuiWindow* w : GImGui->Windows) {
        if (!w->Active || w == menuWindow || w->RootWindow != menuWindow || w->ParentWindow == nullptr) {
            continue;
        }
        for (int axis = 0; axis < 2; axis++) {
            if (!(axis == ImGuiAxis_X ? w->ScrollbarX : w->ScrollbarY)) {
                continue;
            }
            const ImRect r = ImGui::GetWindowScrollbarRect(w, static_cast<ImGuiAxis>(axis));
            ImDrawList* dl = w->ParentWindow->DrawList;
            dl->PushClipRect(w->OuterRectClipped.Min, w->OuterRectClipped.Max, true);
            dl->AddRectFilled(r.Min, r.Max, ImGui::GetColorU32(trackColour),
                              std::fminf(r.GetWidth(), r.GetHeight()) * 0.5f);
            dl->PopClipRect();
        }
    }
    if (popout) {
        poppedSize = ImGui::GetWindowSize();
        poppedPos = ImGui::GetWindowPos();
    }
    if (freshOpen) {
        freshOpen = false;
    }
    ImGui::End();
}
} // namespace Ship
