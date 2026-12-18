// license:GPLv3+
#include "ScoresFileWriter.h"
#include "HistoryFile.h"
#include "common.h"
#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace ScoreTracker {
namespace {
using Json = nlohmann::ordered_json;
namespace fs = std::filesystem;
void NormalizeStoredGame(Json& game) {
   if (!game.is_object()) return;
   // Preserve older scripted results whose ROM was never recorded.
   if (!game.contains("rom") && game.value("source", Json{}) == "table_script") game["rom"] = nullptr;
   game.erase("source");
   game.erase("evidence");
}
Json ReadStoredGame(const fs::path& path) {
   auto game = ReadJsonFile(path);
   NormalizeStoredGame(game);
   return game;
}
Json ReadHistory(const fs::path& path, StorageReport* report = nullptr) {
   if (!fs::exists(path)) return {{"games", Json::array()}};
   Json document = ReadJsonFile(path);
   if (!document.is_object() || !document.contains("games") || !document["games"].is_array()
      || (document.contains("schema_version")
         ? document.size() != 2 || !document["schema_version"].is_number_integer() || document["schema_version"] != 1
         : document.size() != 1))
      throw std::runtime_error("Unsupported or malformed history; original preserved");
   auto& games = document["games"];
   // Distinguish experimental records from current files that share their root shape.
   const bool experimental = !document.contains("schema_version") && !games.empty()
      && std::all_of(games.begin(), games.end(), [](const Json& game) {
         return game.is_object() && !game.contains("id") && !game.contains("started_at") && !game.contains("ended_at");
      });
   if (experimental) {
      if (report) {
         const auto backup = path.parent_path() / ("scores.legacy-" + NewGameId() + ".json");
         fs::rename(path, backup);
         report->archivedHistory = backup;
         SyncDirectory(path.parent_path());
         LOGI("Experimental history preserved at %s", PathUtf8(backup).c_str());
      }
      return {{"games", Json::array()}};
   }
   std::set<std::string> ids;
   for (auto& game : games) {
      NormalizeStoredGame(game);
      if (!ValidGameJson(game) || !ids.insert(game["id"].template get<std::string>()).second)
         throw std::runtime_error("Invalid or duplicate game in history; original preserved");
   }
   document.erase("schema_version");
   return document;
}
bool Insert(Json& history, const Json& game) {
   for (const auto& existing : history["games"]) {
      if (existing["id"] != game["id"]) continue;
      if (nlohmann::json(existing) != nlohmann::json(game)) throw std::runtime_error("Conflicting completed-game id");
      return false;
   }
   history["games"].push_back(game);
   return true;
}
void Drain(const fs::path& directory, Json& history, StorageReport& report, const std::string& requestedId = {}) {
   const auto pending = directory / ".scoretracker-pending";
   if (!fs::exists(pending)) return;
   for (const auto& file : fs::directory_iterator(pending)) {
      if (file.path().extension() != ".json") continue;
      const auto game = ReadStoredGame(file.path());
      if (!ValidGameJson(game) || file.path().stem() != game["id"].get<std::string>())
         throw std::runtime_error("Invalid pending game; original preserved");
      // Rewrite even on duplicate: establish durability before discarding the journal.
      const bool inserted = Insert(history, game);
      AtomicWrite(directory / "scores.json", history);
      if (inserted) ++report.savedGames;
      if (game["id"] == requestedId) report.requestedGameSaved = true;
      fs::remove(file.path());
      SyncDirectory(pending);
   }
}
}
bool ScoresFileWriter::AppendCompletedGame(const CompletedGameRecord& record, StorageReport* output) {
   StorageReport local;
   StorageReport& report = output ? *output : local;
   report = {};
   try {
      if (record.tablePath.empty() || record.startedUnixMs < 0 || record.endedUnixMs < 0 || record.durationMs < 0)
         throw std::runtime_error("Missing table or invalid completed-game timestamps");
      const auto game = GameJson(record);
      if (!ValidGameJson(game)) throw std::runtime_error("Invalid completed game");
      const fs::path directory = record.outputPath.empty() ? Utf8Path(record.tablePath).parent_path() : Utf8Path(record.outputPath);
      if (directory.empty()) throw std::runtime_error("Unknown output directory");
      fs::create_directories(directory);
      HistoryLock lock(directory);
      // Journal the result before inspecting history: malformed histories must not
      // prevent recovery of newly completed games after the user repairs the file.
      const auto pending = directory / ".scoretracker-pending";
      fs::create_directories(pending);
      SyncDirectory(directory);
      const auto entry = pending / (record.id + ".json");
      if (fs::exists(entry)) {
         if (nlohmann::json(ReadStoredGame(entry)) != nlohmann::json(game)) throw std::runtime_error("Conflicting pending id");
      } else AtomicWrite(entry, game);
      Json history = ReadHistory(directory / "scores.json", &report);
      Drain(directory, history, report, record.id);
      return true;
   } catch (const std::exception& e) {
      report.error = e.what();
      LOGE("Completed-game write failed for table %s (output %s): %s", record.tablePath.c_str(), record.outputPath.c_str(), e.what());
      return false;
   }
}
bool ScoresFileWriter::RetryPending(const fs::path& directory, StorageReport* output) {
   StorageReport local;
   StorageReport& report = output ? *output : local;
   report = {};
   try {
      if (directory.empty() || !fs::exists(directory)) return true;
      const auto pending = directory / ".scoretracker-pending";
      if (!fs::exists(pending)) return true;
      bool hasPendingGames = false;
      for (const auto& file : fs::directory_iterator(pending))
         if (file.path().extension() == ".json") { hasPendingGames = true; break; }
      if (!hasPendingGames) return true;
      HistoryLock lock(directory);
      auto history = ReadHistory(directory / "scores.json", &report);
      Drain(directory, history, report);
      return true;
   } catch (const std::exception& e) {
      report.error = e.what();
      LOGE("Pending games could not be recovered from %s: %s", PathUtf8(directory).c_str(), e.what());
      return false;
   }
}
bool ScoresFileWriter::CheckHistory(const fs::path& directory, StorageReport* output) {
   StorageReport local;
   StorageReport& report = output ? *output : local;
   report = {};
   try {
      if (!directory.empty()) ReadHistory(directory / "scores.json");
      return true;
   } catch (const std::exception& e) {
      report.error = e.what();
      LOGE("History is not writable in its current format at %s: %s", PathUtf8(directory / "scores.json").c_str(), e.what());
      return false;
   }
}
}
