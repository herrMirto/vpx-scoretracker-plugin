// license:GPLv3+
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace ScoreTracker {
std::string Sha256File(const std::filesystem::path& path);
std::filesystem::path FindRomArchive(const std::filesystem::path& table, std::string_view rom,
   const std::filesystem::path& ini, const std::filesystem::path& defaultRomFolder);
}
