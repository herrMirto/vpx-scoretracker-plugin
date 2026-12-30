// license:GPLv3+
#include "Server.h"
#include "GameRecord.h"
#include "HistoryFile.h"
#include "Host.h"
#include "Nvram.h"
#include "Competition.h"
#include "OnlineSync.h"
#include "Scores.h"
#include "Update.h"
#include "../../third-party/picosha2/picosha2.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <random>
#include <regex>
#include <thread>
#include <httplib.h>

namespace ScoreTracker::Viewer {
namespace {
using Json = nlohmann::ordered_json;

std::string RandomToken() {
   std::random_device random;
   static constexpr char hex[] = "0123456789abcdef";
   std::string token;
   for (int i = 0; i < 64; ++i) token += hex[random() & 15];
   return token;
}
std::string Base64(const std::vector<unsigned char>& bytes) {
   static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
   std::string out;
   for (size_t i = 0; i < bytes.size(); i += 3) {
      const uint32_t n = uint32_t(bytes[i]) << 16 | (i + 1 < bytes.size() ? uint32_t(bytes[i + 1]) << 8 : 0) | (i + 2 < bytes.size() ? bytes[i + 2] : 0);
      out += alphabet[n >> 18 & 63]; out += alphabet[n >> 12 & 63];
      out += i + 1 < bytes.size() ? alphabet[n >> 6 & 63] : '=';
      out += i + 2 < bytes.size() ? alphabet[n & 63] : '=';
   }
   return out;
}
// CSP hash of the single inline module script of the embedded interface.
std::string ScriptHash(const std::string& html) {
   static const std::regex script(R"(<script type="module">([\s\S]*?)</script>)");
   std::smatch match;
   const std::string body = std::regex_search(html, match, script) ? match[1].str() : std::string{};
   std::vector<unsigned char> digest(picosha2::k_digest_size);
   picosha2::hash256(body.begin(), body.end(), digest.begin(), digest.end());
   return Base64(digest);
}
struct HttpError : std::runtime_error {
   int status;
   HttpError(int code, const std::string& message) : std::runtime_error(message), status(code) {}
};
std::string ErrorText(const std::exception& error) { return std::string("Error: ") + error.what(); }
std::string ReadText(const fs::path& path) {
   std::ifstream in(path, std::ios::binary);
   return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
}

struct Server::Impl {
   ServerOptions options;
   bool desktop;
   std::string token, address, url, scriptHash;
   fs::path configPath, logPath;
   Settings settings;
   std::string newVersion;
   std::mutex settingsMutex, logMutex, syncMutex, updateMutex;
   std::atomic<bool> selecting {false}, closing {false};
   httplib::Server http;
   std::thread thread;

   explicit Impl(ServerOptions o) : options(std::move(o)), desktop(!options.service) {
      configPath = options.data / "settings.json";
      logPath = options.data / "scoretracker-viewer.log";
      scriptHash = ScriptHash(options.html);
      if (options.service) settings = *options.service;
      if (desktop) {
         token = RandomToken();
         fs::create_directories(options.data);
         fs::permissions(options.data, fs::perms::owner_all, fs::perm_options::replace);
         LoadSettings();
      }
      Routes();
      // The interface is local; a short keep-alive keeps idle connections from holding worker threads.
      http.set_keep_alive_timeout(1);
      const auto host = desktop ? std::string("127.0.0.1") : options.host;
      const int port = options.port ? (http.bind_to_port(host, options.port) ? options.port : -1) : http.bind_to_any_port(host);
      if (port <= 0) throw std::runtime_error("Cannot bind Viewer API");
      address = "127.0.0.1:" + std::to_string(port);
      url = "http://" + address + "/" + (desktop ? "#token=" + token : "");
      thread = std::thread([this] { http.listen_after_bind(); });
      http.wait_until_ready();
   }
   ~Impl() { Close(); }
   void Close() {
      if (closing.exchange(true)) return;
      http.stop();
      if (thread.joinable()) thread.join();
   }

