// license:GPLv3+
#include "common.h"
#include "Competition.h"
#include "DisplayPhoto.h"
#include "FileHashes.h"
#include "NotificationOverlay.h"
#include "OnlineSync.h"
#include "ScoresFileWriter.h"
#include "ScriptRecorder.h"
#include "PinMameCapture.h"
#include "plugins/ControllerPlugin.h"
#include "plugins/PluginStrings.h"
#include "plugins/VPXPlugin.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

namespace ScoreTracker {
LPI_IMPLEMENT
static const MsgPluginAPI* msgApi = nullptr;
static VPXPluginAPI* vpxApi = nullptr;
static ScriptablePluginAPI* scriptApi = nullptr;
static uint32_t endpointId = 0;
static unsigned getVpxId, getScriptId, gameStartId, gameEndId, frameId, retryId;
using Controllers = PinballPlugin::Controller::CtrlItemConsumer<ControllerDef>;
using StateSources = PinballPlugin::Controller::CtrlItemConsumer<StateSrcId>;
static std::unique_ptr<Controllers> controllers;
static std::unique_ptr<StateSources> stateSources;
using Displays = PinballPlugin::Controller::CtrlItemConsumer<DisplaySrcId>;
using SegmentDisplays = PinballPlugin::Controller::CtrlItemConsumer<SegSrcId>;
static std::unique_ptr<Displays> displays;
static std::unique_ptr<SegmentDisplays> segmentDisplays;
static bool stopping = false, tableActive = false;
static std::string cachedTablePath;
using HashJob = std::shared_future<std::string>;
static HashJob vpxHash;
static std::map<std::string, HashJob> romHashes;
// Asked when the table opens and at each new game, so that a game never waits for it.
static std::shared_future<std::vector<Competition>> competitions;
static std::filesystem::path activeIni;
static std::vector<std::filesystem::path> defaultRomFolders;
static NotificationOverlay scoreSavedOverlay;
static std::deque<std::string> pendingNotices;
static std::set<std::string> announcedNotices, receivedResults;
static size_t savedGames = 0;
struct Machine { std::string game; PinMameCapture capture; };
static std::map<uint32_t, Machine> machines;
static std::map<std::string, CompletedGameRecord> pendingRecords;
static std::set<std::filesystem::path> outputDirectories;
// Tables on a network drive take seconds to save, so finished games are written off the main thread.
struct SaveResult { CompletedGameRecord record; StorageReport report; bool committed = false; std::string competitionError; };
static std::future<SaveResult> runningSave;
static std::future<SyncResult> runningSync;
// The photo of the last finished competition game, taken some seconds after its end.
struct PhotoJob { std::string id; int64_t score = 0, end = 0; };
static DisplayRecorder displayRecorder;
static std::optional<PhotoJob> pendingPhoto;
static std::future<std::string> runningPhoto;
static std::set<std::filesystem::path> syncQueue;
static std::atomic<bool> stopSync = false;
MSGPI_STRING_VAL_SETTING(outputFolder, "OutputFolder", "Scores Output Folder",
   "Folder containing scores.json; empty writes beside the VPX table.", true, "", 1024);
MSGPI_BOOL_VAL_SETTING(notifications, "Notifications", "Notifications",
   "Show confirmed saves and storage failures in VPX.", true, true);

static std::string TablePath() {
   if (!tableActive || !vpxApi || !cachedTablePath.empty()) return cachedTablePath;
   VPXTableInfo info{}; vpxApi->GetTableInfo(&info);
   cachedTablePath = PluginStrings::PathToUTF8(PluginStrings::PathFromNative(info.path));
   return cachedTablePath;
}
static HashJob StartHash(auto work) {
   try {
      return std::async(std::launch::async, std::move(work)).share();
   } catch (const std::exception& error) {
      LOGW("Unable to start file hash: %s", error.what());
      return {};
   }
}
static std::string HashValue(const HashJob& job) {
   try {
      return job.valid() ? job.get() : std::string{};
   } catch (const std::exception&) {
      return {}; // Stored as null.
   }
}
static void PrepareRomHash(const std::string& rom) {
   if (!tableActive || rom.empty() || romHashes.contains(rom)) return;
   romHashes.emplace(rom, StartHash([table = Utf8Path(TablePath()), rom, ini = activeIni, fallback = defaultRomFolders] {
      return Sha256File(FindRomArchive(table, rom, ini, fallback));
   }));
}
static void PrepareTableHashes(const std::filesystem::path& table) {
   activeIni.clear();
   if (vpxApi && vpxApi->GetVpxInfo) {
      VPXInfo info{};
      vpxApi->GetVpxInfo(&info);
      const auto prefs = PluginStrings::PathFromNative(info.prefPath);
      const auto app = PluginStrings::PathFromNative(info.path);
      std::error_code error;
      if (!prefs.empty() && std::filesystem::is_regular_file(prefs / "VPinballX.ini", error))
         activeIni = prefs / "VPinballX.ini";
      else if (!app.empty())
         activeIni = app / "VPinballX.ini";
   }
#ifdef _WIN32
   defaultRomFolders = VisualPinMameRomFolders();
#else
   const auto userHome = PluginStrings::PathFromNative(std::getenv("HOME"));
   defaultRomFolders.clear();
   if (!userHome.empty()) defaultRomFolders.push_back(userHome / ".pinmame" / "roms");
#endif
   vpxHash = StartHash([table] { return Sha256File(table); });
   for (const auto& [endpoint, machine] : machines) PrepareRomHash(machine.game.substr(9));
}
static bool Ready(const auto& future) { return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
static void CheckCompetitions() {
   if (competitions.valid() && !Ready(competitions)) return;
   try {
      competitions = std::async(std::launch::async, [] {
         try { return ActiveCompetitions(DataDirectory()); }
         catch (const std::exception&) { return std::vector<Competition>{}; } // Asked again at the next game.
      }).share();
   } catch (const std::system_error& error) {
      LOGW("Competition mode: %s", error.what());
   }
}
static std::string OutputPath() {
   return PluginStrings::PathToUTF8(PluginStrings::PathFromUTF8OrNative(outputFolder_Val));
}
static void FlushNotices() {
   if (!notifications_Val) { pendingNotices.clear(); return; }
   if (stopping || !tableActive || !vpxApi || !vpxApi->PushNotification) return;
   while (!pendingNotices.empty()) {
      if (!vpxApi->PushNotification(pendingNotices.front().c_str(), 6000)) return;
      pendingNotices.pop_front();
   }
}
static void Notify(const std::string& key, const std::string& message) {
   if (!announcedNotices.insert(key).second) return;
   LOGI("%s", message.c_str());
   pendingNotices.push_back(message); FlushNotices();
}
static std::filesystem::path OutputDirectory(const CompletedGameRecord& record) {
   return record.outputPath.empty() ? Utf8Path(record.tablePath).parent_path() : Utf8Path(record.outputPath);
}
static void LogReport(const StorageReport& report, const std::filesystem::path& directory) {
   if (!report.archivedHistory.empty()) LOGI("Experimental history preserved at %s", PathUtf8(report.archivedHistory).c_str());
   if (!report.error.empty()) LOGE("Score storage failed in %s: %s", PathUtf8(directory).c_str(), report.error.c_str());
}
static void QueueSync(const std::filesystem::path& directory) {
   if (!directory.empty()) syncQueue.insert(directory / "scores.json");
}
// Sending never delays the game: one request at a time, in the background.
static void ContinueSync() {
   if (runningSync.valid()) {
      if (runningSync.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      const auto result = runningSync.get();
      if (!result.games.empty()) LOGI("Online Sync: %u game(s) sent", unsigned(result.games.size()));
      if (!result.error.empty()) LOGW("Online Sync: %s. The games will be sent another time.", result.error.c_str());
   }
   if (syncQueue.empty() || stopping) return;
   try {
      runningSync = std::async(std::launch::async, [histories = std::vector(syncQueue.begin(), syncQueue.end())] {
         return SyncGames(DataDirectory(), histories, stopSync);
      });
   } catch (const std::system_error& error) {
      LOGW("Online Sync: %s", error.what());
   }
   syncQueue.clear();
}
static bool ReportSave(const SaveResult& result) {
   const auto& [record, report, committed, competitionError] = result;
   if (!competitionError.empty()) LOGW("Competition mode: %s", competitionError.c_str());
   const auto directory = OutputDirectory(record);
   LogReport(report, directory);
   savedGames += report.savedGames;
   if (report.savedGames) QueueSync(directory);
   if (!committed) {
      pendingRecords[record.id] = record;
      Notify("save-error:" + record.id, report.requestedGameSaved
         ? "ScoreTracker: score saved; failed to clean up pending files. See log."
         : "ScoreTracker: failed to save score. Result retained for retry; see log.");
      return false;
   }
   pendingRecords.erase(record.id);
   if (report.savedGames) {
      LOGI("Completed score saved: id=%s, history=%s", record.id.c_str(), PathUtf8(directory / "scores.json").c_str());
      if (notifications_Val && tableActive && !stopping && !scoreSavedOverlay.ShowScoreSaved())
         Notify("saved:" + record.id, "Score saved");
   }
   return true;
}
static SaveResult Write(CompletedGameRecord record) {
   SaveResult result {std::move(record), {}, false, {}};
   result.committed = ScoresFileWriter::AppendCompletedGame(result.record, &result.report);
   return result;
}
static void Received(const CompletedGameRecord& record) {
   receivedResults.insert(record.id);
   outputDirectories.insert(OutputDirectory(record));
}
static bool Save(const CompletedGameRecord& record) {
   Received(record);
   return ReportSave(Write(record));
}
static void FinishSave(bool wait) {
   if (!runningSave.valid() || (!wait && runningSave.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
   ReportSave(runningSave.get());
}
static void EnterCompetition(const CompletedGameRecord& record, const std::shared_future<std::vector<Competition>>& active,
   const std::filesystem::path& ini, const std::vector<std::filesystem::path>& fallback) {
   if (!active.valid()) return;
   const auto& found = active.get();
   const auto competition = std::find_if(found.begin(), found.end(), [&](const Competition& entry) {
      return entry.rom.empty() ? !entry.vpxHash.empty() && entry.vpxHash == record.vpxHash : entry.rom == record.rom;
   });
   if (competition == found.end()) return;
   const auto table = Utf8Path(record.tablePath);
   std::vector<std::string> codes;
   for (const auto& zip : competition->romZips) {
      const auto inside = ZipCodes(FindRomArchive(table, zip, ini, fallback));
      codes.insert(codes.end(), inside.begin(), inside.end());
   }
   SaveCompetitionEntry(DataDirectory(), record.id, codes);
}
// The hashes may still be running too, so they are awaited where the game is written.
static auto SaveWork(CompletedGameRecord record) {
   HashJob romHash;
   if (!record.rom.empty()) {
      PrepareRomHash(record.rom);
      if (const auto job = romHashes.find(record.rom); job != romHashes.end()) romHash = job->second;
   }
   return [record = std::move(record), tableHash = vpxHash, romHash, active = competitions, ini = activeIni, fallback = defaultRomFolders]() mutable {
      record.vpxHash = HashValue(tableHash);
      record.romHash = HashValue(romHash);
      std::string competitionError;
      try { EnterCompetition(record, active, ini, fallback); }
      catch (const std::exception& error) { competitionError = error.what(); } // The score is saved anyway.
      auto result = Write(std::move(record));
      result.competitionError = std::move(competitionError);
      return result;
   };
}
// Scripts get the result of CompleteGame at once.
static bool SaveScripted(const CompletedGameRecord& record) {
   FinishSave(true);
   Received(record);
   return ReportSave(SaveWork(record)());
}
static void SaveInBackground(const CompletedGameRecord& record) {
   FinishSave(true); // Keep games in the order they were played.
   Received(record);
   auto work = SaveWork(record);
   try {
      runningSave = std::async(std::launch::async, work);
   } catch (const std::system_error&) {
      ReportSave(work());
   }
}
static void ReportPhoto(bool wait) {
   if (!runningPhoto.valid() || (!wait && runningPhoto.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
   try {
      LOGI("%s", runningPhoto.get().c_str());
      if (!outputDirectories.empty()) QueueSync(*outputDirectories.begin()); // Sends the photo too.
   } catch (const std::exception& error) {
      LOGW("DMD picture not saved: %s", error.what()); // The score doesn't depend on it.
   }
}
static void FinishPhoto() {
   if (!pendingPhoto) return;
   ReportPhoto(true);
   try {
      runningPhoto = std::async(std::launch::async, [job = *pendingPhoto, screens = displayRecorder.Screens()] {
         const auto photo = ChoosePhoto(screens, job.score, job.end);
         if (photo.png.empty()) return "No DMD picture: this table has no display that can be read. id=" + job.id;
         const auto file = CompetitionFile(DataDirectory(), job.id, ".png"), part = CompetitionFile(DataDirectory(), job.id, ".part");
         std::filesystem::create_directories(file.parent_path());
         {
            std::ofstream out(part, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(photo.png.data()), std::streamsize(photo.png.size()));
            if (!out.flush()) throw std::runtime_error("cannot write " + PathUtf8(part));
         }
         std::filesystem::rename(part, file);
         return "DMD picture saved: id=" + job.id + ", shows the score=" + (photo.showsScore ? "yes" : "no")
            + ", ms from the end=" + std::to_string(photo.time - job.end);
      });
   } catch (const std::system_error& error) {
      LOGW("DMD picture not saved: %s", error.what());
   }
   pendingPhoto.reset(); displayRecorder.Reset();
}
static bool InCompetition(const std::string& rom) {
   return Ready(competitions) && std::any_of(competitions.get().begin(), competitions.get().end(), [&](const Competition& entry) { return entry.rom == rom; });
}
static void RecordDisplay(uint32_t endpoint, const std::string& rom, bool started, bool playing, const CompletedGameRecord* record) {
   if (!displays || !segmentDisplays) return;
   const auto now = MonotonicMilliseconds();
   if (started || (pendingPhoto && now > pendingPhoto->end + DisplayRecorder::After)) FinishPhoto();
   if (!pendingPhoto && ((!playing && !record) || !InCompetition(rom))) { displayRecorder.Reset(); return; }
   if (record || displayRecorder.Due(now))
      displays->With([&](const std::vector<DisplaySrcId>& dots) {
         segmentDisplays->With([&](const std::vector<SegSrcId>& segments) { displayRecorder.Add(ReadScreen(dots, segments, endpoint, now)); });
      });
   if (record && !record->scores.empty()) {
      displayRecorder.keep = true;
      pendingPhoto = PhotoJob {record->id, *std::max_element(record->scores.begin(), record->scores.end()), now};
   }
}
static void RetryDirectory(const std::filesystem::path& directory) {
   StorageReport report;
   const bool recovered = ScoresFileWriter::RetryPending(directory, &report);
   LogReport(report, directory);
   savedGames += report.savedGames;
   if (report.savedGames) QueueSync(directory);
   if (report.savedGames)
      Notify("recovered:" + PathUtf8(directory) + ":" + std::to_string(savedGames),
         "ScoreTracker: recovered and saved " + std::to_string(report.savedGames) + " game(s).");
   if (!recovered) Notify("recovery-error:" + PathUtf8(directory), "ScoreTracker: failed to recover pending scores. See log.");
}
static void Retry(unsigned, void*, void*) {
   FinishSave(true);
   const auto pending = pendingRecords;
   for (const auto& [id, record] : pending) Save(record);
   if (!OutputPath().empty()) outputDirectories.insert(Utf8Path(OutputPath()));
   const auto table = TablePath();
   if (!table.empty()) outputDirectories.insert(Utf8Path(table).parent_path());
   for (const auto& directory : outputDirectories) RetryDirectory(directory);
}
static void ControllersChanged() {
   std::map<uint32_t, Machine> current;
   controllers->With([&](const std::vector<ControllerDef>& entries) {
      for (const auto& controller : entries) {
         const std::string game = controller.gameId ? controller.gameId : "";
         if (!game.starts_with("pinmame::") || game.size() == 9) continue;
         PrepareRomHash(game.substr(9));
         const auto found = machines.find(controller.endpointId);
         current.emplace(controller.endpointId, found != machines.end() && found->second.game == game
            ? found->second : Machine {game, {}});
      }
   });
   machines = std::move(current);
   if (stateSources) stateSources->Refresh();
}
static void OnFrame(unsigned, void*, void*) {
   if (stopping || !tableActive) return;
   if (notifications_Val) scoreSavedOverlay.Update();
   else scoreSavedOverlay.Hide();
   FinishSave(false);
   ReportPhoto(false);
   ContinueSync();
   try {
      if (stateSources) {
         for (auto& [endpoint, machine] : machines) {
            const NativeGameState sample = stateSources->With([&](const std::vector<StateSrcId>& sources) {
               return ReadNativeGameState(sources, endpoint);
            });
            const bool wasActive = machine.capture.Active();
            const auto record = machine.capture.Observe(sample, UnixMilliseconds(), MonotonicMilliseconds(),
               machine.game.substr(9), TablePath(), OutputPath());
            if (!wasActive && machine.capture.Active()) {
               LOGI("Native game started: game=%s, players=%lld, ball=%lld", machine.game.c_str(),
                  static_cast<long long>(sample.players), static_cast<long long>(sample.ball));
               CheckCompetitions();
            }
            if (record) {
               LOGI("Native game ended: game=%s, players=%u, explicit game_over observed", machine.game.c_str(), unsigned(record->scores.size()));
               SaveInBackground(*record);
            } else if (wasActive && !machine.capture.Active())
               LOGW("Native game discarded after an invalid state or restart: game=%s", machine.game.c_str());
            RecordDisplay(endpoint, machine.game.substr(9), !wasActive && machine.capture.Active(), machine.capture.Active(), record ? &*record : nullptr);
         }
      }
   } catch (const std::exception& e) {
      LOGE("Native capture failed: %s", e.what());
      for (auto& [endpoint, machine] : machines) machine.capture.Reset();
      Notify("native-error", "ScoreTracker: failed to read game states. See log.");
   }
   FlushNotices();
}
static void OnTableStart(unsigned, void*, void*) {
   tableActive = true; cachedTablePath.clear(); ScriptRecorder::Enabled = true;
   for (auto& [endpoint, machine] : machines) machine.capture.Reset();
   const auto output = OutputPath(), table = TablePath();
   PrepareTableHashes(Utf8Path(table));
   competitions = {};
   CheckCompetitions();
   const auto directory = output.empty() ? Utf8Path(table).parent_path() : Utf8Path(output);
   StorageReport report;
   const bool usable = ScoresFileWriter::CheckHistory(directory, &report);
   LogReport(report, directory);
   if (!usable)
      Notify("history:" + PathUtf8(directory), "ScoreTracker: scores.json is incompatible or unreadable; history preserved.");
   QueueSync(directory); // Games saved while offline or before sync was turned on.
   FlushNotices();
}
static void OnTableEnd(unsigned, void*, void*) {
   tableActive = false;
   scoreSavedOverlay.Hide();
   for (auto& [endpoint, machine] : machines) machine.capture.Reset();
   FinishPhoto();
   displayRecorder.Reset();
   Retry(0, nullptr, nullptr);
   ReportPhoto(true);
   ContinueSync();
   romHashes.clear(); vpxHash = {};
   LOGI("Table score summary: received=%u, saved=%u, memory_pending=%u",
      unsigned(receivedResults.size()), unsigned(savedGames), unsigned(pendingRecords.size()));
   if (receivedResults.empty()) LOGW("No completed game observed; closing the table does not create a score record");
   ScriptRecorder::Enabled = false; ++ScriptRecorder::Generation;
   pendingNotices.clear(); announcedNotices.clear(); receivedResults.clear(); savedGames = 0;
}
}
using namespace ScoreTracker;
MSGPI_EXPORT void MSGPIAPI ScoreTrackerPluginLoad(uint32_t sessionId, const MsgPluginAPI* api) {
   msgApi = api; endpointId = sessionId; stopping = false; stopSync = false; tableActive = false;
   pendingNotices.clear(); announcedNotices.clear(); receivedResults.clear(); savedGames = 0;
   machines.clear(); outputDirectories.clear(); pendingRecords.clear(); cachedTablePath.clear();
   LPISetup(endpointId, msgApi);
   LOGI("ScoreTracker " SCORETRACKER_VERSION);
   msgApi->RegisterSetting(endpointId, &outputFolder); msgApi->RegisterSetting(endpointId, &notifications);
   msgApi->BroadcastMsg(endpointId, getVpxId = msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_MSG_GET_API), &vpxApi);
   msgApi->BroadcastMsg(endpointId, getScriptId = msgApi->GetMsgID(SCRIPTPI_NAMESPACE, SCRIPTPI_MSG_GET_API), &scriptApi);
   msgApi->SubscribeMsg(endpointId, gameEndId = msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_EVT_ON_GAME_END), OnTableEnd, nullptr);
   msgApi->SubscribeMsg(endpointId, retryId = msgApi->GetMsgID("ScoreTracker", "RetryPending:1"), Retry, nullptr);
   msgApi->SubscribeMsg(endpointId, gameStartId = msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_EVT_ON_GAME_START), OnTableStart, nullptr);
   msgApi->SubscribeMsg(endpointId, frameId = msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_EVT_ON_PREPARE_FRAME), OnFrame, nullptr);
   ScriptRecorder::Enabled = false; ++ScriptRecorder::Generation;
   if (scriptApi) RegisterRecorder(scriptApi, endpointId, []() {
      const auto table = TablePath(), output = OutputPath();
      const auto directory = output.empty() ? Utf8Path(table).parent_path() : Utf8Path(output);
      if (!directory.empty()) { outputDirectories.insert(directory); RetryDirectory(directory); }
      return new ScriptRecorder(table, output, ScriptRecorder::Generation, [] {
         return machines.size() == 1 ? machines.begin()->second.game.substr(9) : std::string{};
      }, SaveScripted);
   });
   controllers = std::make_unique<Controllers>(msgApi, endpointId, CTLPI_CONTROLLERS_GET_MSG,
      CTLPI_CONTROLLERS_ON_CHG_MSG, nullptr, nullptr, ControllersChanged);
   controllers->Subscribe();
   stateSources = std::make_unique<StateSources>(msgApi, endpointId, CTLPI_STATE_GET_SRC_MSG,
      CTLPI_STATE_ON_SRC_CHG_MSG, [](std::vector<StateSrcId>& sources) {
         std::erase_if(sources, [](const StateSrcId& source) {
            if (!machines.contains(source.id.endpointId) || !source.stateDefs) return true;
            for (unsigned i = 0; i < source.nStates; ++i)
               if (source.stateDefs[i].desc && std::string_view(source.stateDefs[i].desc).starts_with("game_state\\")) return false;
            return true;
         });
      }, []() {
         for (auto& [endpoint, machine] : machines) machine.capture.Reset();
      }, nullptr);
   stateSources->Subscribe();
   displays = std::make_unique<Displays>(msgApi, endpointId, CTLPI_DISPLAY_GET_SRC_MSG, CTLPI_DISPLAY_ON_SRC_CHG_MSG, nullptr, nullptr, nullptr);
   displays->Subscribe();
   segmentDisplays = std::make_unique<SegmentDisplays>(msgApi, endpointId, CTLPI_SEG_GET_SRC_MSG, CTLPI_SEG_ON_SRC_CHG_MSG, nullptr, nullptr, nullptr);
   segmentDisplays->Subscribe();
   Retry(0, nullptr, nullptr);
}
MSGPI_EXPORT void MSGPIAPI ScoreTrackerPluginUnload() {
   stopping = true; tableActive = false; stopSync = true;
   scoreSavedOverlay.Hide();
   FinishPhoto();
   Retry(0, nullptr, nullptr);
   ReportPhoto(true);
   romHashes.clear(); vpxHash = {};
   if (runningSync.valid()) runningSync.wait();
   runningSync = {};
   if (!syncQueue.empty()) SyncGames(DataDirectory(), {syncQueue.begin(), syncQueue.end()}, stopSync); // Finished while the last request was running.
   syncQueue.clear();
   competitions = {};
   if (!pendingRecords.empty()) LOGE("Unloading with %u completed results not confirmed saved; inspect the pending journal and preceding errors", unsigned(pendingRecords.size()));
   ScriptRecorder::Enabled = false; ++ScriptRecorder::Generation;
   if (scriptApi) UnregisterRecorder(scriptApi);
   if (displays) { displays->Unsubscribe(); displays.reset(); }
   if (segmentDisplays) { segmentDisplays->Unsubscribe(); segmentDisplays.reset(); }
   displayRecorder.Reset();
   stateSources->Unsubscribe(); stateSources.reset();
   controllers->Unsubscribe(); controllers.reset();
   msgApi->UnsubscribeMsg(gameStartId, OnTableStart, nullptr);
   msgApi->UnsubscribeMsg(gameEndId, OnTableEnd, nullptr);
   msgApi->UnsubscribeMsg(retryId, Retry, nullptr);
   msgApi->UnsubscribeMsg(frameId, OnFrame, nullptr);
   for (auto id : {getVpxId, getScriptId, gameStartId, gameEndId, frameId, retryId}) msgApi->ReleaseMsgID(id);
   machines.clear(); outputDirectories.clear(); pendingRecords.clear();
   pendingNotices.clear(); announcedNotices.clear(); receivedResults.clear();
   scriptApi = nullptr; vpxApi = nullptr; msgApi = nullptr;
}
