#include <ship/window/gui/WindowSnap.h>
#include <algorithm>
#include <unordered_set>
#include "2s2h/ArtistHub/NewBadges.h"
#include "Menu.h"
#include "2s2h/ArtistHub/PhotoMode.h"
#include "2s2h/ArtistHub/ModernControls.h"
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

// Splits a label into lines no wider than maxWidth, breaking only between words.
static std::vector<std::string> LabelLines(const std::string& label, float maxWidth) {
    std::vector<std::string> lines;
    std::string line;
    size_t at = 0;
    while (at < label.size()) {
        const size_t end = std::min(label.find(' ', at), label.size());
        const std::string word = label.substr(at, end - at);
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && ImGui::CalcTextSize(longer.c_str()).x > maxWidth) {
            lines.push_back(line);
            line = word;
        } else {
            line = longer;
        }
        at = end + 1;
    }
    lines.push_back(line);
    return lines;
}

static float LongestWord(const std::string& label) {
    float widest = 0.0f;
    for (size_t at = 0; at < label.size();) {
        const size_t end = std::min(label.find(' ', at), label.size());
        widest = std::max(widest, ImGui::CalcTextSize(label.substr(at, end - at).c_str()).x);
        at = end + 1;
    }
    return widest;
}

// indent: pages inside a sidebar group are centred in the space right of this many pixels.
// arrow: a group entry's arrow after the label (-1 none, 0 closed, 1 open).
// A label too long for the sidebar continues on the next line, so it is never cut off.
bool ModernMenuSidebarEntry(std::string label, float indent = 0.0f, int arrow = -1, bool isNew = false) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiID sidebarId = window->GetID(std::string(label + "##Sidebar").c_str());
    const float badge = isNew ? NewBadges::Width() : 0.0f;
    const float arrowExtra = badge + (arrow >= 0 ? style.ItemInnerSpacing.x + ImGui::GetFontSize() : 0.0f);
    const float room = window->WorkRect.GetWidth() - indent - style.FramePadding.x * 2.0f;
    const std::vector<std::string> lines = LabelLines(label, room - arrowExtra);
    const float lineHeight = ImGui::GetFontSize();
    float textWidth = 0.0f;
    for (const std::string& line : lines) {
        textWidth = std::max(textWidth, ImGui::CalcTextSize(line.c_str()).x);
    }
    const ImVec2 labelSize(textWidth + arrowExtra, lineHeight * lines.size());
    ImVec2 pos = window->DC.CursorPos;
    pos.y = std::floor(pos.y + style.FramePadding.y);
    pos.x = std::floor(window->WorkRect.GetCenter().x + indent * 0.5f - labelSize.x * 0.5f);
    if (indent > 0.0f) {
        // A guide line down the left of the group's pages.
        const float lineX = std::floor(window->WorkRect.Min.x + indent * 0.45f);
        window->DrawList->AddRectFilled(ImVec2(lineX, pos.y - style.FramePadding.y - style.ItemSpacing.y * 0.5f),
                                        ImVec2(lineX + 2.0f, pos.y + labelSize.y + style.FramePadding.y +
                                                                 style.ItemSpacing.y * 0.5f),
                                        ImGui::GetColorU32(ImVec4(0.45f, 0.46f, 0.60f, 1.0f)));
    }
    const ImRect bb = { pos - style.FramePadding, pos + labelSize + style.FramePadding };
    ImGui::ItemSize(bb.GetSize(), style.FramePadding.y);
    ImGui::ItemAdd(bb, sidebarId);
    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(bb, sidebarId, &hovered, &held);
    if (pressed) {
        ImGui::MarkItemEdited(sidebarId);
    }
    window->DrawList->AddRectFilled(bb.Min, bb.Max,
                                    ImGui::GetColorU32((held && hovered) ? ImGuiCol_ButtonActive
                                                       : hovered         ? ImGuiCol_ButtonHovered
                                                                         : ImGuiCol_Button),
                                    3.0f);
    ImGui::RenderNavCursor(bb, sidebarId);
    for (size_t i = 0; i < lines.size(); i++) {
        const float width = ImGui::CalcTextSize(lines[i].c_str()).x;
        const ImVec2 at(std::floor(pos.x + (textWidth - width) * 0.5f), pos.y + lineHeight * i);
        UIWidgets::RenderText(at, lines[i].c_str(), nullptr, true);
    }
    if (isNew) {
        NewBadges::Draw(window->DrawList, pos.x + textWidth, pos.y + labelSize.y * 0.5f);
    }
    if (arrow >= 0) {
        ImGui::RenderArrow(window->DrawList,
                           ImVec2(pos.x + textWidth + badge + style.ItemInnerSpacing.x,
                                  pos.y + (labelSize.y - lineHeight) * 0.5f),
                           ImGui::GetColorU32(ImGuiCol_Text), arrow == 1 ? ImGuiDir_Down : ImGuiDir_Right, 1.0f);
    }
    return pressed;
}

