// license:GPLv3+
// Native services the webview does not provide. UI functions run on the UI thread.
#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace ScoreTracker::Viewer::Platform {
namespace fs = std::filesystem;
// Local-data directory, shared with settings saved by earlier Viewer versions.
fs::path DataDirectory();
std::optional<std::string> ChooseFolder(void* window, const std::string& title, const std::string& start);
void Reveal(const fs::path& path);
void BringToFront(void* window);
// Fills the usable screen area (not full screen); the minimum size still applies once restored.
void Maximize(void* window);
}
