// license:GPLv3+
#include "OnlineSync.h"
#include "GameRecord.h"
#include "HistoryFile.h"
#include "HttpPost.h"
#include "../third-party/picosha2/picosha2.h"
#include <algorithm>
#include <cstdlib>
#include <random>
#include <stdexcept>

namespace ScoreTracker {
namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;
namespace {
constexpr size_t MaxGames = 50, MaxName = 24; // Limits of the website.
constexpr auto LockTimeout = std::chrono::seconds(10);

fs::path Variable(const char* name) {
#ifdef _WIN32
   const wchar_t* value = _wgetenv(std::wstring(name, name + std::char_traits<char>::length(name)).c_str());
#else
   const char* value = std::getenv(name);
#endif
   return value ? fs::path(value) : fs::path{};
}
bool IsKey(const std::string& key) { return key.size() == 64 && key.find_first_not_of("0123456789abcdef") == std::string::npos; }
std::string NewKey() {
   std::random_device random;
   std::string key;
   for (int i = 0; i < 64; ++i) key += "0123456789abcdef"[random() & 15];
   return key;
}
void Write(const fs::path& path, const OnlinePlayer& player) {
   AtomicWrite(path, Json{{"key", player.key}, {"name", player.name}, {"enabled", player.enabled}});
}
// Call with the folder locked, so the plugin and the Viewer never create two players.
OnlinePlayer Read(const fs::path& path) {
   if (fs::exists(path)) {
      const auto saved = ReadJsonFile(path);
      OnlinePlayer player {saved.at("key").get<std::string>(), saved.at("name").get<std::string>(), saved.at("enabled").get<bool>()};
      if (!IsKey(player.key)) throw std::runtime_error("Invalid player key");
      return player;
   }
   const OnlinePlayer player {NewKey(), {}, false};
   Write(path, player);
   return player;
}
fs::path PlayerFolder(const fs::path& data) {
   const auto folder = data / "online";
   fs::create_directories(folder);
   return folder;
}
struct PendingGame { fs::path history; std::string id; Json game; };
void FindPending(const fs::path& history, std::vector<PendingGame>& pending) {
   if (!fs::exists(history)) return;
   const auto document = ReadJsonFile(history);
   if (!document.is_object() || !document.contains("games") || !document["games"].is_array()) return;
   for (const auto& stored : document["games"]) {
      if (!stored.is_object() || stored.contains("synced") || stored.contains("sync_error")) continue;
      if (!stored.contains("id") || !stored["id"].is_string()) continue;
      Json game; // Only what the website needs.
      for (const char* key : {"id", "table", "rom", "vpx_hash", "rom_hash", "ended_at", "duration_ms", "scores"})
         game[key] = stored.contains(key) ? stored[key] : Json(nullptr);
      pending.push_back({history, stored["id"].get<std::string>(), std::move(game)});
   }
}
void Mark(const fs::path& history, const std::map<std::string, std::string>& results) {
   HistoryLock lock(history.parent_path(), LockTimeout);
   auto document = ReadJsonFile(history);
   for (auto& game : document.at("games")) {
      const auto found = game.is_object() && game.contains("id") && game["id"].is_string() ? results.find(game["id"].get<std::string>()) : results.end();
      if (found == results.end()) continue;
      if (found->second.empty()) game["synced"] = true;
      else game["sync_error"] = found->second;
   }
   AtomicWrite(history, document);
}
std::map<std::string, std::string> Send(const OnlinePlayer& player, const Json& games) {
   const auto response = HttpPost(SiteUrl() + "/api/v1/games", player.key, Json{{"player_name", player.name}, {"games", games}}.dump());
   if (response.status == 429) throw std::runtime_error("The website is busy; try again in a minute");
   if (response.status != 200) throw std::runtime_error("The website answered with error " + std::to_string(response.status));
   std::map<std::string, std::string> results;
   const auto answer = Json::parse(response.body);
   for (const auto& result : answer.at("results")) {
      if (!result.at("id").is_string()) continue;
      const auto status = result.at("status").get<std::string>();
      if (status == "saved" || status == "duplicate") results[result["id"].get<std::string>()] = "";
      else if (status == "rejected") results[result["id"].get<std::string>()] = result.at("reason").get<std::string>();
   }
   return results;
}
}

fs::path DataDirectory() {
#ifdef _WIN32
   const auto local = Variable("LOCALAPPDATA");
   return (local.empty() ? Variable("USERPROFILE") / "AppData" / "Local" : local) / "ScoreTracker";
#elif defined(__APPLE__)
   return Variable("HOME") / "Library/Application Support/ScoreTracker";
#else
   const auto xdg = Variable("XDG_DATA_HOME");
   return (xdg.empty() ? Variable("HOME") / ".local/share" : xdg) / "ScoreTracker";
#endif
}
std::string SiteUrl() {
   const auto test = Variable("SCORETRACKER_SITE"); // Another address, for development and tests.
   return test.empty() ? "https://vpinscoretracker.com" : PathUtf8(test);
}
OnlinePlayer LoadPlayer(const fs::path& data) {
   const auto folder = PlayerFolder(data);
   HistoryLock lock(folder, LockTimeout);
   return Read(folder / "player.json");
}
OnlinePlayer SavePlayer(const fs::path& data, bool enabled, const std::string& name) {
   const auto characters = std::count_if(name.begin(), name.end(), [](char c) { return (c & 0xC0) != 0x80; });
   if (size_t(characters) > MaxName) throw std::runtime_error("The name can have at most " + std::to_string(MaxName) + " characters");
   const auto folder = PlayerFolder(data);
   HistoryLock lock(folder, LockTimeout);
   auto player = Read(folder / "player.json");
   player.enabled = enabled;
   player.name = name;
   Write(folder / "player.json", player);
   return player;
}
std::string PlayerId(const std::string& key) {
   return picosha2::hash256_hex_string("vpx-scoretracker-player:" + key).substr(0, 16);
}
SyncResult SyncGames(const fs::path& data, const std::vector<fs::path>& histories, const std::atomic<bool>& stop, bool sendName) {
   SyncResult result;
   try {
      if (!LoadPlayer(data).enabled) return result;
      std::vector<PendingGame> pending;
      for (const auto& history : histories) {
         try { FindPending(history, pending); }
         catch (const std::exception& error) { result.error = error.what(); } // The other tables can still be sent.
      }
      for (size_t start = 0; start < pending.size() || (sendName && start == 0); start += MaxGames) {
         const auto player = LoadPlayer(data); // Sync may have been turned off meanwhile.
         if ((stop && start > 0) || !player.enabled) break;
         const size_t end = std::min(start + MaxGames, pending.size());
         Json games = Json::array();
         for (size_t i = start; i < end; ++i) games.push_back(pending[i].game);
         const auto answers = Send(player, games);
         std::map<fs::path, std::map<std::string, std::string>> byHistory;
         for (size_t i = start; i < end; ++i)
            if (const auto answer = answers.find(pending[i].id); answer != answers.end()) byHistory[pending[i].history].insert(*answer);
         for (const auto& [history, marks] : byHistory) {
            Mark(history, marks);
            result.games.insert(marks.begin(), marks.end());
         }
      }
   } catch (const std::exception& error) {
      result.error = error.what();
   }
   return result;
}
}
