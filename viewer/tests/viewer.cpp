// license:GPLv3+
// Viewer core checks: history discovery, validation, stable-id removal under the OS lock and NVRAM decoding.
#include "GameRecord.h"
#include "HistoryFile.h"
#include "Host.h"
#include "Nvram.h"
#include "Competition.h"
#include "OnlineSync.h"
#include "Scores.h"
#include "Update.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <thread>
#include <httplib.h>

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

// A stand-in for the website, so the tests never send anything to the real one.
struct Website {
   httplib::Server http;
   std::thread thread;
   std::vector<Json> bodies;
   std::string key;
   int status = 200;
   std::function<void()> during;
   std::map<std::string, Json> verdicts; // Game id -> what the website says about the competition.
   std::vector<std::string> photos;
   int photoStatus = 200;
   Website() {
      http.Post("/api/v1/games", [this](const httplib::Request& request, httplib::Response& response) {
         key = request.get_header_value("Authorization");
         bodies.push_back(Json::parse(request.body));
         if (during) during();
         Json results = Json::array();
         for (const auto& game : bodies.back()["games"]) {
            const bool zero = game["scores"][0]["score"] == 0;
            results.push_back(zero ? Json{{"id", game["id"]}, {"status", "rejected"}, {"reason", "The score is zero."}}
               : Json{{"id", game["id"]}, {"status", "saved"}});
            if (const auto verdict = verdicts.find(game["id"]); verdict != verdicts.end()) results.back()["competition"] = verdict->second;
         }
         response.status = status;
         response.set_content(Json{{"player", "x"}, {"username", "SilverFlipper42"}, {"results", results}}.dump(), "application/json");
      });
      http.Get("/api/v1/competitions", [](const httplib::Request&, httplib::Response& response) {
         response.set_content(R"([{"id":3,"rom":"afm_113b","vpx_hash":null,"rom_zips":["afm_113b","afm_113"],"ends_at":"2027-01-06T00:00:00.000Z"},
            {"id":4,"rom":null,"vpx_hash":"abc","rom_zips":[],"ends_at":"2027-01-06T00:00:00.000Z"}])", "application/json");
      });
      http.Post(R"(/api/v1/games/([0-9a-f]+)/photo)", [this](const httplib::Request& request, httplib::Response& response) {
         CHECK(request.get_header_value("Content-Type") == "image/png" && request.get_header_value("Authorization").starts_with("Bearer "));
         photos.push_back(request.matches[1].str() + ":" + request.body);
         response.status = photoStatus;
         response.set_content("{}", "application/json");
      });
      const auto url = "http://127.0.0.1:" + std::to_string(http.bind_to_any_port("127.0.0.1"));
#ifdef _WIN32
      _putenv_s("SCORETRACKER_SITE", url.c_str());
#else
      setenv("SCORETRACKER_SITE", url.c_str(), 1);
#endif
      thread = std::thread([this] { http.listen_after_bind(); });
      http.wait_until_ready();
   }
   ~Website() { Stop(); }
   void Stop() { http.stop(); if (thread.joinable()) thread.join(); }
};

