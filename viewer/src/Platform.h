// license:GPLv3+
// Native services the webview does not provide. UI functions run on the UI thread.
#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace ScoreTracker::Viewer::Platform {
namespace fs = std::filesystem;
std::optional<std::string> ChooseFolder(void* window, const std::string& title, const std::string& start);
void Reveal(const fs::path& path);
void OpenUrl(const std::string& url);
void BringToFront(void* window);
// Fills the usable screen area (not full screen); the minimum size still applies once restored.
void Maximize(void* window);
}
