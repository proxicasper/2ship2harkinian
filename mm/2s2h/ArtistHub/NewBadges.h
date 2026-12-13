#pragma once

#include <string>
#include <vector>
#include <imgui.h>

// Points out what the Artist Hub adds to 2 Ship 2 Harkinian's menu: a small NEW badge beside a tab or a page until it's
// opened for the first time, and a dot in the same red beside a single new thing on an older page.
namespace NewBadges {

// Whether a tab ("Artist Hub"), or a page of one, still has its badge.
bool Tab(const std::string& tab);
bool Page(const std::string& tab, const std::string& page);
// The same for a folded group of pages.
bool Group(const std::string& tab, const std::vector<std::string>& pages);

void Opened(const std::string& tab);
void Opened(const std::string& tab, const std::string& page);

// The room a badge takes beside a label in the current font, the gap included.
float Width();
// Draws it with its left side at `left`, centred on the line at `middle`.
void Draw(ImDrawList* list, float left, float middle);

// A dot at the right end of the header just drawn, from the first time it's on screen until the page is left.
void DotOnLastItem(const char* what);

} // namespace NewBadges