void Sync() {
   Temp t;
   Website site;
   const auto data = t.root / "data";
   const auto one = t.root / "One/scores.json", two = t.root / "Two/scores.json";
   Json first = Json::array();
   for (int i = 1; i <= 60; ++i) first.push_back(Game(i, {i}));
   Write(one, Json{{"games", first}}.dump());
   Write(two, Json{{"games", {Game(100, {0}), Game(101, {9007199254740993LL, 5})}}}.dump());
   const std::vector<fs::path> all {one, two, t.root / "Missing/scores.json"};
   std::atomic<bool> stop {false};

   // Off until the person turns it on, and the key never changes.
   const auto player = LoadPlayer(data);
   CHECK(!player.enabled && player.initials.empty() && player.username.empty() && player.key.size() == 64);
   const auto before = Read(one);
   CHECK(SyncGames(data, all, stop, true).games.empty());
   CHECK(site.bodies.empty() && Read(one) == before);
   CHECK(LoadPlayer(data).key == player.key);
   for (const char* wrong : {"ABCD", "an", "A B", "\xC3\x89"}) CHECK(Throws([&] { SavePlayer(data, true, wrong); }, "initials"));
   CHECK(SavePlayer(data, true, "").key == player.key);
   SavePlayer(data, true, "AN3");
   // The same id the website derives from this key.
   CHECK(PlayerId(std::string(64, 'a')) == "d369f272ef9e3d9a");

   // No answer: everything stays for the next time.
   site.status = 500;
   CHECK(SyncGames(data, all, stop).error.find("500") != std::string::npos);
   CHECK(Read(one) == before);
   site.status = 200;
   site.bodies.clear();

   auto result = SyncGames(data, all, stop);
   CHECK(result.error.empty() && result.games.size() == 62);
   CHECK(site.bodies.size() == 2 && site.bodies[0]["games"].size() == 50 && site.bodies[0]["initials"] == "AN3");
   const auto known = LoadPlayer(data); // The website chose the username; the rest stays.
   CHECK(known.username == "SilverFlipper42" && known.initials == "AN3" && known.enabled && known.key == player.key);
   CHECK(site.key == "Bearer " + player.key);
   CHECK(!site.bodies[0]["games"][0].contains("started_at"));
   CHECK(Read(two).find("9007199254740993") != std::string::npos);
   const auto snapshot = ScanScores(t.root);
   CHECK(snapshot["warnings"].empty() && snapshot["games"].size() == 62);
   int synced = 0;
   for (const auto& game : snapshot["games"]) {
      if (game["synced"] == true) ++synced;
      else CHECK(game["syncError"] == "The score is zero.");
   }
   CHECK(synced == 61);
   const auto marked = Json::parse(Read(two));
   for (const auto& game : marked["games"]) CHECK(ValidGameJson([&] {
      auto exact = game; // The plugin must accept its own file with the marks.
      exact["started_at"] = "2026-11-18T10:00:00.000Z"; exact["ended_at"] = "2026-11-18T10:01:00.000Z";
      return exact;
   }()));

   // Nothing is sent twice; new initials still go out.
   site.bodies.clear();
   CHECK(SyncGames(data, all, stop).games.empty() && site.bodies.empty());
   SyncGames(data, all, stop, true);
   CHECK(site.bodies.size() == 1 && site.bodies[0]["games"].empty());

   // A game removed, and another saved, while the request is on its way.
   Write(one, Json{{"games", {Game(1, {1}), Game(2, {2})}}}.dump());
   site.during = [&] { Write(one, Json{{"games", {Game(2, {2}), Game(3, {3})}}}.dump()); };
   SyncGames(data, {one}, stop);
   site.during = {};
   const auto games = Json::parse(Read(one))["games"];
   CHECK(games.size() == 2 && games[0]["synced"] == true && !games[1].contains("synced"));

   // Turning it off in the Viewer stops a sync that is already running in VPX.
   Write(one, Json{{"games", first}}.dump());
   site.bodies.clear();
   site.during = [&] { SavePlayer(data, false, "AN3"); };
   CHECK(SyncGames(data, {one}, stop).games.size() == 50);
   CHECK(site.bodies.size() == 1);
   site.during = {};
   SavePlayer(data, true, "AN3");
   stop = true;
   site.bodies.clear();
   Write(one, Json{{"games", first}}.dump());
   CHECK(SyncGames(data, {one}, stop).games.size() == 50 && site.bodies.size() == 1); // Only the first request.
   stop = false;
   site.Stop();
   CHECK(SyncGames(data, {one}, stop).error == "No connection");
}

