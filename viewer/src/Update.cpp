// license:GPLv3+
#include "Update.h"
#include "GameRecord.h"
#include "Host.h"
#include "Http.h"
#include <array>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <vector>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <cstdlib>
#include <spawn.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
extern char** environ;
#endif

namespace ScoreTracker::Viewer {
namespace {
// Another address, with the same paths, for tests.
std::string Address(const std::string& github, const std::string& path) {
   const auto test = Environment("SCORETRACKER_UPDATES");
   return (test.empty() ? github : test) + path;
}
std::string Download(const std::string& url) {
   const auto response = HttpGet(url);
   if (response.status != 200 || response.body.empty()) throw std::runtime_error("GitHub answered with error " + std::to_string(response.status));
   return response.body;
}
std::array<int, 3> Numbers(const std::string& version) {
   static const std::regex format(R"(^(\d{1,6})\.(\d{1,6})\.(\d{1,6})$)");
   std::smatch match;
   if (!std::regex_match(version, match, format)) throw std::runtime_error("Unknown version " + version);
   return {std::stoi(match[1]), std::stoi(match[2]), std::stoi(match[3])};
}
fs::path Executable() {
#ifdef _WIN32
   std::wstring path(32768, L'\0');
   path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
   return path;
#elif defined(__APPLE__)
   uint32_t size = 0;
   _NSGetExecutablePath(nullptr, &size);
   std::string path(size, '\0');
   _NSGetExecutablePath(path.data(), &size);
   return path.c_str();
#else
   return fs::read_symlink("/proc/self/exe");
#endif
}
// The same places as in install.sh and install.ps1.
fs::path InstalledExecutable() {
#ifdef _WIN32
   return Utf8Path(Environment("LOCALAPPDATA")) / "Programs/ScoreTracker/ScoreTracker.exe";
#elif defined(__APPLE__)
   return HomeDirectory() / "Applications/ScoreTracker.app/Contents/MacOS/ScoreTracker";
#else
   return HomeDirectory() / ".local/opt/scoretracker-viewer/scoretracker-viewer";
#endif
}
bool VpxIsOpen() {
#ifdef _WIN32
   const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
   if (list == INVALID_HANDLE_VALUE) return false;
   PROCESSENTRY32W process {};
   process.dwSize = sizeof(process);
   bool open = false;
   for (BOOL more = Process32FirstW(list, &process); more && !open; more = Process32NextW(list, &process))
      open = _wcsnicmp(process.szExeFile, L"VPinballX", 9) == 0;
   CloseHandle(list);
   return open;
#else
   return std::system("pgrep -i '^vpinballx' >/dev/null 2>&1") == 0;
#endif
}
#ifdef _WIN32
void SetVariable(const wchar_t* name, const fs::path& value) { SetEnvironmentVariableW(name, value.c_str()); }
#endif
}

bool IsNewer(const std::string& version, const std::string& current) { return Numbers(version) > Numbers(current); }

std::string FindNewVersion(const std::string& current) {
   const auto release = nlohmann::json::parse(Download(Address("https://api.github.com/repos/herrMirto/vpx-scoretracker-plugin", "/releases/latest")));
   auto version = release.at("tag_name").get<std::string>();
   if (version.starts_with('v')) version.erase(0, 1);
   return IsNewer(version, current) ? version : "";
}

std::optional<fs::path> InstalledPrefs() {
   std::error_code error;
   if (!fs::equivalent(Executable(), InstalledExecutable(), error) || error) return std::nullopt;
   const auto ini = FindIni({});
   if (!ini || !fs::exists(ini->parent_path() / "plugins/scoretracker/plugin.cfg", error)) return std::nullopt;
   return ini->parent_path();
}

void StartUpdate(const fs::path& data, const std::string& version, const fs::path& prefs, bool reopen) {
   if (VpxIsOpen()) throw std::runtime_error("Close Visual Pinball X and try again.");
#ifdef _WIN32
   const std::string name = "install.ps1";
#else
   const std::string name = "install.sh";
#endif
   const auto installer = Download(Address("https://raw.githubusercontent.com/herrMirto/vpx-scoretracker-plugin", "/v" + version + "/" + name));
   const auto folder = data / "update";
   fs::create_directories(folder);
   const auto script = folder / name, log = folder / "update.log", failed = folder / "failed";
   {
      std::ofstream out(script, std::ios::binary | std::ios::trunc);
      out << installer;
      if (!out.flush()) throw std::runtime_error("Could not save the installer.");
   }
#ifdef _WIN32
   // The paths go through the environment, so they need no quoting.
   SetEnvironmentVariableW(L"ST_PID", std::to_wstring(GetCurrentProcessId()).c_str());
   SetVariable(L"ST_VERSION", Utf8Path(version));
   SetVariable(L"ST_SCRIPT", script);
   SetVariable(L"ST_PREFS", prefs);
   SetVariable(L"ST_LOG", log);
   SetVariable(L"ST_FAILED", failed);
   SetVariable(L"ST_VIEWER", reopen ? InstalledExecutable().make_preferred() : fs::path());
   SetEnvironmentVariableW(L"CI", L"1"); // No message at the end.
   std::wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
      L"Wait-Process -Id $env:ST_PID -Timeout 30 -ErrorAction SilentlyContinue; "
      L"try { & ([scriptblock]::Create([IO.File]::ReadAllText($env:ST_SCRIPT))) -Version $env:ST_VERSION -VpxPrefs $env:ST_PREFS *> $env:ST_LOG } "
      L"catch { $_ | Out-String | Add-Content -LiteralPath $env:ST_LOG -Encoding Unicode; New-Item -ItemType File -Force -Path $env:ST_FAILED | Out-Null }; "
      L"Remove-Item Env:CI; if ($env:ST_VIEWER) { Start-Process -FilePath $env:ST_VIEWER }\"";
   const auto powershell = Utf8Path(Environment("SystemRoot")) / "System32/WindowsPowerShell/v1.0/powershell.exe";
   STARTUPINFOW startup {};
   startup.cb = sizeof(startup);
   PROCESS_INFORMATION process {};
   // A working folder inside the Viewer's own would keep it from being replaced.
   if (!CreateProcessW(powershell.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &process))
      throw std::runtime_error("Could not start the installer.");
   CloseHandle(process.hThread);
   CloseHandle(process.hProcess);
#else
   static constexpr char run[] =
      "i=0; while kill -0 \"$1\" 2>/dev/null && [ $i -lt 150 ]; do sleep 0.2; i=$((i + 1)); done\n"
      "CI=1 bash \"$2\" --version \"$3\" --vpx-prefs \"$4\" >\"$5\" 2>&1 || : >\"$6\"\n"
#ifdef __APPLE__
      "[ -z \"$7\" ] || open \"${7%/Contents/MacOS/*}\"\n";
#else
      "[ -z \"$7\" ] || exec \"$7\"\n";
#endif
   std::vector<std::string> arguments {"sh", "-c", run, "sh", std::to_string(getpid()), PathUtf8(script), version, PathUtf8(prefs),
      PathUtf8(log), PathUtf8(failed), reopen ? PathUtf8(InstalledExecutable()) : ""};
   std::vector<char*> raw;
   for (auto& argument : arguments) raw.push_back(argument.data());
   raw.push_back(nullptr);
   posix_spawnattr_t attributes;
   posix_spawnattr_init(&attributes);
   posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID); // Survives this process.
   pid_t child = 0;
   const int result = posix_spawn(&child, "/bin/sh", nullptr, &attributes, raw.data(), environ);
   posix_spawnattr_destroy(&attributes);
   if (result) throw std::runtime_error("Could not start the installer.");
#endif
}

bool TakeUpdateFailure(const fs::path& data) {
   std::error_code error;
   return fs::remove(data / "update/failed", error);
}
}
