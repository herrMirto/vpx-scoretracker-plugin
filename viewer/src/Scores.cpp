// license:GPLv3+
#include "Scores.h"
#include "FileHashes.h"
#include "GameRecord.h"
#include "HistoryFile.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>
#include <regex>
#include <set>
#include <vector>

namespace ScoreTracker::Viewer {
namespace {
bool IsLowerHex32(const std::string& text) {
   return text.size() == 32 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}
std::string Lower(std::string text) {
   for (char& c : text) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
   return text;
}
bool IsVpx(const fs::path& name) { return Lower(PathUtf8(name.extension())) == ".vpx"; }
std::string Relative(const fs::path& root, const fs::path& path) { return PathUtf8(path.lexically_relative(root).make_preferred()); }
// Integers that fit a signed 64-bit value, as written by the plugin.
std::optional<int64_t> Int64(const Json& value) {
   if (value.is_number_unsigned()) {
      const auto number = value.get<uint64_t>();
      if (number > uint64_t(std::numeric_limits<int64_t>::max())) return std::nullopt;
      return int64_t(number);
   }
   if (value.is_number_integer()) return value.get<int64_t>();
   return std::nullopt;
}
bool ValidDate(const std::string& text) {
   static const std::regex shape(R"(^(\d{4})-(\d\d)-(\d\d)T.*(?:Z|[+-]\d\d:\d\d)$)");
   std::smatch match;
   if (!std::regex_match(text, match, shape)) return false;
   const std::chrono::year_month_day date {std::chrono::year(std::stoi(match[1])),
      std::chrono::month(unsigned(std::stoi(match[2]))), std::chrono::day(unsigned(std::stoi(match[3])))};
   return date.ok();
}
// Accepts the current format and normalizes records of earlier plugin versions.
Json ReadHistory(const fs::path& path) {
   Json document = ReadJsonFile(path);
   const bool versioned = document.is_object() && document.contains("schema_version")
      && Int64(document["schema_version"]) == 1;
   if (!document.is_object() || !document.contains("games") || !document["games"].is_array() || document.size() != (versioned ? 2u : 1u))
      throw std::runtime_error("Unsupported or malformed score history");
   for (auto& game : document["games"]) {
      if (!game.is_object()) throw std::runtime_error("Invalid game record");
      const Json source = game.value("source", Json{});
      game.erase("source");
      game.erase("evidence");
      if (!game.contains("rom") && source == "table_script") game["rom"] = nullptr;
   }
   document.erase("schema_version");
   return document;
}
Json Records(const Json& document, const std::string& source) {
   std::set<std::string> ids;
   Json records = Json::array();
   size_t index = 0;
   for (const auto& game : document["games"]) {
      const auto text = [&](const char* key) { return game.contains(key) && game[key].is_string(); };
      if (!text("id") || !IsLowerHex32(game["id"].get<std::string>()) || !ids.insert(game["id"].get<std::string>()).second)
         throw std::runtime_error("Invalid or duplicate game id");
      if (!text("table") || game["table"].get<std::string>().empty() || game["table"].get<std::string>().find_first_of("/\\") != std::string::npos)
         throw std::runtime_error("Invalid table filename");
      if (!game.contains("rom") || (!game["rom"].is_null() && (!game["rom"].is_string() || game["rom"].get<std::string>().empty())))
         throw std::runtime_error("Invalid ROM identifier");
      const auto& scores = game.value("scores", Json{});
      if (!scores.is_array() || scores.empty() || scores.size() > 8) throw std::runtime_error("Invalid player scores");
      Json points = Json::array();
      for (size_t i = 0; i < scores.size(); ++i) {
         const auto& s = scores[i];
         const auto player = s.is_object() && s.contains("player") ? Int64(s["player"]) : std::nullopt;
         const auto score = s.is_object() && s.contains("score") ? Int64(s["score"]) : std::nullopt;
         if (player != int64_t(i + 1) || !score || *score < 0) throw std::runtime_error("Invalid player scores");
         points.push_back(*score);
      }
      const auto duration = game.contains("duration_ms") ? Int64(game["duration_ms"]) : std::nullopt;
      if (!duration || *duration < 0 || !text("ended_at") || !ValidDate(game["ended_at"].get<std::string>()))
         throw std::runtime_error("Invalid game date or duration");
      const auto table = Utf8Path(game["table"].get<std::string>());
      records.push_back({{"scoreId", game["id"]}, {"date", game["ended_at"]},
         {"rom", game["rom"].is_null() ? Json("") : game["rom"]}, {"scores", points},
         {"gameDuration", *duration / 1000}, {"gameState", nullptr}, {"table", PathUtf8(table.stem())},
         {"source", source}, {"sourceIndex", index++}, {"vpxFileName", game["table"]}, {"vpxFileHash", nullptr},
         {"synced", game.value("synced", Json{}) == true}, {"syncError", text("sync_error") ? game["sync_error"] : Json(nullptr)}});
   }
   return records;
}
void Sort(Json& snapshot) {
   auto& games = snapshot["games"];
   std::stable_sort(games.begin(), games.end(), [](const Json& a, const Json& b) {
      const auto& da = a["date"].get_ref<const std::string&>(), &db = b["date"].get_ref<const std::string&>();
      if (da != db) return da > db;
      const auto& sa = a["source"].get_ref<const std::string&>(), &sb = b["source"].get_ref<const std::string&>();
      if (sa != sb) return sa < sb;
      return a["sourceIndex"].get<int64_t>() < b["sourceIndex"].get<int64_t>();
   });
   auto& warnings = snapshot["warnings"];
   std::stable_sort(warnings.begin(), warnings.end(), [](const Json& a, const Json& b) {
      return a["source"].get_ref<const std::string&>() < b["source"].get_ref<const std::string&>();
   });
}
std::string ErrorText(const std::exception& error) { return std::string("Error: ") + error.what(); }
}

std::string IsoTimestampNow() {
   const auto now = std::chrono::system_clock::now();
   const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
   const std::time_t seconds = std::time_t(ms / 1000);
   std::tm tm{};
#ifdef _WIN32
   gmtime_s(&tm, &seconds);
#else
   gmtime_r(&seconds, &tm);
#endif
   char text[32];
   std::snprintf(text, sizeof(text), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
      tm.tm_hour, tm.tm_min, tm.tm_sec, int(ms % 1000));
   return text;
}

bool IsWithin(const fs::path& root, const fs::path& path) {
   const auto name = path.lexically_relative(root);
   if (name.empty() && path != root) return false;
   if (name.is_absolute()) return false;
   const auto first = name.begin();
   return first == name.end() || *first != "..";
}

fs::path ResolveSource(const fs::path& tables, const std::string& source) {
   const auto root = fs::canonical(tables);
   std::error_code error;
   const auto path = fs::canonical(root / Utf8Path(source), error);
   if (error || !IsWithin(root, path) || path.filename() != "scores.json" || !fs::is_regular_file(path))
      throw std::runtime_error("Score source must be a scores.json file inside the tables folder");
   return path;
}

Json HistoryRecords(const fs::path& path, const std::string& source) { return Records(ReadHistory(path), source); }

Json ScanScores(const fs::path& tables, const std::function<void(const Json&)>& progress, const std::atomic<bool>* cancelled) {
   const auto root = fs::canonical(tables);
   if (!fs::is_directory(root)) throw std::runtime_error("Tables folder does not exist or is not a directory");
   Json snapshot = {{"generatedAt", IsoTimestampNow()}, {"tablesRoot", PathUtf8(root)}, {"sourcesScanned", 0},
      {"vpxFilesFound", 0}, {"games", Json::array()}, {"warnings", Json::array()}};
   int64_t sources = 0, vpxFiles = 0;
   auto last = std::chrono::steady_clock::time_point{};
   const auto update = [&](bool force) {
      if (cancelled && *cancelled) throw Cancelled();
      if (!progress || (!force && std::chrono::steady_clock::now() - last < std::chrono::milliseconds(500))) return;
      last = std::chrono::steady_clock::now();
      snapshot["sourcesScanned"] = sources; snapshot["vpxFilesFound"] = vpxFiles;
      Sort(snapshot); progress(snapshot);
   };
   const auto warn = [&](const fs::path& path, const std::string& message) {
      snapshot["warnings"].push_back({{"source", Relative(root, path)}, {"message", message}});
   };
   update(true);
   std::vector<fs::path> directories {root};
   while (!directories.empty()) {
      std::vector<fs::path> next;
      for (const auto& directory : directories) {
         update(false);
         try {
            std::vector<fs::directory_entry> entries;
            for (const auto& entry : fs::directory_iterator(directory)) entries.push_back(entry);
            // Symlinks are neither followed nor read, so shortcuts never duplicate histories.
            const auto file = [](const fs::directory_entry& e) { return e.is_regular_file() && !e.is_symlink(); };
            const auto folder = [](const fs::directory_entry& e) { return e.is_directory() && !e.is_symlink(); };
            const bool isTable = std::any_of(entries.begin(), entries.end(), [&](const auto& e) {
               return file(e) && (e.path().filename() == "scores.json" || IsVpx(e.path().filename()));
            });
            for (const auto& entry : entries) {
               if (cancelled && *cancelled) throw Cancelled();
               // Table folders hold media and resources, not more tables.
               if (folder(entry) && !isTable) next.push_back(entry.path());
               if (!file(entry)) continue;
               if (IsVpx(entry.path().filename())) ++vpxFiles;
               if (entry.path().filename() != "scores.json") continue;
               ++sources;
               const auto source = Relative(root, entry.path());
               try {
                  for (auto& record : HistoryRecords(entry.path(), source)) snapshot["games"].push_back(std::move(record));
               } catch (const std::exception& error) { warn(entry.path(), ErrorText(error)); }
            }
         } catch (const Cancelled&) {
            throw;
         } catch (const fs::filesystem_error& error) {
            if (error.code() != std::errc::no_such_file_or_directory || directory == root) warn(directory, ErrorText(error));
         }
      }
      directories = std::move(next);
   }
   snapshot["sourcesScanned"] = sources; snapshot["vpxFilesFound"] = vpxFiles;
   Sort(snapshot);
   return snapshot;
}

std::optional<std::string> HashVpx(const fs::path& tables, const std::string& source) {
   const auto directory = ResolveSource(tables, source).parent_path();
   std::vector<std::string> candidates;
   for (const auto& entry : fs::directory_iterator(directory))
      if (entry.is_regular_file() && IsVpx(entry.path().filename())) candidates.push_back(PathUtf8(entry.path().filename()));
   std::sort(candidates.begin(), candidates.end());
   std::string name;
   if (candidates.size() == 1) name = candidates.front();
   else for (const auto& candidate : candidates)
      if (Lower(PathUtf8(Utf8Path(candidate).stem())) == Lower(PathUtf8(directory.filename()))) { name = candidate; break; }
   if (name.empty()) return std::nullopt;
   const auto root = fs::canonical(tables);
   const auto path = fs::canonical(directory / Utf8Path(name));
   if (!IsWithin(root, path)) throw std::runtime_error("VPX file is outside the tables folder");
   auto hash = Sha256File(path);
   if (hash.empty()) throw std::runtime_error("Cannot read " + PathUtf8(path));
   return hash;
}

void RemoveGame(const fs::path& tables, const std::string& source, const std::string& id) {
   if (!IsLowerHex32(id)) throw std::runtime_error("Refresh history before removing a game");
   const auto path = ResolveSource(tables, source);
   HistoryLock lock(path.parent_path(), std::chrono::seconds(10));
   Json document = ReadHistory(path);
   Records(document, source); // Refuse unsupported or malformed histories before any write.
   auto& games = document["games"];
   const auto found = std::find_if(games.begin(), games.end(), [&](const Json& game) { return game["id"] == id; });
   if (found == games.end()) throw std::runtime_error("The history changed; refresh and try again");
   games.erase(found);
   AtomicWrite(path, document);
}
}