void Competitions() {
   Temp t;
   Website site;
   const auto data = t.root / "data", history = t.root / "scores.json";
   std::atomic<bool> stop {false};
   const auto sync = [&] { return SyncGames(data, {history}, stop).error; };
   const auto id = [](int game) { return Game(game)["id"].get<std::string>(); };
   const auto photo = [&](int game) { return CompetitionFile(data, id(game), ".png"); };

   // It needs both switches, and saving the initials keeps it.
   SavePlayer(data, true, "AN3");
   CHECK(ActiveCompetitions(data).empty());
   SavePlayer(data, false, "AN3", true);
   CHECK(ActiveCompetitions(data).empty());
   CHECK(SavePlayer(data, true, "AN3").competition);
   auto active = ActiveCompetitions(data);
   CHECK(active.size() == 2 && active[0].rom == "afm_113b" && active[0].romZips.size() == 2 && active[1].rom.empty() && active[1].vpxHash == "abc");

   // 1 counts, 2 doesn't, 3 had no competition after all, 4 is a normal game.
   Write(history, Json{{"games", {Game(1, {10}), Game(2, {20}), Game(3, {30}), Game(4, {40})}}}.dump());
   for (int game : {1, 2, 3}) { SaveCompetitionEntry(data, id(game), {"066b8fec"}); Write(photo(game), std::string("png\0", 4) + char('0' + game)); }
   site.verdicts = {{id(1), {{"id", 3}, {"counted", true}}}, {id(2), {{"id", 3}, {"counted", false}, {"reason", "Use the table."}}}};
   site.status = 500;
   CHECK(!sync().empty() && site.photos.empty() && fs::exists(photo(2)) && CompetitionAnswers(data).empty());
   site.status = 200; site.photoStatus = 503; site.bodies.clear();
   CHECK(sync().find("503") != std::string::npos);
   const auto& sent = site.bodies.at(0)["games"];
   CHECK(sent[0]["competition"]["rom_codes"][0] == "066b8fec" && !sent[3].contains("competition"));
   const auto answers = CompetitionAnswers(data);
   CHECK(answers.size() == 2 && answers[id(1)]["counted"] == true && answers[id(2)]["reason"] == "Use the table.");
   CHECK(fs::exists(photo(1)));

   // The photo is tried again without sending the games again, and only the one that counts is sent.
   site.photoStatus = 200; site.photos.clear(); site.bodies.clear();
   CHECK(sync().empty() && site.bodies.empty());
   CHECK(site.photos == std::vector<std::string>{id(1) + ":" + std::string("png\0001", 5)});
   for (int game : {1, 2, 3}) CHECK(!fs::exists(photo(game)));
   // One that comes too late isn't tried forever.
   Write(photo(1), "png"); site.photoStatus = 404;
   CHECK(sync().empty() && !fs::exists(photo(1)));

   ForgetCompetitionGame(data, id(2));
   CHECK(CompetitionAnswers(data).size() == 1);
   Write(CompetitionFile(data, id(1), ".json"), "damaged");
   CHECK(CompetitionAnswers(data).empty() && CompetitionEntry(data, id(1)).is_null());
   site.Stop();
   CHECK(ActiveCompetitions(data).size() == 2); // The last known list.
   fs::remove(data / "online" / "competitions.json");
   CHECK(Throws([&] { ActiveCompetitions(data); }, "No connection"));
}
}

int main(int argc, char** argv) {
   if (argc < 2) { std::fprintf(stderr, "usage: viewer-tests <tests/fixtures/scores.json>\n"); return 2; }
   try {
      Scan(argv[1]);
      Remove();
      Malformed();
      Nvram();
      Sync();
      Competitions();
      CHECK(IsNewer("1.0.10", "1.0.9") && IsNewer("2.0.0", "1.9.9") && !IsNewer("1.0.0", "1.0.0") && !IsNewer("1.0.0", "1.0.1"));
      CHECK(Throws([] { IsNewer("1.0", "1.0.0"); }) && Throws([] { IsNewer("1.0.1; rm", "1.0.0"); }));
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
