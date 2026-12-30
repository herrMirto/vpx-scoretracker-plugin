// Assertions remain active in Release: calls in this test exercise production behavior.
#ifdef NDEBUG
#undef NDEBUG
#endif
// license:GPLv3+
#include "FileHashes.h"
#include "GameRecord.h"
#include "NotificationOverlay.h"
#include "ScoresFileWriter.h"
#include "ScriptRecorder.h"
#include "PinMameCapture.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <set>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace ScoreTracker { void LPILog(const char*, int, unsigned, const char*, ...) {} }
using namespace ScoreTracker;
namespace fs = std::filesystem;
static CompletedGameRecord Game(const fs::path& directory) {
   CompletedGameRecord g;
   g.id = NewGameId(); g.tablePath = PathUtf8(directory / Utf8Path("Café Table.vpx"));
   g.rom = "test";
   g.startedUnixMs = 1700000000000; g.endedUnixMs = 1700000000001; g.durationMs = 1;
   g.scores = {0, 9007199254740993LL};
   return g;
}
static nlohmann::json Read(const fs::path& p) { std::ifstream f(p); return nlohmann::json::parse(f); }
static void Write(const fs::path& p, const std::string& text) { std::ofstream(p) << text; }
static void PlayfieldTitles() {
   assert(IsPlayfieldTitle("Visual Pinball Player"));
   assert(IsPlayfieldTitle("Attack from Mars (Bally 1995) - Visual Pinball") && IsPlayfieldTitle("Table* - Visual Pinball"));
   assert(!IsPlayfieldTitle("Visual Pinball Backglass") && !IsPlayfieldTitle("Visual Pinball Score View") && !IsPlayfieldTitle(""));
}
static void Lifecycle() {
   NativeGameState s; s.readable = true; s.players = 1; s.scores = {99, 0}; s.ballsPerGame = 3;
   PinMameCapture capture;
   const auto observe = [&](int64_t time) { return capture.Observe(s, time, time, "afm_113b", "/tmp/AFM.vpx", ""); };
   s.player = s.ball = 1;
   assert(!observe(1)); // Attaching to an existing game cannot arm.
   s.player = s.ball = 0; assert(!observe(2)); // WPC idle may have game_over=0.
   s.player = s.ball = 1; s.gamesStarted = 10; assert(!observe(3));
   s.changedDuringRead = true; assert(!observe(4) && capture.Active()); s.changedDuringRead = false;
   s.gameOver = true; assert(!observe(4)); // Pulse on an earlier ball is not a completed game.
   s.gameOver = false; s.ball = 2; assert(!observe(5));
   s.ball = 3; assert(!observe(6)); s.scores[0] = 123;
   s.gameOver = true; s.ignoreScores = true; assert(!observe(7));
   assert(!observe(999999)); // Time never resolves ignore_scores.
   s.ignoreScores = false; s.scores[0] = 234;
   auto game = observe(1000000);
   assert(game && game->scores == std::vector<int64_t>{234} && game->endedUnixMs == 7);
   assert(game->durationMs == 4 && game->rom == "afm_113b");
   assert(!observe(1000001)); // Exactly once.
   s.gameOver = false; s.ball = s.player = 1; s.gamesStarted = 11; assert(!observe(1000002));
   s.ball = 3; assert(!observe(1000003));
   s.ball = 1; s.gamesStarted = 12; assert(!observe(1000004)); // Restart is not a result.
   s.gameOver = true; assert(!observe(1000005));
   capture.Reset(); s.player = s.ball = 0; s.gameOver = false; assert(!observe(2000000));
   s.player = s.ball = 1; s.players = 2; assert(!observe(2000001));
   s.ball = 3; assert(!observe(2000002)); s.gameOver = true; assert(!observe(2000003)); // Last participant has not played.
   s.gameOver = false; s.player = 2; assert(!observe(2000004));
   s.gameOver = true; s.scores = {0, 42}; game = observe(2000005);
   assert(game && game->scores == std::vector<int64_t>({0,42}));
   s.gameOver = false; s.player = s.ball = 1; assert(!observe(3000000));
   capture.Reset(); s.gameOver = true; assert(!observe(3000001)); // Source loss/close never saves.
   // Data East, Sega and Stern Whitestar games clear the player count together with the game over flag.
   for (const bool machineReset : {false, true}) {
      capture.Reset(); s.scores = {70, 5}; s.players = s.player = s.ball = 0; s.gameOver = true; assert(!observe(4000000));
      s.gameOver = false; s.players = s.player = s.ball = 1; s.scores = {0, 0}; assert(!observe(4000001));
      s.ball = 3; s.scores = {500, 0}; assert(!observe(4000002));
      s.gameOver = true; s.players = s.player = s.ball = 0; s.scores = {machineReset ? 0 : 700, 0};
      game = observe(4000003);
      assert(machineReset ? !game && !capture.Active() : game && game->scores == std::vector<int64_t>{700});
   }
   // Big Bang Bar counts one ball more, and goes through the players, before the game over flag.
   for (const bool lastBallPlayed : {true, false}) {
      capture.Reset(); s.scores = {0, 0}; s.players = 0; s.player = s.ball = 1; s.gameOver = true; assert(!observe(5000000));
      s.gameOver = false; s.players = 2; s.ballsPerGame = 0; assert(!observe(5000001));
      s.ballsPerGame = 3; assert(!observe(5000001) && capture.Active()); // Set just after the start.
      s.ball = 3; s.player = lastBallPlayed ? 2 : 1; s.scores = {30, 40}; assert(!observe(5000002));
      s.ball = 4; s.player = 1; assert(!observe(5000003) && capture.Active() == lastBallPlayed);
      s.player = 2; assert(!observe(5000004));
      s.gameOver = true; s.players = 0; s.player = 1; game = observe(5000005);
      assert(lastBallPlayed ? game && game->scores == std::vector<int64_t>({30, 40}) : !game);
   }
   capture.Reset(); s.readable = false; assert(!observe(3000002));
}
static int64_t readerValues[] = {1,1,1,1,3,0};
static bool mutateDuringScore = false;
static void ReadValue(void* context, void* result) {
   *static_cast<int64_t*>(result) = *static_cast<int64_t*>(context);
   if (context == &readerValues[5] && mutateDuringScore) readerValues[0] = 0;
}
static void NativeReads() {
   std::vector<StateDef> defs;
   const char* names[] = {"Game Over", "Players", "Current Player", "Ball", "Ball Count", "Player 1"};
   const char* paths[] = {"game_state\\game_over\\Game Over", "game_state\\player_count\\Players",
      "game_state\\current_player\\Current Player", "game_state\\current_ball\\Ball", "game_state\\ball_count\\Ball Count", "game_state\\scores\\Player 1"};
   for (unsigned i=0;i<6;++i) defs.push_back({names[i],paths[i],i,CTLPI_STATE_FORMAT_INT64,0,&readerValues[i],ReadValue,nullptr});
   StateSrcId source{};source.id.endpointId=42;source.nStates=unsigned(defs.size());source.stateDefs=defs.data();
   auto state=ReadNativeGameState({source},42);assert(state.readable&&state.scores==std::vector<int64_t>{0});
   mutateDuringScore=true;state=ReadNativeGameState({source},42);assert(!state.readable&&state.changedDuringRead);mutateDuringScore=false;
   assert(!ReadNativeGameState({source},41).readable); // Never mix two controllers.
   defs[5].dataFormat=CTLPI_STATE_FORMAT_FLOAT;assert(!ReadNativeGameState({source},42).readable);
   defs[5].dataFormat=CTLPI_STATE_FORMAT_INT64;readerValues[5]=-1;assert(!ReadNativeGameState({source},42).readable);readerValues[5]=0;
   defs.push_back(defs.back());source.stateDefs=defs.data();source.nStates=unsigned(defs.size());
   assert(!ReadNativeGameState({source},42).readable); // Duplicate labels are ambiguous.
   const auto fixture=Read(fs::path(__FILE__).parent_path()/"fixtures/afm-startup.json");
   assert(!fixture["samples"].empty());
   PinMameCapture capture;
   for(const auto& sample:fixture["samples"]){
      std::vector<std::string> labels,pathsCopy;std::vector<int64_t> values;
      for(const auto& field:sample["fields"]){
         pathsCopy.push_back(field["path"]);labels.push_back(pathsCopy.back().substr(pathsCopy.back().find_last_of('\\')+1));
         values.push_back(field["value"]);
      }
      defs.clear();for(unsigned i=0;i<values.size();++i)defs.push_back({labels[i].c_str(),pathsCopy[i].c_str(),i,CTLPI_STATE_FORMAT_INT64,0,&values[i],ReadValue,nullptr});
      source.nStates=unsigned(defs.size());source.stateDefs=defs.data();
      state=ReadNativeGameState({source},42);
      assert(!capture.Observe(state,sample["frame"],sample["frame"],"afm_113b","/tmp/AFM.vpx",""));
   }
}
static void Storage(const fs::path& root) {
   auto game = Game(root);
   StorageReport report;
   assert(ScoresFileWriter::AppendCompletedGame(game, &report) && report.savedGames == 1 && report.requestedGameSaved && report.error.empty());
   assert(ScoresFileWriter::AppendCompletedGame(game, &report) && report.savedGames == 0 && report.requestedGameSaved && report.error.empty());
   const auto legacy = root / "legacy"; fs::create_directory(legacy);
   Write(legacy / "scores.json", "{\"games\":[]}");
   assert(ScoresFileWriter::RetryPending(legacy, &report) && report.savedGames == 0 && report.error.empty());
   fs::create_directory(legacy / ".scoretracker-pending");
   assert(ScoresFileWriter::RetryPending(legacy, &report) && report.error.empty());
   assert(ScoresFileWriter::CheckHistory(legacy, &report) && report.error.empty());
   assert(Read(legacy / "scores.json") == nlohmann::json::parse("{\"games\":[]}"));
   auto legacyGame = Game(legacy);
   assert(ScoresFileWriter::AppendCompletedGame(legacyGame, &report) && report.savedGames == 1);
   assert(report.archivedHistory.empty());
   assert(Read(legacy / "scores.json")["games"].size() == 1);
   auto doc = Read(root / "scores.json");
   assert(doc.size() == 1 && doc["games"].size() == 1);
   assert(doc["games"][0]["table"] == "Café Table.vpx");
   assert(doc["games"][0]["scores"][0]["score"] == 0);
   assert(doc["games"][0]["scores"][1]["score"] == 9007199254740993LL);
   assert(!doc["games"][0].contains("evidence") && !doc["games"][0].contains("source"));
   assert(doc["games"][0]["rom"] == "test");
   auto withoutRom = Game(root); withoutRom.rom.clear();
   const auto original = GameJson(withoutRom);
   assert(ValidGameJson(original) && original["rom"].is_null() && !original.contains("rom_hash"));
   assert(!doc["games"][0].contains("signature") && !doc["games"][0].contains("shared_game"));
   // Removing a descriptive property must not block histories/journals written
   // by the immediately preceding build, or change any recorded score/id.
   const auto retired = root / "retired-metadata"; fs::create_directory(retired);
   auto previous = Game(retired);
   auto previousJson = GameJson(previous); previousJson["evidence"] = "retired metadata"; previousJson["source"] = "pinmame";
   Write(retired / "scores.json", nlohmann::json({{"schema_version",1},{"games",{previousJson}}}).dump());
   assert(ScoresFileWriter::AppendCompletedGame(previous, &report) && report.savedGames == 0);
   assert(Read(retired / "scores.json")["games"][0] == GameJson(previous));
   auto next = Game(retired); auto oldJournal = GameJson(next); oldJournal["evidence"] = "retired metadata"; oldJournal["source"] = "pinmame";
   Write(retired / ".scoretracker-pending" / (next.id + ".json"), oldJournal.dump());
   assert(ScoresFileWriter::AppendCompletedGame(next, &report) && report.savedGames == 1);
   const auto cleaned = Read(retired / "scores.json");
   assert(cleaned.size() == 1 && cleaned["games"].size() == 2);
   for (const auto& saved : cleaned["games"]) assert(!saved.contains("evidence") && !saved.contains("source"));
   const auto romless = root / "legacy-romless"; fs::create_directory(romless);
   auto oldScript = GameJson(Game(romless));
   oldScript.erase("rom"); oldScript.erase("rom_hash"); oldScript.erase("vpx_hash"); oldScript["source"] = "table_script";
   Write(romless / "scores.json", nlohmann::json({{"schema_version", 1}, {"games", {oldScript}}}).dump());
   assert(ScoresFileWriter::AppendCompletedGame(Game(romless)));
   assert(ScoresFileWriter::AppendCompletedGame(Game(romless)));
   const auto romlessHistory = Read(romless / "scores.json");
   assert(romlessHistory["games"].size() == 3);
   assert(romlessHistory["games"][0]["rom"].is_null() && !romlessHistory["games"][0].contains("source"));
   assert(romlessHistory["games"][0]["scores"] == oldScript["scores"]);
   auto conflict = game; conflict.scores[0] = 99;
   assert(!ScoresFileWriter::AppendCompletedGame(conflict));
   assert(Read(root / "scores.json") == doc);
   // Isolate the conflict journal: writer must preserve it rather than erase user data.
   const auto malformed = root / "malformed"; fs::create_directory(malformed);
   for (const std::string original : {"{", "[]", "{\"schema_version\":1,\"games\":{}}", "{\"schema_version\":2,\"games\":[]}", "{\"schema_version\":1,\"games\":[],\"games\":[]}"}) {
      Write(malformed / "scores.json", original);
      auto pending = Game(malformed);
      assert(!ScoresFileWriter::AppendCompletedGame(pending));
      std::ifstream f(malformed / "scores.json");
      assert(std::string(std::istreambuf_iterator<char>(f), {}) == original);
      assert(fs::exists(malformed / ".scoretracker-pending" / (pending.id + ".json")));
   }
   Write(malformed / "scores.json", "{\"schema_version\":1,\"games\":[]}");
   assert(ScoresFileWriter::RetryPending(malformed, &report) && report.savedGames == 5);
   assert(Read(malformed / "scores.json")["games"].size() == 5);
   assert(ScoresFileWriter::RetryPending(malformed));
   assert(Read(malformed / "scores.json")["games"].size() == 5);
   auto deletion = root / "deletion"; fs::create_directory(deletion);
   auto first = Game(deletion); auto second = Game(deletion);
   assert(ScoresFileWriter::AppendCompletedGame(first));
   assert(ScoresFileWriter::AppendCompletedGame(second));
   auto history = Read(deletion / "scores.json"); history["games"].erase(1);
   Write(deletion / "scores.json", history.dump());
   auto third = Game(deletion); assert(ScoresFileWriter::AppendCompletedGame(third));
   assert(first.id != second.id && second.id != third.id && first.id != third.id);
}
static void Script(const fs::path& root) {
   ScriptRecorder::Enabled = true; ++ScriptRecorder::Generation;
   int calls = 0; CompletedGameRecord captured;
   std::string rom;
   ScriptRecorder recorder((root / "Original.vpx").string(), "", ScriptRecorder::Generation,
      [&] { return rom; }, [&](const CompletedGameRecord& g) { captured = g; return ++calls > 1; });
   assert(!recorder.CompleteGame()); assert(recorder.BeginGame(1));
   assert(!recorder.BeginGame(1)); assert(recorder.SetPlayerCount(2));
   assert(!recorder.SetPlayerScore(1, "1.5"));
   assert(!recorder.SetPlayerScore(1, "9223372036854775808"));
   assert(!recorder.SetPlayerScore(1, "-1"));
   assert(recorder.SetPlayerScore(1, "0")); assert(!recorder.CompleteGame());
   assert(recorder.SetPlayerScore(2, "9007199254740993"));
   assert(!recorder.CompleteGame()); const auto id = captured.id; const auto ended = captured.endedUnixMs;
   assert(!recorder.SetPlayerScore(2, "7")); // Freeze on completion, including failed storage.
   assert(recorder.CompleteGame()); assert(captured.id == id && captured.endedUnixMs == ended);
   assert(calls == 2 && captured.rom.empty() && !recorder.CompleteGame());
   rom = "test"; assert(recorder.BeginGame(1)); ++ScriptRecorder::Generation;
   assert(!recorder.SetPlayerScore(1, "123") && !recorder.CompleteGame());
   assert(calls == 2);
}
static void Hashes(const fs::path& root) {
   const auto table = root / "test.vpx";
   Write(table, "abc");
   constexpr std::string_view abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
   assert(Sha256File(table) == abc);
   assert(Sha256File(root / "missing.vpx").empty());
   const auto ini = root / "VPinballX.ini";
   const auto configured = root / "custom";
   const auto fallback = root / "home-roms";
   const auto local = root / "pinmame" / "roms";
   fs::create_directories(local);
   fs::create_directories(configured / "roms");
   fs::create_directories(fallback);
   Write(ini, "[Other]\nPinMAMEPath = ignored\n[Plugin.PinMAME]\nPinMAMEPath = " + PathUtf8(configured) + "\n");
   Write(fallback / "test.zip", "fallback");
   Write(configured / "roms" / "test.zip", "custom");
   Write(local / "TEST.ZIP", "abc");
   assert(FindRomArchive(table, "test", ini, fallback).filename() == "TEST.ZIP");
   fs::remove(local / "TEST.ZIP");
   assert(FindRomArchive(table, "test", ini, fallback) == configured / "roms" / "test.zip");
   fs::remove(configured / "roms" / "test.zip");
   assert(FindRomArchive(table, "test", ini, fallback) == fallback / "test.zip");
   assert(FindRomArchive(table, "../test", ini, fallback).empty());
   assert(FindRomArchive(table, "missing", ini, fallback).empty());

   auto game = Game(root);
   game.vpxHash = abc;
   auto record = GameJson(game);
   assert(ValidGameJson(record) && record["vpx_hash"] == std::string(abc) && record["rom_hash"].is_null());
   record["rom_hash"] = "not-a-digest";
   assert(!ValidGameJson(record));
}
#ifndef _WIN32
// Twelve processes append at once: no game may be lost and nothing may stay pending.
static void ConcurrentAppends(const char* self, const fs::path& dir) {
   fs::create_directories(dir);
   std::vector<std::future<int>> runs;
   for (int i = 1; i <= 12; ++i) {
      char id[33]; std::snprintf(id, sizeof id, "%032x", i);
      const std::string command = "'" + std::string(self) + "' '" + dir.string() + "' append " + id;
      runs.push_back(std::async(std::launch::async, [command] { return std::system(command.c_str()); }));
   }
   for (auto& run : runs) assert(run.get() == 0);
   const auto games = Read(dir / "scores.json")["games"];
   std::set<std::string> ids;
   for (const auto& game : games) ids.insert(game["id"].get<std::string>());
   assert(games.size() == 12 && ids.size() == 12);
   assert(!fs::exists(dir / ".scoretracker-pending") || fs::is_empty(dir / ".scoretracker-pending"));
}
#endif
int main(int argc, char** argv) {
   PlayfieldTitles();
   assert(argc >= 2); const fs::path root = argc == 4 ? fs::path(argv[1]) : fs::path(argv[1]) / NewGameId(); fs::create_directories(root);
   if (argc == 4 && std::string(argv[2]) == "append") {
      auto g = Game(root); g.id = argv[3]; return ScoresFileWriter::AppendCompletedGame(g) ? 0 : 1;
   }
   Lifecycle(); NativeReads(); Storage(root); Script(root); Hashes(root);
#ifndef _WIN32
   ConcurrentAppends(argv[0], root / "concurrent");
#endif
   fs::remove_all(root);
   std::cout << "Capture tests passed\n";
}