   void LoadSettings() {
      std::error_code missing;
      if (fs::exists(configPath, missing)) {
         const auto saved = nlohmann::json::parse(ReadText(configPath));
         const auto text = [&](const char* key) { return saved.contains(key) && saved[key].is_string() ? saved[key].get<std::string>() : std::string{}; };
         settings = {text("tablesRoot"), "", text("vpxRoot")};
      } else settings.vpxRoot = PathUtf8(DetectVpx());
      // Open straight into the history VPX already knows about.
      if (settings.tablesRoot.empty()) {
         const auto detected = DetectTablesRoot(Utf8Path(settings.vpxRoot));
         if (!detected.empty()) settings.tablesRoot = PathUtf8(detected);
      }
   }
   void Save(const Settings& value) {
      std::lock_guard lock(settingsMutex);
      AtomicWrite(configPath, Json{{"tablesRoot", value.tablesRoot}, {"mapsRoot", value.mapsRoot}, {"vpxRoot", value.vpxRoot}});
      settings = value;
   }
   Settings Current() { std::lock_guard lock(settingsMutex); return settings; }
   Json Config() {
      const auto s = Current();
      return {{"tablesRoot", s.tablesRoot}, {"mapsRoot", s.mapsRoot}, {"vpxRoot", s.vpxRoot},
         {"configurable", desktop}, {"native", desktop}, {"readOnly", !desktop}};
   }
   void Log(const nlohmann::json& value) {
      std::lock_guard lock(logMutex);
      std::error_code error;
      if (fs::exists(logPath, error) && fs::file_size(logPath, error) > 2 * 1024 * 1024)
         fs::rename(logPath, options.data / "scoretracker-viewer.previous.log", error);
      std::ofstream out(logPath, std::ios::binary | std::ios::app);
      out << value.dump() << '\n';
      out.close();
      fs::permissions(logPath, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, error);
   }
   static void Send(httplib::Response& response, const Json& value, int status = 200) {
      response.status = status;
      response.set_content(value.dump(), "application/json");
   }
   Json Online() {
      if (!desktop) return {{"available", false}};
      const auto player = LoadPlayer(options.data);
      return {{"available", true}, {"enabled", player.enabled}, {"initials", player.initials}, {"username", player.username},
         {"competition", player.competition}, {"games", CompetitionAnswers(options.data)}};
   }
   void Quit() {
      if (options.hooks.quit) std::thread([quit = options.hooks.quit] {
         std::this_thread::sleep_for(std::chrono::milliseconds(100));
         quit();
      }).detach();
   }
   static Json Body(const httplib::Request& request, size_t limit = 65536) {
      if (request.body.size() > limit) throw std::runtime_error("Request too large");
      return request.body.empty() ? Json::object() : Json::parse(request.body);
   }
   fs::path Tables() {
      const auto root = Current().tablesRoot;
      if (root.empty()) throw std::runtime_error("Choose your tables folder first");
      return Utf8Path(root);
   }

