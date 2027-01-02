// license:GPLv3+
#include "FileHashes.h"
#include "GameRecord.h"
#include "../third-party/picosha2/picosha2.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

#ifdef _WIN32
std::wstring RegistryText(HKEY root, const wchar_t* key, const wchar_t* name, DWORD view = 0) {
   std::wstring value(4096, L'\0');
   DWORD size = DWORD(value.size() * sizeof(wchar_t));
   if (RegGetValueW(root, key, name, RRF_RT_REG_SZ | view, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
   value.resize(wcslen(value.c_str()));
   return value;
}
#endif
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

std::vector<std::string> ZipCodes(const fs::path& path) {
   constexpr size_t EndSize = 22, EntrySize = 46, MaxComment = 65535, MaxIndex = 1 << 20;
   std::error_code error;
   const auto size = path.empty() ? 0 : fs::file_size(path, error);
   std::ifstream file(path, std::ios::binary);
   if (error || !file || size < EndSize) return {};
   const auto read = [&](uint64_t at, size_t count) {
      std::string bytes(count, '\0');
      file.seekg(std::streamoff(at));
      return file.read(bytes.data(), std::streamsize(count)) ? bytes : std::string{};
   };
   const auto number = [](const std::string& bytes, size_t at, int count) {
      uint32_t value = 0;
      for (int i = count; i-- > 0;) value = value << 8 | uint8_t(bytes[at + size_t(i)]);
      return value;
   };
   const auto tail = read(size - std::min<uint64_t>(size, EndSize + MaxComment), size_t(std::min<uint64_t>(size, EndSize + MaxComment)));
   const auto end = tail.rfind(std::string("PK\x05\x06", 4));
   if (end == std::string::npos || end + EndSize > tail.size()) return {};
   const size_t indexSize = number(tail, end + 12, 4), indexStart = number(tail, end + 16, 4);
   if (indexSize > MaxIndex || indexStart + uint64_t(indexSize) > size) return {};
   const auto index = read(indexStart, indexSize);
   std::vector<std::string> codes;
   for (size_t at = 0; at + EntrySize <= index.size() && number(index, at, 4) == 0x02014b50;
        at += EntrySize + number(index, at + 28, 2) + number(index, at + 30, 2) + number(index, at + 32, 2)) {
      if (!number(index, at + 24, 4)) continue; // Folders and empty files.
      std::string code;
      for (int shift = 28; shift >= 0; shift -= 4) code += "0123456789abcdef"[number(index, at + 16, 4) >> shift & 15];
      codes.push_back(std::move(code));
   }
   return codes;
}

fs::path FindRomArchive(const fs::path& table, std::string_view rom,
   const fs::path& ini, const std::vector<fs::path>& defaultRomFolders) {
   if (rom.empty() || rom.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string_view::npos)
      return {};

   const auto name = LowerAscii(rom) + ".zip";
   const auto besideTable = table.empty() ? fs::path{} : table.parent_path() / "pinmame" / "roms";
   auto match = FindArchive(besideTable, name);
   if (match.ambiguous || !match.path.empty()) return match.path;
   match = FindArchive(ConfiguredRomFolder(ini), name);
   if (match.ambiguous || !match.path.empty()) return match.path;
   for (const auto& folder : defaultRomFolders) {
      match = FindArchive(folder, name);
      if (match.ambiguous || !match.path.empty()) return match.path;
   }
   return {};
}

#ifdef _WIN32
std::vector<fs::path> VisualPinMameRomFolders() {
   std::vector<fs::path> folders;
   // Several folders can be given, separated by ';'.
   const auto configured = RegistryText(HKEY_CURRENT_USER, L"Software\\Freeware\\Visual PinMame\\globals", L"rompath");
   for (size_t start = 0; start < configured.size();) {
      const auto end = std::min(configured.find(L';', start), configured.size());
      if (end > start) folders.emplace_back(configured.substr(start, end - start));
      start = end + 1;
   }
   if (!folders.empty()) return folders;
   for (const DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
      const fs::path library = RegistryText(HKEY_CLASSES_ROOT, L"CLSID\\{F389C8B7-144F-4C63-A2E3-246D168F9D39}\\InprocServer32", nullptr, view);
      std::error_code error;
      if (!library.empty() && fs::is_regular_file(library, error)) return {library.parent_path() / "roms"};
   }
   return {};
}
#endif
}
