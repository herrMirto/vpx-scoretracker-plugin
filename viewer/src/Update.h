// license:GPLv3+
// Finds a newer release on GitHub and installs it with that release's own installer.
#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace ScoreTracker::Viewer {
namespace fs = std::filesystem;
// The latest published version when it is newer than this one, else empty.
std::string FindNewVersion(const std::string& current);
bool IsNewer(const std::string& version, const std::string& current);
// The VPX preferences folder, when this Viewer is inside the plugin installed there.
std::optional<fs::path> InstalledPrefs();
// Starts the installer, which waits for this process to end. The caller must quit right after.
void StartUpdate(const fs::path& data, const std::string& version, const fs::path& prefs, bool reopen);
// Whether the last update failed; the answer is given only once.
bool TakeUpdateFailure(const fs::path& data);
}
