// license:GPLv3+
// Viewer core checks: history discovery, validation, stable-id removal under the OS lock and NVRAM decoding.
#include "GameRecord.h"
#include "HistoryFile.h"
#include "Host.h"
#include "Nvram.h"
#include "Scores.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <thread>

using namespace ScoreTracker;
using namespace ScoreTracker::Viewer;
namespace {
int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)
template <typename F> bool Throws(F&& f, const std::string& text = {}) {
   try { f(); } catch (const std::exception& e) { return text.empty() || std::string(e.what()).find(text) != std::string::npos; }
   return false;
}
void Write(const fs::path& path, const std::string& text) { fs::create_directories(path.parent_path()); std::ofstream(path, std::ios::binary) << text; }
std::string Read(const fs::path& path) {
   std::ifstream in(path, std::ios::binary);
   return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
Json Game(int id, std::vector<int64_t> scores = {0, 123456}) {
   char text[33]; std::snprintf(text, sizeof(text), "%032x", id);
   Json points = Json::array();
   for (size_t i = 0; i < scores.size(); ++i) points.push_back({{"player", i + 1}, {"score", scores[i]}});
   return {{"id", text}, {"table", "AFM.vpx"}, {"rom", "afm_113b"}, {"started_at", "2026-11-18T10:00:00Z"},
      {"ended_at", "2026-11-18T10:01:00Z"}, {"duration_ms", 60000}, {"scores", points}};
}
struct Temp {
   fs::path root;
   Temp() {
      root = fs::temp_directory_path() / ("scoretracker-viewer-" + NewGameId());
      fs::create_directories(root);
      root = fs::canonical(root);
   }
   ~Temp() { std::error_code e; fs::remove_all(root, e); }
};

void Scan(const fs::path& example) {
   Temp t;
   Write(t.root / "AFM/scores.json", Json{{"games", {Game(1)}}}.dump());
   Write(t.root / "AFM/AFM.vpx", "table");
   Write(t.root / "AFM/resources/scores.json", Json{{"games", {Game(2)}}}.dump());
   Write(t.root / "Broken/scores.json", "{");
   Write(t.root / "Empty/scores.backup.json", "{}");
#ifndef _WIN32
   fs::create_directory_symlink(t.root / "AFM", t.root / "Shortcut");
#endif
   auto snapshot = ScanScores(t.root);
   CHECK(snapshot["games"].size() == 1);
   CHECK(snapshot["sourcesScanned"] == 2);
   CHECK(snapshot["vpxFilesFound"] == 1);
   CHECK(snapshot["warnings"].size() == 1);
   CHECK(snapshot["games"][0]["scores"] == Json({0, 123456}));
   CHECK(snapshot["games"][0]["gameDuration"] == 60);
   CHECK(snapshot["games"][0]["table"] == "AFM");
   Write(t.root / "AFM/scores.json", Read(example));
   CHECK(ScanScores(t.root / "AFM")["warnings"].empty());
   CHECK(HashVpx(t.root, "AFM/scores.json").value_or("").size() == 64);
   std::atomic<bool> cancelled {false};
   CHECK(Throws([&] { ScanScores(t.root, [&](const Json&) { cancelled = true; }, &cancelled); }, "aborted"));
}

void Remove() {
   Temp t;
   const auto path = t.root / "scores.json";
   Json first = Game(1), second = Game(2, {0, 9223372036854775807LL});
   first["source"] = "pinmame"; second["source"] = "pinmame";
   const std::string text = Json{{"schema_version", 1}, {"games", {first, second}}}.dump();
   Write(path, text);
   char missing[33]; std::snprintf(missing, sizeof(missing), "%032x", 99);
   CHECK(Throws([&] { RemoveGame(t.root, "scores.json", missing); }, "history changed"));
   CHECK(Read(path) == text);
   CHECK(Throws([&] { RemoveGame(t.root, "../settings.json", first["id"]); }));
   std::atomic<bool> deleted {false};
   std::future<void> removal;
   {
      HistoryLock lock(t.root);
      removal = std::async(std::launch::async, [&] { RemoveGame(t.root, "scores.json", second["id"]); deleted = true; });
      std::this_thread::sleep_for(std::chrono::milliseconds(75));
      CHECK(!deleted);
      CHECK(Read(path) == text);
   }
   removal.get();
   CHECK(deleted);
   const auto result = Json::parse(Read(path));
   CHECK(result.size() == 1 && result.contains("games"));
   CHECK(result["games"].size() == 1);
   CHECK(!result["games"][0].contains("source"));
   // Removing the other record keeps the maximum signed 64-bit score exact.
   Write(path, Json{{"games", {Game(1), Game(2, {0, 9223372036854775807LL})}}}.dump());
   RemoveGame(t.root, "scores.json", Game(1)["id"]);
   CHECK(Read(path).find("9223372036854775807") != std::string::npos);
}

void Malformed() {
   Temp t;
   const auto path = t.root / "scores.json";
   Json noRom = Game(1); noRom.erase("rom");
   Json badPlayer = Game(1); badPlayer["scores"] = Json::array({{{"player", 2}, {"score", 10}}});
   for (const auto& history : {Json{{"schema_version", 2}, {"games", {Game(1)}}}, Json{{"games", {Game(1), Game(1)}}},
           Json{{"games", {noRom}}}, Json{{"games", {badPlayer}}}}) {
      const auto text = history.dump();
      Write(path, text);
      CHECK(ScanScores(t.root)["warnings"].size() == 1);
      CHECK(Throws([&] { RemoveGame(t.root, "scores.json", Game(1)["id"]); }));
      CHECK(Read(path) == text);
   }
}

void Nvram() {
   Temp t;
   const auto maps = t.root / "Tables/AFM/pinmame/MemMaps";
   Write(maps / "index.json", R"({"afm_113b":"afm.json"})");
   Write(maps / "platforms/wpc.json", R"({"endian":"big","memory_layout":[{"type":"ram","address":0,"size":16},{"type":"nvram","address":"0x1800","size":8}]})");
   Write(maps / "afm.json", R"({"_metadata":{"platform":"wpc"},"high_scores":[
      {"label":"Grand Champion","short_label":"GC","initials":{"start":"0x1800","length":3,"encoding":"ch"},"score":{"start":"0x1803","length":3,"encoding":"bcd"}},
      {"label":"Empty","initials":{"start":"0x1806","length":2,"encoding":"ch"},"score":{"start":"0x1806","length":2,"encoding":"bcd"}}]})");
   Write(t.root / "Tables/AFM/scores.json", Json{{"games", {Game(1)}}}.dump());
   Write(t.root / "Tables/AFM/nvram/afm_113b.nv", std::string("ABC\x12\x34\x56\0\0", 8));
   const auto document = LoadNvram(t.root / "Tables", "AFM/scores.json", "afm_113b", {});
   CHECK(document["rom"] == "afm_113b");
   CHECK(document["highScores"].size() == 1);
   CHECK(document["highScores"][0]["initials"] == "ABC");
   CHECK(document["highScores"][0]["score"] == 123456);
   CHECK(document["highScores"][0]["shortLabel"] == "GC");
   CHECK(Throws([&] { LoadNvram(t.root / "Tables", "AFM/scores.json", "../x", {}); }, "Invalid ROM"));
   CHECK(Throws([&] { LoadNvram(t.root / "Tables", "../outside/scores.json", "afm_113b", {}); }));
   CHECK(LoadNvram(t.root / "Tables", "AFM/scores.json", "afm_113b", {}).dump() == document.dump());
   CHECK(FindDirectory(t.root / "Tables/AFM/pinmame/memmaps").has_value());
}
}

int main(int argc, char** argv) {
   if (argc < 2) { std::fprintf(stderr, "usage: viewer-tests <examples/completed-game.json>\n"); return 2; }
   try {
      Scan(argv[1]);
      Remove();
      Malformed();
      Nvram();
      // Optional: representative upstream pinball-memory-maps must load.
      if (const char* maps = std::getenv("SCORETRACKER_MAPS_ROOT"); maps && *maps)
         for (const char* rom : {"taf_l7", "afm_113", "fh_l9", "t2_l8", "acd_170"}) LoadMap(Utf8Path(maps), rom);
   } catch (const std::exception& error) {
      std::fprintf(stderr, "Unexpected exception: %s\n", error.what());
      return 1;
   }
   if (failures) return 1;
   std::printf("Viewer core checks passed\n");
   return 0;
}
