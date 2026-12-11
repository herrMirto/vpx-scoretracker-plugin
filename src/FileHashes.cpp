// license:GPLv3+
#include "FileHashes.h"
#include "GameRecord.h"
#include "../third-party/picosha2/picosha2.h"

#include <array>
#include <fstream>

namespace ScoreTracker {
namespace fs = std::filesystem;
namespace {
std::string_view Trim(std::string_view text) {
   constexpr std::string_view whitespace = " \r\t";
   const auto start = text.find_first_not_of(whitespace);
   if (start == std::string_view::npos) return {};
   return text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

std::string LowerAscii(std::string_view name) {
   std::string key(name);
   for (char& c : key)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
   return key;
}

fs::path ConfiguredRomFolder(const fs::path& ini) {
   std::ifstream settings(ini, std::ios::binary);
   bool pinmame = false;
   for (std::string line; std::getline(settings, line);) {
      auto text = Trim(line);
      if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
      if (text.starts_with('[')) {
         const auto end = text.find(']');
         pinmame = end != std::string_view::npos && LowerAscii(Trim(text.substr(1, end - 1))) == "plugin.pinmame";
         continue;
      }
      if (!pinmame || text.empty() || text.starts_with(';') || text.starts_with('#')) continue;
      const auto equals = text.find('=');
      if (equals == std::string_view::npos || LowerAscii(Trim(text.substr(0, equals))) != "pinmamepath") continue;
      auto value = Trim(text.substr(equals + 1));
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
      if (!value.empty()) return Utf8Path(std::string(value)) / "roms";
   }
   return {};
}

struct ArchiveMatch {
   fs::path path;
   bool ambiguous = false;
};

ArchiveMatch FindArchive(const fs::path& folder, const std::string& file) {
   if (folder.empty()) return {};
   std::error_code error;
   fs::directory_iterator it(folder, error), end;
   ArchiveMatch match;
   for (; !error && it != end; it.increment(error)) {
      if (LowerAscii(PathUtf8(it->path().filename())) != file || !it->is_regular_file(error)) continue;
      if (!match.path.empty()) return {{}, true};
      match.path = it->path();
   }
   return error ? ArchiveMatch{} : match;
}
}

std::string Sha256File(const fs::path& path) {
   if (path.empty()) return {};
   std::error_code error;
   if (!fs::is_regular_file(path, error)) return {};
   const auto modified = fs::last_write_time(path, error);
   if (error) return {};
   const auto size = fs::file_size(path, error);
   if (error) return {};

   std::ifstream file(path, std::ios::binary);
   if (!file) return {};
   std::array<char, 65536> block{};
   uintmax_t read = 0;
   picosha2::hash256_one_by_one hasher;
   while (file.read(block.data(), block.size()) || file.gcount() != 0) {
      hasher.process(block.begin(), block.begin() + file.gcount());
      read += static_cast<uintmax_t>(file.gcount());
   }
   if (!file.eof() || file.bad() || read != size || fs::file_size(path, error) != size || error
      || fs::last_write_time(path, error) != modified || error) return {};
   hasher.finish();
   return picosha2::get_hash_hex_string(hasher);
}

fs::path FindRomArchive(const fs::path& table, std::string_view rom,
   const fs::path& ini, const fs::path& defaultRomFolder) {
   if (rom.empty() || rom.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string_view::npos)
      return {};

   const auto name = LowerAscii(rom) + ".zip";
   const auto besideTable = table.empty() ? fs::path{} : table.parent_path() / "pinmame" / "roms";
   auto match = FindArchive(besideTable, name);
   if (match.ambiguous || !match.path.empty()) return match.path;
   match = FindArchive(ConfiguredRomFolder(ini), name);
   if (match.ambiguous || !match.path.empty()) return match.path;
   return FindArchive(defaultRomFolder, name).path;
}
}
