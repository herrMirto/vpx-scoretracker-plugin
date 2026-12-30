// license:GPLv3+
#include "OnlineSync.h"
#include "Competition.h"
#include "GameRecord.h"
#include "HistoryFile.h"
#include "Http.h"
#include "../third-party/picosha2/picosha2.h"
#include <algorithm>
#include <cstdlib>
#include <random>
#include <stdexcept>

namespace ScoreTracker {
namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;
namespace {
constexpr size_t MaxGames = 50; // Limit of the website.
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
   AtomicWrite(path, Json{{"key", player.key}, {"initials", player.initials}, {"username", player.username}, {"enabled", player.enabled},
      {"competition", player.competition}});
}
// Call with the folder locked, so the plugin and the Viewer never create two players.
OnlinePlayer Read(const fs::path& path) {
   if (fs::exists(path)) {
      const auto saved = ReadJsonFile(path);
      OnlinePlayer player {saved.at("key").get<std::string>(), saved.value("initials", ""), saved.value("username", ""), saved.at("enabled").get<bool>(),
         saved.value("competition", false)};
      if (!IsKey(player.key)) throw std::runtime_error("Invalid player key");
      return player;
   }
   const OnlinePlayer player {NewKey(), {}, {}, false, false};
   Write(path, player);
   return player;
}
fs::path PlayerFolder(const fs::path& data) {
   const auto folder = data / "online";
   fs::create_directories(folder);
   return folder;
}
struct PendingGame { fs::path history; std::string id; Json game; };
void FindPending(const fs::path& data, const fs::path& history, std::vector<PendingGame>& pending) {
   if (!fs::exists(history)) return;
   const auto document = ReadJsonFile(history);
   if (!document.is_object() || !document.contains("games") || !document["games"].is_array()) return;
   for (const auto& stored : document["games"]) {
      if (!stored.is_object() || stored.contains("synced") || stored.contains("sync_error")) continue;
      if (!stored.contains("id") || !stored["id"].is_string()) continue;
      Json game; // Only what the website needs.
      for (const char* key : {"id", "table", "rom", "vpx_hash", "rom_hash", "ended_at", "duration_ms", "scores"})
         game[key] = stored.contains(key) ? stored[key] : Json(nullptr);
      if (auto entry = CompetitionEntry(data, stored["id"].get<std::string>()); !entry.is_null()) game["competition"] = std::move(entry);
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
struct Answer { std::string username; std::map<std::string, std::string> games; std::map<std::string, Json> competitions; };
Answer Send(const OnlinePlayer& player, const Json& games) {
   const auto response = HttpPost(SiteUrl() + "/api/v1/games", player.key, Json{{"initials", player.initials}, {"games", games}}.dump());
   if (response.status == 429) throw std::runtime_error("The website is busy; try again in a minute");
   if (response.status != 200) throw std::runtime_error("The website answered with error " + std::to_string(response.status));
   const auto answer = Json::parse(response.body);
   Answer parsed {answer.at("username").get<std::string>(), {}, {}};
   auto& results = parsed.games;
   for (const auto& result : answer.at("results")) {
      if (!result.at("id").is_string()) continue;
      if (result.contains("competition")) parsed.competitions[result["id"].get<std::string>()] = result["competition"];
      const auto status = result.at("status").get<std::string>();
      if (status == "saved" || status == "duplicate") results[result["id"].get<std::string>()] = "";
      else if (status == "rejected") results[result["id"].get<std::string>()] = result.at("reason").get<std::string>();
   }
   return parsed;
}
void SaveUsername(const fs::path& data, const std::string& username) {
   const auto folder = PlayerFolder(data);
   HistoryLock lock(folder, LockTimeout);
   auto player = Read(folder / "player.json");
   player.username = username;
   Write(folder / "player.json", player);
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
OnlinePlayer SavePlayer(const fs::path& data, bool enabled, const std::string& initials, std::optional<bool> competition) {
   if (initials.size() > 3 || initials.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
      throw std::runtime_error("Use up to 3 letters or numbers as initials");
   const auto folder = PlayerFolder(data);
   HistoryLock lock(folder, LockTimeout);
   auto player = Read(folder / "player.json");
   player.enabled = enabled;
   player.initials = initials;
   if (competition) player.competition = *competition;
   Write(folder / "player.json", player);
   return player;
}
std::string PlayerId(const std::string& key) {
   return picosha2::hash256_hex_string("vpx-scoretracker-player:" + key).substr(0, 16);
}
SyncResult SyncGames(const fs::path& data, const std::vector<fs::path>& histories, const std::atomic<bool>& stop, bool sendPlayer) {
   SyncResult result;
   try {
      if (!LoadPlayer(data).enabled) return result;
      std::vector<PendingGame> pending;
      for (const auto& history : histories) {
         try { FindPending(data, history, pending); }
         catch (const std::exception& error) { result.error = error.what(); } // The other tables can still be sent.
      }
      for (size_t start = 0; start < pending.size() || (sendPlayer && start == 0); start += MaxGames) {
         const auto player = LoadPlayer(data); // Sync may have been turned off meanwhile.
         if ((stop && start > 0) || !player.enabled) break;
         const size_t end = std::min(start + MaxGames, pending.size());
         Json games = Json::array();
         for (size_t i = start; i < end; ++i) games.push_back(pending[i].game);
         const auto [username, answers, competitions] = Send(player, games);
         if (username != player.username) SaveUsername(data, username);
         std::map<fs::path, std::map<std::string, std::string>> byHistory;
         for (size_t i = start; i < end; ++i)
            if (const auto answer = answers.find(pending[i].id); answer != answers.end()) {
               byHistory[pending[i].history].insert(*answer);
               if (!pending[i].game.contains("competition")) continue;
               const auto found = competitions.find(pending[i].id);
               SaveCompetitionAnswer(data, pending[i].id, found == competitions.end() ? Json(nullptr) : found->second);
            }
         for (const auto& [history, marks] : byHistory) {
            Mark(history, marks);
            result.games.insert(marks.begin(), marks.end());
         }
      }
      if (const auto player = LoadPlayer(data); player.enabled) SendPhotos(data, player.key);
   } catch (const std::exception& error) {
      result.error = error.what();
   }
   return result;
}
}