   void Routes() {
      http.set_pre_routing_handler([this](const httplib::Request& request, httplib::Response& response) {
         response.set_header("Cache-Control", "no-store");
         response.set_header("X-Frame-Options", "DENY");
         response.set_header("X-Content-Type-Options", "nosniff");
         response.set_header("Content-Security-Policy", "default-src 'self'; script-src 'self' 'sha256-" + scriptHash
            + "'; style-src 'self' 'unsafe-inline'; img-src 'self' https: data:; connect-src 'self' https://api.vpinplay.com:8888; frame-src 'none'; object-src 'none'; base-uri 'none'");
         if (desktop) {
            const auto origin = request.get_header_value("Origin");
            if (request.get_header_value("Host") != address || (request.has_header("Origin") && origin != "http://" + address)) {
               Send(response, {{"error", "Use the ScoreTracker address"}}, 403);
               return httplib::Server::HandlerResponse::Handled;
            }
            if (request.path.starts_with("/api/") && request.get_header_value("X-ScoreTracker-Token") != token) {
               Send(response, {{"error", "Session expired. Reopen ScoreTracker."}}, 401);
               return httplib::Server::HandlerResponse::Handled;
            }
         } else if (request.method != "GET" && request.method != "HEAD") {
            Send(response, {{"error", "This action is only available in the desktop Viewer"}}, 403);
            return httplib::Server::HandlerResponse::Handled;
         }
         return httplib::Server::HandlerResponse::Unhandled;
      });
      http.set_exception_handler([](const httplib::Request&, httplib::Response& response, std::exception_ptr pointer) {
         try { std::rethrow_exception(pointer); }
         catch (const HttpError& error) { Send(response, {{"error", error.what()}}, error.status); }
         catch (const std::exception& error) { Send(response, {{"error", ErrorText(error)}}, 400); }
         catch (...) { Send(response, {{"error", "Error: unknown failure"}}, 400); }
      });
      http.set_error_handler([](const httplib::Request&, httplib::Response& response) {
         if (response.status == 404 && response.body.empty()) Send(response, {{"error", "Not found"}}, 404);
      });

      http.Get("/", [this](const httplib::Request&, httplib::Response& response) {
         response.set_content(options.html, "text/html; charset=utf-8");
      });
      http.Get("/api/health", [this](const httplib::Request&, httplib::Response& response) {
         Send(response, {{"status", "ok"}, {"version", options.version}});
      });
      http.Get("/api/config", [this](const httplib::Request&, httplib::Response& response) { Send(response, Config()); });
      http.Get("/api/scores", [this](const httplib::Request&, httplib::Response& response) { Send(response, ScanScores(Tables())); });
      http.Get("/api/scores/stream", [this](const httplib::Request&, httplib::Response& response) {
         response.set_chunked_content_provider("application/x-ndjson", [this](size_t, httplib::DataSink& sink) {
            std::atomic<bool> cancelled {false};
            const auto started = std::chrono::steady_clock::now();
            const auto write = [&](const Json& value) {
               const auto line = value.dump() + '\n';
               if (closing || !sink.is_writable() || !sink.write(line.data(), line.size())) { cancelled = true; throw Cancelled(); }
            };
            try {
               const auto snapshot = ScanScores(Tables(), [&](const Json& value) { write({{"snapshot", value}, {"complete", false}}); }, &cancelled);
               write({{"snapshot", snapshot}, {"complete", true}});
            } catch (const Cancelled&) {
               cancelled = true;
            } catch (const std::exception& error) {
               try { write({{"error", ErrorText(error)}}); } catch (...) {}
            }
            sink.done();
            if (desktop) Log({{"event", "scores.filesystem_scan"}, {"elapsedMs",
               std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()}, {"cancelled", bool(cancelled)}});
            return true;
         });
      });
      http.Get("/api/vpx-hash", [this](const httplib::Request& request, httplib::Response& response) {
         const auto hash = HashVpx(Tables(), request.get_param_value("scoreSource"));
         Send(response, hash ? Json(*hash) : Json(nullptr));
      });
      http.Get("/api/nvram", [this](const httplib::Request& request, httplib::Response& response) {
         const auto s = Current();
         Send(response, LoadNvram(Tables(), request.get_param_value("scoreSource"), request.get_param_value("rom"),
            Utf8Path(s.vpxRoot), s.mapsRoot));
      });

      http.Post("/api/config", [this](const httplib::Request& request, httplib::Response& response) {
         const auto value = Body(request);
         if (!value.contains("tablesRoot") || !value["tablesRoot"].is_string() || !value.contains("vpxRoot") || !value["vpxRoot"].is_string())
            throw std::runtime_error("Invalid folder settings");
         const auto root = fs::canonical(Utf8Path(value["tablesRoot"].get<std::string>()));
         fs::directory_iterator check(root);
         Save({PathUtf8(root), "", value["vpxRoot"].get<std::string>()});
         Send(response, Config());
      });
      http.Post("/api/choose-folder", [this](const httplib::Request& request, httplib::Response& response) {
         const auto kind = request.has_param("kind") ? request.get_param_value("kind") : std::string("tables");
         if (kind != "tables" && kind != "vpx") throw std::runtime_error("Unknown folder kind");
         if (selecting.exchange(true)) return Send(response, {{"error", "Folder selection is already open"}}, 409);
         struct Reset { std::atomic<bool>& flag; ~Reset() { flag = false; } } reset {selecting};
         const auto s = Current();
         const auto path = options.hooks.choose ? options.hooks.choose(kind, kind == "tables" ? s.tablesRoot : s.vpxRoot) : std::nullopt;
         if (!path) return Send(response, nullptr);
         if (kind == "vpx") return Send(response, {{"path", *path}});
         Save({*path, s.mapsRoot, s.vpxRoot});
         Send(response, Config());
      });
      http.Post("/api/remove-game", [this](const httplib::Request& request, httplib::Response& response) {
         const auto value = Body(request);
         if (!value.contains("scoreSource") || !value["scoreSource"].is_string()) throw std::runtime_error("Invalid history source");
         const auto id = value.contains("scoreId") && value["scoreId"].is_string() ? value["scoreId"].get<std::string>() : std::string{};
         RemoveGame(Tables(), value["scoreSource"].get<std::string>(), id);
         if (desktop) ForgetCompetitionGame(options.data, id);
         Send(response, {{"removed", true}});
      });
      http.Get("/api/online", [this](const httplib::Request&, httplib::Response& response) { Send(response, Online()); });
      http.Post("/api/online", [this](const httplib::Request& request, httplib::Response& response) {
         const auto value = Body(request);
         SavePlayer(options.data, value.at("enabled").get<bool>(), value.at("initials").get<std::string>(),
            value.at("competition").get<bool>());
         Send(response, Online());
      });
      http.Post("/api/online/sync", [this](const httplib::Request& request, httplib::Response& response) {
         const auto value = Body(request, 4 * 1024 * 1024);
         std::vector<fs::path> histories;
         for (const auto& source : value.at("sources")) histories.push_back(ResolveSource(Tables(), source.get<std::string>()));
         std::lock_guard lock(syncMutex);
         const auto result = SyncGames(options.data, histories, closing, true);
         Log({{"event", "online.sync"}, {"games", result.games.size()}, {"error", result.error}});
         Send(response, {{"games", result.games.empty() ? Json::object() : Json(result.games)}, {"error", result.error},
            {"online", Online()}});
      });
      http.Post("/api/online/open", [this](const httplib::Request& request, httplib::Response& response) {
         const auto competition = request.has_param("competition") ? std::stoll(request.get_param_value("competition")) : 0;
         if (options.hooks.open) options.hooks.open(SiteUrl() + (competition > 0 ? "/competitions/" + std::to_string(competition)
            : "/players/" + PlayerId(LoadPlayer(options.data).key)));
         Send(response, nullptr);
      });
      http.Get("/api/update", [this](const httplib::Request&, httplib::Response& response) {
         std::lock_guard lock(updateMutex);
         const bool failed = desktop && TakeUpdateFailure(options.data);
         try { newVersion = desktop ? FindNewVersion(options.version) : ""; }
         catch (const std::exception& error) { Log({{"event", "update.check_failed"}, {"error", error.what()}}); }
         Send(response, {{"version", newVersion}, {"failed", failed}});
      });
      // Installs the version found above, or opens the download page when this copy wasn't installed by the installer.
      http.Post("/api/update", [this](const httplib::Request&, httplib::Response& response) {
         std::lock_guard lock(updateMutex);
         if (newVersion.empty()) throw std::runtime_error("There is no new version");
         const auto prefs = InstalledPrefs();
         if (!prefs) {
            if (options.hooks.open) options.hooks.open(SiteUrl() + "/download");
            return Send(response, {{"started", false}, {"error", ""}});
         }
         try { StartUpdate(options.data, newVersion, *prefs, options.reopen); }
         catch (const std::exception& error) {
            Log({{"event", "update.not_started"}, {"error", error.what()}});
            return Send(response, {{"started", false}, {"error", error.what()}});
         }
         Log({{"event", "update.started"}, {"version", newVersion}});
         Send(response, {{"started", true}, {"error", ""}});
         Quit();
      });
      http.Post("/api/show-window", [this](const httplib::Request&, httplib::Response& response) {
         if (options.hooks.show) options.hooks.show();
         Send(response, {{"shown", true}});
      });
      http.Post("/api/log", [this](const httplib::Request& request, httplib::Response& response) {
         Log(nlohmann::json(Body(request)));
         Send(response, nullptr);
      });
      http.Post("/api/reveal-log", [this](const httplib::Request&, httplib::Response& response) {
         { std::lock_guard lock(logMutex); std::ofstream touch(logPath, std::ios::binary | std::ios::app); }
         if (options.hooks.reveal) options.hooks.reveal(logPath);
         Send(response, nullptr);
      });
      http.Post("/api/quit", [this](const httplib::Request&, httplib::Response& response) {
         Send(response, {{"stopped", true}});
         Quit();
      });
   }
};

Server::Server(ServerOptions options) : m_impl(std::make_unique<Impl>(std::move(options))) {}
Server::~Server() = default;
const std::string& Server::Url() const { return m_impl->url; }
void Server::Close() { m_impl->Close(); }
}