bool ModernMenuHeaderEntry(std::string label, bool isNew = false) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 pos = window->DC.CursorPos;
    const ImGuiID headerId = window->GetID(std::string(label + "##Header").c_str());
    ImVec2 labelSize = ImGui::CalcTextSize(label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    const float textWidth = labelSize.x;
    labelSize.x += isNew ? NewBadges::Width() : 0.0f;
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
    ImGui::RenderNavCursor(bb, headerId);
    pos += style.FramePadding;
    UIWidgets::RenderText(pos, label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()), true);
    if (isNew) {
        NewBadges::Draw(window->DrawList, pos.x + textWidth, pos.y + labelSize.y * 0.5f);
    }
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
                        // A switch that leaves its name to the section title above it needs the name here.
                        std::shared_ptr<UIWidgets::CheckboxOptions> checkbox;
                        if (info.type == WIDGET_CVAR_CHECKBOX) {
                            checkbox = std::static_pointer_cast<UIWidgets::CheckboxOptions>(info.options);
                        }
                        const bool unnamed =
                            checkbox != nullptr && checkbox->labelPosition == UIWidgets::LabelPosition::None;
                        if (unnamed) {
                            checkbox->labelPosition = UIWidgets::LabelPosition::Near;
                        }
                        MenuDrawItem(info, 90 / sidebar.columnCount, menuThemeIndex);
                        if (unnamed) {
                            checkbox->labelPosition = UIWidgets::LabelPosition::None;
                        }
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

    // Artist Hub: settings Modern Controls decides while it's on.
    if (widget.cVar != nullptr && ModernControls::TakesOver(widget.cVar)) {
        widget.options->disabled = true;
        widget.options->disabledTooltip = "Modern Controls (Artist Hub > Other) sets this while it's on.";
    } else if (widget.cVar != nullptr && widget.preFunc == nullptr && widget.options->disabledTooltip != nullptr &&
               strcmp(widget.options->disabledTooltip, "Modern Controls (Artist Hub > Other) sets this while it's on.") == 0) {
        widget.options->disabled = false; // it was turned off
    }

    if (widget.sameLine) {
        ImGui::SameLine();
    }

    // Labels wrap to the width on screen instead of running past it. Custom widgets lay out their
    // own text. (An object, because some cases below return early.)
    struct WrapLabels {
        explicit WrapLabels(bool on) : on(on) {
            if (on) {
                ImGui::PushTextWrapPos(0.0f);
            }
        }
        ~WrapLabels() {
            if (on) {
                ImGui::PopTextWrapPos();
            }
        }
        bool on;
    } wrapLabels(widget.type != WIDGET_CUSTOM && widget.type != WIDGET_SEARCH);
    // How many characters of a label fit after `taken` pixels of box or padding (the menu's font
    // is monospaced).
    auto fitCharacters = [](float taken) {
        const float room = ImGui::GetContentRegionAvail().x - taken;
        return (uint32_t)std::max(room / std::max(ImGui::CalcTextSize("0").x, 1.0f), 4.0f);
    };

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
                const uint32_t fits = std::min(width, fitCharacters(ImGui::GetFontSize() + 16.0f + 24.0f));
                if (UIWidgets::Checkbox(UIWidgets::WrappedText(widget.name.c_str(), fits).c_str(), pointer,
                                        *options)) {
                    if (widget.callback != nullptr) {
                        widget.callback(widget);
                    }
                }
            } break;
            case WIDGET_CVAR_CHECKBOX: {
                auto options = std::static_pointer_cast<UIWidgets::CheckboxOptions>(widget.options);
                options->color = menuThemeIndex;
                const float box = (ImGui::GetFontSize() + 16.0f) * (options->isSwitch ? UIWidgets::SWITCH_WIDTH : 1.0f);
                const uint32_t fits = std::min(width, fitCharacters(box + 24.0f));
                if (UIWidgets::CVarCheckbox(UIWidgets::WrappedText(widget.name.c_str(), fits).c_str(), widget.cVar,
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
                const std::string label = UIWidgets::WrappedText(widget.name, fitCharacters(options->padding.x * 2.0f));
                if (UIWidgets::Button(label.c_str(), *options)) {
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
    const float textScale = std::clamp(CVarGetInteger(CVAR_MENU_TEXT_SCALE, MENU_TEXT_SCALE_DEFAULT), MENU_TEXT_SCALE_MIN,
                                         MENU_TEXT_SCALE_MAX) / 100.0f;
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
    UIWidgets::ApplyMenuStyle(menuThemeIndex);
    // Thick enough to grab easily.
    ImGui::GetStyle().ScrollbarSize = 16.0f;

    // While a slider on the Artist Hub page is dragged, the menu fades almost away so the
    // change can be seen on the game; it comes back when the slider is let go.
    static float sMenuFade = 1.0f;
    // Only while a value is really changing: pressing a greyed-out slider makes ImGui treat the
    // press as a drag on the window background, which edits nothing.
    // Only on the pages that change the picture (Light & Shadow, Effects, Colour, HUD): the font pages have
    // their own previews, so fading there just hides the slider.
    bool picturePage = false;
    if (std::string(CVarGetString("gSettings.Menu.ActiveHeader", "")) == "Artist Hub" &&
        menuEntries.contains("Artist Hub")) {
        const std::string page = CVarGetString(menuEntries.at("Artist Hub").sidebarCvar, "");
        picturePage = page == "Light & Shadow" || page == "Effects" || page == "Colour" || page == "HUD" ||
                      (page == "Photo Mode" && PhotoMode_IsOpen());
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
    if (popout) {
        Ship::WindowSnap::KeepInGame("Main Menu");
    }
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
    const bool headerSearch = !CVarGetInteger("gSettings.Menu.SidebarSearch", 0);
    // Full screen menu with widths below 1280, heights below 800.
    // 5% of screen width/height padding on both sides above those resolutions.
    // Menu width will never exceed a 16:9 aspect ratio.
    ImVec2 menuSize = { windowWidth, windowHeight };
    if (windowWidth > 1280) {
        // Never below 1280, so the menu doesn't jump narrower as the window grows past it.
        menuSize.x = std::fmaxf(1280.0f, std::fminf(windowWidth * 0.9f, (windowHeight * 1.77f)));
    }
    if (windowHeight > 800) {
        menuSize.y = std::fmaxf(800.0f, windowHeight * 0.9f);
    }
    menuSize = ImFloor(menuSize);
    pos = ImFloor(window->WorkRect.Min + (window->WorkRect.GetSize() - menuSize) * 0.5f);
    const ImRect block(pos, pos + menuSize);
    ImGui::SetNextWindowPos(pos);
    // ImGui rounds a scroll bar's track only on the window's outer corners; inside the menu its
    // track is hidden and a full pill is drawn behind it instead (see the end of DrawElement).
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("Menu Block", menuSize, ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    std::unordered_map<std::string, SidebarEntry>* sidebar;
    // The header flows like text: the tabs, then the search box, left to right, continuing on a
    // new row when the next one doesn't fit. The three buttons keep the top right corner. Nothing
    // shrinks, so a big Menu Text Size stays big in a small window.
    const ImVec2 framePad = style.FramePadding;
    const float headerGap = style.ItemSpacing.x;
    const float rowHeight = std::floor(ImGui::GetFontSize() + framePad.y * 2.0f);
    const float rowStep = rowHeight + headerGap;
    auto iconWidth = [&](const char* icon) { return std::ceil(ImGui::CalcTextSize(icon).x + framePad.x * 2.0f); };
    const float quitWidth = iconWidth(ICON_FA_POWER_OFF);
    const float resetWidth = iconWidth(ICON_FA_UNDO);
    const float closeWidth = iconWidth(ICON_FA_TIMES_CIRCLE);
    const float buttonsWidth = quitWidth + resetWidth + closeWidth + headerGap * 2.0f;
    auto rowRoom = [&](int row) { return row == 0 ? menuSize.x - buttonsWidth - headerGap * 2.0f : menuSize.x; };
    float longestTab = 0.0f;
    auto tabWidth = [](const std::string& label) {
        return ImGui::CalcTextSize(label.c_str()).x + (NewBadges::Tab(label) ? NewBadges::Width() : 0.0f);
    };
    for (auto& label : menuOrder) {
        longestTab = std::max(longestTab, tabWidth(label));
    }
    // Only a tab wider than the whole menu (tiny windows) has to shrink.
    const float headerFit =
        std::clamp((menuSize.x - framePad.x * 2.0f) / std::max(longestTab, 1.0f), 0.3f, 1.0f);
    ImFont* headerFont = ImGui::GetFont();
    const float headerFontScale = headerFont->Scale;
    headerFont->Scale = headerFontScale * headerFit;
    ImGui::PushFont(headerFont);
    std::vector<ImVec2> tabPositions;
    int headerRow = 0;
    float headerX = 0.0f;
    for (auto& label : menuOrder) {
        const float width = std::ceil(tabWidth(label) + framePad.x * 2.0f);
        if (headerX + width > rowRoom(headerRow) && (headerX > 0.0f || headerRow == 0)) {
            headerRow++;
            headerX = 0.0f;
        }
        tabPositions.push_back(block.Min + ImVec2(headerX, headerRow * rowStep));
        headerX += width + headerGap;
    }
    // The search box takes what is left of the last row, or a row of its own when that is too
    // little for its "Search..." text.
    float searchWidth = 0.0f;
    ImVec2 searchPos;
    if (headerSearch) {
        const float searchMin = std::ceil(ImGui::CalcTextSize("Search...").x + framePad.x * 2.0f);
        if (headerX + searchMin > rowRoom(headerRow)) {
            headerRow++;
            headerX = 0.0f;
        }
        const float most = headerRow == 0 ? std::max(200.0f, searchMin) : ImGui::GetFontSize() * 24.0f;
        searchWidth = std::floor(std::min(most, rowRoom(headerRow) - headerX));
        searchPos = block.Min + ImVec2(headerX, headerRow * rowStep);
    }
    const float headerBottom = block.Min.y + headerRow * rowStep + rowHeight;
    bool autoFocus = CVarGetInteger("gSettings.Menu.SearchAutofocus", 0);
    uint8_t curIndex = 0;
    for (auto& label : menuOrder) {
        ImGui::SetCursorScreenPos(tabPositions.at(curIndex));
        auto& entry = menuEntries.at(label);
        std::string nextIndex = label;
        UIWidgets::PushStyleButton(menuThemeIndex);
        if (headerIndex != label) {
            ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        }
        if (ModernMenuHeaderEntry(entry.label, NewBadges::Tab(label))) {
            NewBadges::Opened(label);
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
        ImGui::SetCursorScreenPos(searchPos);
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
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.88f)); // 4.5:1 on the box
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
    headerFont->Scale = headerFontScale; // restored before the pop so the sidebar keeps its size
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(block.Max.x - buttonsWidth, block.Min.y));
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
    ImGui::SameLine(0.0f, headerGap);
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
    ImGui::SameLine(0.0f, headerGap);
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

    // Line under the header, then the sidebar, the divider and the page side by side.
    const ImU32 lineColour = ImGui::GetColorU32(ImVec4(0.30f, 0.31f, 0.41f, 1.0f));
    const float lineY = headerBottom + headerGap;
    window->DrawList->AddRectFilled(ImVec2(block.Min.x, lineY), ImVec2(block.Max.x, lineY + 4.0f), lineColour, 2.0f);
    const float bodyTop = lineY + 4.0f + headerGap;
    const float columnHeight = std::max(block.Max.y - bodyTop, 64.0f);
    const float gutter = 24.0f; // the divider's grab area: easy to hit, and the space between the two sides
    const float groupIndent = ImGui::GetFontSize() * 1.5f;
    auto groupOf = [&](const std::string& label) -> std::string {
        const auto& sidebars = menuEntries.at(headerIndex).sidebars;
        auto it = sidebars.find(label);
        return it == sidebars.end() ? "" : it->second.group;
    };
    // Automatic width: every label on one line if that leaves the page enough room. Labels wrap
    // between words when narrower, so the sidebar never gets smaller than its longest word.
    const float entryPadding = framePad.x * 2.0f + style.ScrollbarSize;
    const float arrowExtra = style.ItemInnerSpacing.x + ImGui::GetFontSize();
    float widestLabel = 0.0f, widestWord = 0.0f;
    for (auto& label : menuEntries.at(headerIndex).sidebarOrder) {
        const std::string group = groupOf(label);
        const float extra = entryPadding + (group.empty() ? 0.0f : groupIndent) +
                            (NewBadges::Page(headerIndex, label) ? NewBadges::Width() : 0.0f);
        widestLabel = std::max(widestLabel, ImGui::CalcTextSize(label.c_str()).x + extra);
        widestWord = std::max(widestWord, LongestWord(label) + extra);
        if (!group.empty()) {
            const float badgeExtra = NewBadges::Page(headerIndex, label) ? NewBadges::Width() : 0.0f;
            widestLabel = std::max(widestLabel, ImGui::CalcTextSize(group.c_str()).x + entryPadding + arrowExtra + badgeExtra);
            widestWord = std::max(widestWord, LongestWord(group) + entryPadding + arrowExtra + badgeExtra);
        }
    }
    // The page keeps enough room for its sliders and buttons, however far the divider is dragged.
    const float bodyWidth = menuSize.x - gutter;
    const float pageMin = std::min(20.0f * textScale * 9.0f, bodyWidth * 0.62f);
    const float sidebarMax = std::floor(std::min(bodyWidth * 0.65f, bodyWidth - pageMin));
    const float sidebarMin = std::min(std::ceil(widestWord), sidebarMax);
    // The user's own width, in percent of the menu (0 = automatic). Set by dragging the divider or
    // in Settings > Accessibility. Held still while any other control is in use, so the slider
    // there doesn't move away under the pointer.
    static float sSidebarPercent = -1.0f;
    const ImGuiID dividerId = ImGui::GetID("##SidebarDivider");
    if (sSidebarPercent < 0.0f || ImGui::GetActiveID() == 0 || ImGui::GetActiveID() == dividerId) {
        sSidebarPercent = std::clamp(CVarGetFloat("gSettings.Menu.SidebarWidth", 0.0f), 0.0f, 65.0f);
    }
    const float wantedWidth = sSidebarPercent > 0.0f
                                  ? menuSize.x * sSidebarPercent / 100.0f
                                  : std::min(std::max(widestLabel, 200.0f), (menuSize.x - gutter) * 0.4f);
    const float sidebarWidth = std::floor(std::clamp(wantedWidth, sidebarMin, sidebarMax));

    const char* sidebarCvar = menuEntries.at(headerIndex).sidebarCvar;

    std::string sectionIndex = CVarGetString(sidebarCvar, "");
    if (GetVectorIndexOf(menuEntries[headerIndex].sidebarOrder, sectionIndex) ==
        menuEntries[headerIndex].sidebarOrder.size()) {
        sectionIndex = menuEntries[headerIndex].sidebarOrder.at(0);
    }
    ImGui::SetCursorScreenPos(ImVec2(block.Min.x, bodyTop));
    ImGui::BeginChild((menuEntries.at(headerIndex).label + " Section").c_str(), { sidebarWidth, columnHeight },
                      ImGuiChildFlags_None, ImGuiWindowFlags_NoTitleBar);
    // Only when the longest word is wider than the whole sidebar (tiny windows) do the labels
    // shrink, all together so they stay one size.
    const float sidebarFit =
        std::clamp((sidebarWidth - entryPadding) / std::max(widestWord - entryPadding, 1.0f), 0.3f, 1.0f);
    if (sidebarFit < 1.0f) {
        ImGui::SetWindowFontScale(sidebarFit * 0.98f); // a hair under, for rounding
    }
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
            UIWidgets::PushStyleButton(UIWidgets::Shade(UIWidgets::ColorValues.at(menuThemeIndex), UIWidgets::Role::TabOpen));
            if (!(active && !expanded)) {
                ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 }); // highlighted only when folded over the open page
            }
            // Its badge while the pages that have one are folded away.
            std::vector<std::string> inside;
            for (auto& other : menuEntries.at(headerIndex).sidebarOrder) {
                if (groupOf(other) == group) {
                    inside.push_back(other);
                }
            }
            if (ModernMenuSidebarEntry(group, 0.0f, expanded ? 1 : 0, !expanded && NewBadges::Group(headerIndex, inside))) {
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
        UIWidgets::PushStyleButton(UIWidgets::Shade(UIWidgets::ColorValues.at(menuThemeIndex), UIWidgets::Role::TabOpen));
        if (sectionIndex != sidebarLabel) {
            ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        }
        if (ModernMenuSidebarEntry(sidebarLabel, group.empty() ? 0.0f : std::floor(groupIndent * sidebarFit), -1,
                                   NewBadges::Page(headerIndex, sidebarLabel))) {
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
        MenuFont(OTRGlobals::Instance->fontMenuText, OTRGlobals::Instance->fontMenuTextBig, textScale));
    {
        // The divider: drag it to resize the sidebar, double-click for the automatic width.
        const ImRect grab(ImVec2(block.Min.x + sidebarWidth, bodyTop),
                          ImVec2(block.Min.x + sidebarWidth + gutter, bodyTop + columnHeight));
        static float sGrabOffset = 0.0f;
        bool hovered = false, held = false;
        ImGui::SetCursorScreenPos(grab.Min);
        // Mouse only: with a keyboard or controller, use the slider in Settings > Accessibility.
        if (ImGui::ItemAdd(grab, dividerId, nullptr, ImGuiItemFlags_NoNav)) {
            ImGui::ButtonBehavior(grab, dividerId, &hovered, &held);
        }
        if (ImGui::IsItemActivated()) {
            sGrabOffset = ImGui::GetIO().MousePos.x - grab.Min.x;
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            CVarClear("gSettings.Menu.SidebarWidth");
            Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
        } else if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
            const float width =
                std::clamp(ImGui::GetIO().MousePos.x - sGrabOffset - block.Min.x, sidebarMin, sidebarMax);
            CVarSetFloat("gSettings.Menu.SidebarWidth", width / menuSize.x * 100.0f);
        }
        if (ImGui::IsItemDeactivated()) {
            Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
        }
        if (hovered || held) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        // Light enough to stand out 3:1 from the menu's background, lighter still while in use.
        const ImU32 colour = ImGui::GetColorU32(held      ? ImVec4(0.85f, 0.86f, 0.96f, 1.0f)
                                                : hovered ? ImVec4(0.66f, 0.68f, 0.84f, 1.0f)
                                                          : ImVec4(0.45f, 0.46f, 0.60f, 1.0f));
        const ImVec2 centre = ImFloor(grab.GetCenter());
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(ImVec2(centre.x - 2.0f, grab.Min.y), ImVec2(centre.x + 2.0f, grab.Max.y), colour, 2.0f);
        // A handle in the middle shows it can be dragged.
        const float handle = std::min(28.0f, columnHeight * 0.25f);
        draw->AddRectFilled(ImVec2(centre.x - 5.0f, centre.y - handle), ImVec2(centre.x + 5.0f, centre.y + handle),
                            colour, 5.0f);
        for (int i = -1; i <= 1; i++) {
            draw->AddCircleFilled(ImVec2(centre.x, centre.y + i * 9.0f), 2.0f,
                                  ImGui::GetColorU32(ImVec4(0.07f, 0.07f, 0.11f, 1.0f)));
        }
    }
    // Page transition: when the page changes, its content fades in while rising a few pixels.
    static std::string sShownPage;
    static float sPageAnim = 1.0f;
    const std::string shownPage = headerIndex + "/" + sectionIndex;
    if (shownPage != sShownPage) {
        sShownPage = shownPage;
        sPageAnim = 0.0f;
    }
    // Any way of getting to a page counts, also opening the menu on it.
    NewBadges::Opened(headerIndex, sectionIndex);
    sPageAnim = reduceMotion ? 1.0f : std::fminf(1.0f, sPageAnim + ImGui::GetIO().DeltaTime / 0.18f);
    const float pageEase = 1.0f - (1.0f - sPageAnim) * (1.0f - sPageAnim) * (1.0f - sPageAnim);
    const ImVec2 pagePos(block.Min.x + sidebarWidth + gutter, bodyTop + std::floor((1.0f - pageEase) * 12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, sMenuFade * pageEase);
    const float sectionWidth = block.Max.x - pagePos.x;
    // As wide as the sidebar's divider, so every column starts equally far from the line on its left.
    const float columnGap = gutter;
    // Text and rulers wrap to the width on screen. (ImGui keeps laying them out to the widest the
    // page has ever been, so a page opened in a big window stayed too wide in a small one.)
    auto fitPage = []() {
        ImGuiWindow* page = ImGui::GetCurrentWindow();
        page->WorkRect.Max.x = std::min(page->WorkRect.Max.x, page->ContentRegionRect.Max.x);
    };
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
    while (columns > 1 && (sectionWidth - columnGap * (columns - 1)) / columns < 360.0f * textScale) {
        columns--;
    }
    const float columnWidth = std::floor((sectionWidth - columnGap * (columns - 1)) / columns);
    bool useColumns = columns > 1;
    if (!useColumns || (headerSearch && menuSearchText.length() > 0)) {
        ImGui::SetCursorScreenPos(pagePos);
        // Pages scroll sideways (bar shown only when needed) if fixed-position rows run past the edge.
        ImGui::SetNextWindowSizeConstraints({ sectionWidth, 0 }, { sectionWidth, columnHeight });
        ImGui::BeginChild(sectionMenuId.c_str(), { sectionWidth, windowHeight * 4 }, ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_HorizontalScrollbar);
        fitPage();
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
                ImGui::SetCursorScreenPos(pagePos + ImVec2(c * (columnWidth + columnGap), 0.0f));
                ImGui::SetNextWindowSizeConstraints({ columnWidth, 0 }, { columnWidth, columnHeight });
                ImGui::BeginChild(sectionId.c_str(), { columnWidth, windowHeight * 4 }, ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_HorizontalScrollbar);
                fitPage();
            }
            for (size_t k = c; k < filled.size(); k += drawColumns) {
                for (auto& entry : sidebar->at(sectionIndex).columnWidgets.at(filled[k])) {
                    MenuDrawItem(entry, 90 / sidebar->at(sectionIndex).columnCount, menuThemeIndex);
                }
            }
            if (useColumns) {
                ImGui::EndChild();
            }
        }
        // A line between columns, so the two sides read as separate.
        for (size_t c = 1; useColumns && c < drawColumns; c++) {
            const float x = std::floor(pagePos.x + c * (columnWidth + columnGap) - columnGap * 0.5f) + 0.5f;
            ImVec4 line = ImGui::GetStyleColorVec4(ImGuiCol_Text);
            line.w *= 0.4f * sMenuFade;
            ImGui::GetWindowDrawList()->AddLine(ImVec2(x, pagePos.y), ImVec2(x, pagePos.y + columnHeight),
                                                ImGui::GetColorU32(line), 2.0f);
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
    OTRGlobals::Instance->fontMenuText->Scale = 1.0f;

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
