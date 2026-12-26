#pragma once

#include <atomic>
#include <optional>
#include <string>

// Reads a page from the internet as text.
namespace WebText {

/// The text at an https address, or nothing if it can't be read. Waits for the answer, so call it from a thread of its
/// own; setting `stop` makes it give up early.
std::optional<std::string> Fetch(const std::string& url, const std::atomic<bool>& stop);

} // namespace WebText
