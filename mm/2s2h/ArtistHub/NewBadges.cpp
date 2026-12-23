#include "NewBadges.h"
#include "ArtistHubPages.h"
#include "2s2h/BenGui/UIWidgets.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <libultraship/libultraship.h>

namespace {

struct NewPage {
    const char* tab;
    const char* page;
};

const NewPage kNew[] = {
    { "Settings", "Accessibility" },          { "Settings", "Controls" },
    { "Artist Hub", kPageLightAndShadow },    { "Artist Hub", kPageEnvironment },
    { "Artist Hub", kPageColour },            { "Artist Hub", kPageCustomHud },
    { "Artist Hub", kPageControls },          { "Artist Hub", kPageTitleCards },
    { "Artist Hub", kPageDialogue },          { "Artist Hub", kPagePhotoMode },
    { "Artist Hub", kPageFineTuning },
};

constexpr float kTextScale = 0.62f; // of the label it stands beside
constexpr const char* kText = "NEW";

ImU32 Red() {
    return ImGui::GetColorU32(UIWidgets::ColorValues.at(UIWidgets::Colors::Red));
}

std::string Name(std::string what) {
    std::erase_if(what, [](char c) { return !isalnum((unsigned char)c); });
    return "gArtistHub.Seen." + what;
}

bool Seen(const std::string& name) {
    return CVarGetInteger(name.c_str(), 0) != 0;
}

void See(const std::string& name) {
    if (!Seen(name)) {
        CVarSetInteger(name.c_str(), 1);
        Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
    }
}

ImVec2 BadgeSize() {
    const float size = ImGui::GetFontSize() * kTextScale;
    const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, kText);
    return ImVec2(std::ceil(text.x + size * 0.8f), std::ceil(size * 1.35f));
}

} // namespace

bool NewBadges::Tab(const std::string& tab) {
    if (Seen(Name("Tab" + tab))) {
        return false;
    }
    return std::any_of(std::begin(kNew), std::end(kNew), [&](const NewPage& p) { return tab == p.tab && Page(tab, p.page); });
}

bool NewBadges::Page(const std::string& tab, const std::string& page) {
    return std::any_of(std::begin(kNew), std::end(kNew), [&](const NewPage& p) { return tab == p.tab && page == p.page; }) &&
           !Seen(Name("Page" + tab + page));
}

bool NewBadges::Group(const std::string& tab, const std::vector<std::string>& pages) {
    return std::any_of(pages.begin(), pages.end(), [&](const std::string& page) { return Page(tab, page); });
}

void NewBadges::Opened(const std::string& tab) {
    if (Tab(tab)) {
        See(Name("Tab" + tab));
    }
}

void NewBadges::Opened(const std::string& tab, const std::string& page) {
    if (Page(tab, page)) {
        See(Name("Page" + tab + page));
    }
}

float NewBadges::Width() {
    return BadgeSize().x + std::ceil(ImGui::GetFontSize() * 0.35f);
}

void NewBadges::Draw(ImDrawList* list, float left, float middle) {
    const ImVec2 size = BadgeSize();
    const float font = ImGui::GetFontSize() * kTextScale;
    const ImVec2 min(std::floor(left + ImGui::GetFontSize() * 0.35f), std::floor(middle - size.y * 0.5f));
    const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, 0.0f, kText);
    list->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), Red(), size.y * 0.35f);
    list->AddText(ImGui::GetFont(), font,
                  ImVec2(std::floor(min.x + (size.x - text.x) * 0.5f), std::floor(min.y + (size.y - text.y) * 0.5f)),
                  ImGui::GetColorU32(ImVec4(0.07f, 0.07f, 0.11f, 1.0f)), kText);
}

void NewBadges::DotOnLastItem(const char* what) {
    struct Visit {
        bool showing = false;
        int lastFrame = -10;
        double firstSeen = -1.0;
    };
    static std::map<std::string, Visit> sVisits;
    Visit& visit = sVisits[what];
    const std::string name = Name(std::string("Item") + what);
    const int frame = ImGui::GetFrameCount();
    if (frame - visit.lastFrame > 2) { // the page was just opened
        visit.showing = !Seen(name);
        visit.firstSeen = -1.0;
    }
    visit.lastFrame = frame;
    if (!visit.showing) {
        return;
    }
    if (ImGui::IsItemVisible()) {
        if (visit.firstSeen < 0.0) {
            visit.firstSeen = ImGui::GetTime();
        } else if (ImGui::GetTime() - visit.firstSeen > 1.0) {
            See(name); // the dot itself stays until the page is left
        }
    }
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float radius = std::max(4.0f, ImGui::GetFontSize() * 0.24f);
    const float x = min.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::CalcTextSize(what).x + radius * 3.0f;
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(x, (min.y + max.y) * 0.5f), radius, Red());
}
