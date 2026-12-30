// license:GPLv3+
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ScoreTracker {
std::string Sha256File(const std::filesystem::path& path);
// The CRC-32 codes of the files in a ZIP, from its index. Empty when it can't be read.
std::vector<std::string> ZipCodes(const std::filesystem::path& path);
std::filesystem::path FindRomArchive(const std::filesystem::path& table, std::string_view rom,
   const std::filesystem::path& ini, const std::filesystem::path& defaultRomFolder);
}
