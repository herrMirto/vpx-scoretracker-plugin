// license:GPLv3+
#include "Host.h"
#include "GameRecord.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace ScoreTracker::Viewer {
namespace {
std::string Lower(std::string text) {
   for (char& c : text) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
   return text;
}
std::string_view Trim(std::string_view text) {
   constexpr std::string_view whitespace = " \t\r\n";
   const auto start = text.find_first_not_of(whitespace);
   if (start == std::string_view::npos) return {};
   return text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}
bool IsDirectory(const fs::path& path) { std::error_code e; return fs::is_directory(path, e); }
bool IsFile(const fs::path& path) { std::error_code e; return fs::is_regular_file(path, e); }
std::vector<fs::path> Entries(const fs::path& path) {
   std::vector<fs::path> result;
   std::error_code error;
   for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) result.push_back(it->path());
   std::sort(result.begin(), result.end());
   return result;
}
std::string Name(const fs::path& path) { return PathUtf8(path.filename()); }
std::string StripQuotes(std::string_view value) {
   value = Trim(value);
   if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
   return std::string(value);
}
}

std::string Environment(const char* name) {
#ifdef _WIN32
   std::wstring wide(name, name + std::char_traits<char>::length(name));
   const DWORD size = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
   if (size == 0) return {};
   std::wstring value(size, L'\0');
   value.resize(GetEnvironmentVariableW(wide.c_str(), value.data(), size));
   return PathUtf8(fs::path(value));
#else
   const char* value = std::getenv(name);
   return value ? value : "";
#endif
}

fs::path HomeDirectory() {
#ifdef _WIN32
   return Utf8Path(Environment("USERPROFILE"));
#else
   return Utf8Path(Environment("HOME"));
#endif
}

std::optional<fs::path> FindDirectory(const fs::path& path) {
   if (IsDirectory(path)) return path;
   const auto parent = path.parent_path();
   if (parent == path || parent.empty()) return std::nullopt;
   const auto resolved = FindDirectory(parent);
   if (!resolved) return std::nullopt;
   const auto wanted = Lower(Name(path));
   for (const auto& child : Entries(*resolved))
      if (Lower(Name(child)) == wanted && IsDirectory(child)) return child;
   return std::nullopt;
}

std::optional<fs::path> ResolveVpx(const fs::path& path) {
   if (path.empty()) return std::nullopt;
#ifdef __APPLE__
   static const std::regex app(R"(^vpinballx.*\.app$)", std::regex::icase);
   const auto isApp = [&](const fs::path& p) { return std::regex_match(Name(p), app) && IsDirectory(p / "Contents/Resources"); };
   if (isApp(path)) return path;
   auto candidates = Entries(path);
   for (const char* sub : {"build", "build/Release"})
      for (const auto& entry : Entries(path / sub)) candidates.push_back(entry);
   std::sort(candidates.begin(), candidates.end());
   for (const auto& candidate : candidates) if (isApp(candidate)) return candidate;
#else
   std::vector<fs::path> candidates {path};
   for (const char* sub : {"bin", "build", "build/bin", "build/Release", "build/Release/bin"}) candidates.push_back(path / sub);
   for (const auto& entry : Entries(path)) candidates.push_back(entry);
   std::sort(candidates.begin(), candidates.end());
   for (const auto& candidate : candidates) {
      for (const auto& file : Entries(candidate)) {
         if (!Lower(Name(file)).starts_with("vpinballx") || !IsFile(file)) continue;
#ifdef _WIN32
         if (Lower(PathUtf8(file.extension())) == ".exe") return candidate;
#else
         struct stat info{};
         if (stat(file.c_str(), &info) == 0 && (info.st_mode & 0111)) return candidate;
#endif
      }
   }
#endif
   return std::nullopt;
}

fs::path DetectVpx() {
   const auto home = HomeDirectory();
   std::vector<fs::path> roots;
#ifdef __APPLE__
   roots = {"/Applications", home / "Applications"};
#elif defined(_WIN32)
   for (const char* variable : {"ProgramFiles", "ProgramFiles(x86)"}) {
      const auto base = Utf8Path(Environment(variable));
      if (base.empty()) continue;
      roots.push_back(base / "VPinball"); roots.push_back(base / "Visual Pinball");
   }
   for (const auto& extra : {fs::path("C:\\Visual Pinball"), home / "Visual Pinball", home / "Documents/Visual Pinball"}) roots.push_back(extra);
#else
   roots = {"/opt/vpinball", "/usr/local/share/vpinball", home / ".local/share/VPinballX"};
#endif
   roots.push_back(home / "vpinball");
   roots.push_back(home / "VPinballX");
   for (const auto& root : roots) if (auto found = ResolveVpx(root)) return *found;
   return {};
}

