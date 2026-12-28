// license:GPLv3+
// Discovery of host-owned VPX locations: installation, preferences and PinMAME maps.
#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace ScoreTracker::Viewer {
namespace fs = std::filesystem;
fs::path HomeDirectory();
std::string Environment(const char* name);
// Existing directory matching path, resolving each missing component case-insensitively.
std::optional<fs::path> FindDirectory(const fs::path& path);
std::optional<fs::path> ResolveVpx(const fs::path& path);
fs::path DetectVpx();
// The newest VPinballX.ini of the current user, else the one next to a legacy installation.
std::optional<fs::path> FindIni(const fs::path& vpx);
// Value of key in [section] of an INI file (case-insensitive names, surrounding quotes removed).
std::string IniValue(const fs::path& ini, const std::string& section, const std::string& key);
// First existing folder of VPX's [Frontend] TableFolders, empty when none is configured.
fs::path DetectTablesRoot(const fs::path& vpx);
fs::path ResolveMaps(const fs::path& tables, const std::string& source, const fs::path& vpx, const std::string& override = {});
}
