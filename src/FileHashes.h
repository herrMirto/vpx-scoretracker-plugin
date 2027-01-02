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
   const std::filesystem::path& ini, const std::vector<std::filesystem::path>& defaultRomFolders);
#ifdef _WIN32
// Where VPX looks when no PinMAME folder is configured: the ROM folders set in Visual PinMAME, or the one where it's installed.
std::vector<std::filesystem::path> VisualPinMameRomFolders();
#endif
}