std::optional<fs::path> FindIni(const fs::path& vpx) {
   const auto home = HomeDirectory();
#ifdef __APPLE__
   const auto base = home / "Library/Application Support";
#elif defined(_WIN32)
   const auto appData = Environment("APPDATA");
   const auto base = appData.empty() ? home : Utf8Path(appData);
#else
   const auto xdg = Environment("XDG_DATA_HOME");
   const auto base = xdg.empty() ? home / ".local/share" : Utf8Path(xdg);
#endif
   static const std::regex version(R"(^(\d+)\.(\d+)$)");
   std::vector<std::pair<std::pair<int, int>, fs::path>> versions;
   for (const auto& entry : Entries(base / "VPinballX")) {
      std::smatch match;
      const auto name = Name(entry);
      if (std::regex_match(name, match, version)) versions.push_back({{std::stoi(match[1]), std::stoi(match[2])}, entry});
   }
   std::sort(versions.begin(), versions.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
   for (const auto& [_, path] : versions) if (IsFile(path / "VPinballX.ini")) return path / "VPinballX.ini";
   if (!vpx.empty() && IsFile(vpx / "VPinballX.ini")) return vpx / "VPinballX.ini";
   return std::nullopt;
}

std::string IniValue(const fs::path& ini, const std::string& section, const std::string& key) {
   std::ifstream in(ini, std::ios::binary);
   const auto wantedSection = Lower(section), wantedKey = Lower(key);
   bool inside = false;
   for (std::string line; std::getline(in, line);) {
      auto text = Trim(line);
      if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
      if (text.starts_with('[')) {
         const auto end = text.find(']');
         inside = end != std::string_view::npos && Lower(std::string(Trim(text.substr(1, end - 1)))) == wantedSection;
         continue;
      }
      if (!inside || text.empty() || text.starts_with(';') || text.starts_with('#')) continue;
      const auto equals = text.find('=');
      if (equals != std::string_view::npos && Lower(std::string(Trim(text.substr(0, equals)))) == wantedKey)
         return StripQuotes(text.substr(equals + 1));
   }
   return {};
}

fs::path DetectTablesRoot(const fs::path& vpx) {
   const auto ini = FindIni(vpx);
   if (!ini) return {};
   const auto folders = IniValue(*ini, "Frontend", "TableFolders");
   size_t start = 0;
   while (start <= folders.size()) {
      const auto end = std::min(folders.find(';', start), folders.size());
      const auto folder = StripQuotes(std::string_view(folders).substr(start, end - start));
      std::error_code error;
      if (!folder.empty() && IsDirectory(Utf8Path(folder))) return fs::canonical(Utf8Path(folder), error);
      start = end + 1;
   }
   return {};
}

fs::path ResolveMaps(const fs::path& tables, const std::string& source, const fs::path& vpx, const std::string& override) {
   if (!std::string(Trim(override)).empty()) return Utf8Path(override);
   const auto table = (tables / Utf8Path(source)).parent_path();
   if (auto local = FindDirectory(table / "pinmame/memmaps")) return *local;
   const auto installation = ResolveVpx(vpx.empty() ? DetectVpx() : vpx);
   if (installation) {
      if (const auto ini = FindIni(*installation)) {
         const auto configured = IniValue(*ini, "Plugin.PinMAME", "PinMAMEPath");
         if (!configured.empty())
            if (auto maps = FindDirectory(Utf8Path(configured) / "memmaps")) return *maps;
      }
#ifdef __APPLE__
      const fs::path plugins = "Contents/PlugIns";
#else
      const fs::path plugins = "plugins";
#endif
      if (auto maps = FindDirectory(*installation / plugins / "pinmame/memmaps")) return *maps;
   }
   throw std::runtime_error("PinMAME maps unavailable. Select your Visual Pinball installation in Folders.");
}
}
