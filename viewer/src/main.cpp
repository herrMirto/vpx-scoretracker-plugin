// license:GPLv3+
// ScoreTracker Viewer: a native window around the loopback interface of the score histories.
//   (no arguments)             desktop window
//   --no-open                  desktop API only, its URL written to <data>/session.url (tests)
//   --service [--listen H:P]   read-only service for a browser (--tables-root, --maps-root, --vpx-root)
//   --data-dir PATH            settings and logs location
#include "GameRecord.h"
#include "HistoryFile.h"
#include "OnlineSync.h"
#include "Platform.h"
#include "Server.h"
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <future>
#include <mutex>
#include <string_view>
#include <vector>
#include <httplib.h>
#include <webview/webview.h>

#ifndef SCORETRACKER_VERSION
#define SCORETRACKER_VERSION "dev"
#endif

extern const unsigned char ScoreTrackerViewerHtml[];
extern const unsigned long ScoreTrackerViewerHtmlSize;

namespace {
using namespace ScoreTracker;
using namespace ScoreTracker::Viewer;

std::vector<std::string> g_args;
std::mutex g_stopMutex;
std::condition_variable g_stopSignal;
bool g_stop = false;

std::optional<std::string> Argument(std::string_view name) {
   for (size_t i = 0; i + 1 < g_args.size(); ++i) if (g_args[i] == name) return g_args[i + 1];
   return std::nullopt;
}
bool Flag(std::string_view name) {
   for (const auto& arg : g_args) if (arg == name) return true;
   return false;
}
void RequestStop() {
   { std::lock_guard lock(g_stopMutex); g_stop = true; }
   g_stopSignal.notify_all();
}
void WaitForStop() {
   std::signal(SIGINT, [](int) { RequestStop(); });
   std::signal(SIGTERM, [](int) { RequestStop(); });
   std::unique_lock lock(g_stopMutex);
   g_stopSignal.wait(lock, [] { return g_stop; });
}
// Written through a temporary file so readers never see a partial URL.
void WriteSession(const fs::path& path, const std::string& url) {
   std::error_code ignored;
   const auto temp = path.parent_path() / (path.filename().string() + ".tmp");
   { std::ofstream out(temp, std::ios::binary | std::ios::trunc); out << url; }
   fs::permissions(temp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ignored);
   fs::rename(temp, path);
}
// Hands the window of an already running Viewer to the user instead of opening a second one.
bool ShowRunningInstance(const fs::path& session) {
   std::ifstream in(session, std::ios::binary);
   std::string url((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
   const auto hash = url.find("#token=");
   if (!url.starts_with("http://") || hash == std::string::npos) return false;
   const auto slash = url.find('/', 7);
   httplib::Client client("http://" + url.substr(7, slash - 7));
   client.set_connection_timeout(2);
   const auto result = client.Post("/api/show-window", {{"X-ScoreTracker-Token", url.substr(hash + 7)}}, "", "application/json");
   return result && result->status == 200;
}

int Run() {
   const fs::path data = Argument("--data-dir") ? Utf8Path(*Argument("--data-dir")) : DataDirectory();
   const std::string html(reinterpret_cast<const char*>(ScoreTrackerViewerHtml), ScoreTrackerViewerHtmlSize);
   if (Flag("--version")) { std::printf("%s\n", SCORETRACKER_VERSION); return 0; }

   if (Flag("--service")) {
      const auto listen = Argument("--listen").value_or("127.0.0.1:8080");
      const auto colon = listen.rfind(':');
      ServerOptions options {data, html, SCORETRACKER_VERSION};
      options.service = Settings {Argument("--tables-root").value_or("/userdata/roms/vpinball"),
         Argument("--maps-root").value_or(""), Argument("--vpx-root").value_or("/usr/bin/vpinball")};
      options.host = listen.substr(0, colon);
      options.port = colon == std::string::npos ? 8080 : std::stoi(listen.substr(colon + 1));
      Server server(std::move(options));
      std::printf("ScoreTracker: http://%s/\n", listen.c_str());
      std::fflush(stdout);
      WaitForStop();
      return 0;
   }

   fs::create_directories(data);
   const auto session = data / "session.url";
   std::optional<HistoryLock> instance;
   try { instance.emplace(data, std::chrono::milliseconds(0)); }
   catch (const std::exception&) { return ShowRunningInstance(session) ? 0 : 1; }

   if (Flag("--no-open")) {
      ServerOptions options {data, html, SCORETRACKER_VERSION};
      options.hooks.quit = RequestStop;
      Server server(std::move(options));
      WriteSession(session, server.Url());
      std::printf("ScoreTracker: %s\n", server.Url().substr(0, server.Url().find('#')).c_str());
      std::fflush(stdout);
      WaitForStop();
      server.Close();
      std::error_code ignored; fs::remove(session, ignored);
      return 0;
   }

   webview::webview window(false, nullptr);
   window.set_title("VPX ScoreTracker Viewer");
   window.set_size(640, 480, WEBVIEW_HINT_MIN);
   window.set_size(1200, 800, WEBVIEW_HINT_NONE);
   void* native = window.window().value();
   Platform::Maximize(native);
   // Server threads reach the UI through dispatch and wait for its answer.
   const auto onUi = [&window](auto work) {
      using Result = decltype(work());
      auto task = std::make_shared<std::packaged_task<Result()>>(std::move(work));
      auto future = task->get_future();
      window.dispatch([task] { (*task)(); });
      return future.get();
   };
   ServerOptions options {data, html, SCORETRACKER_VERSION};
   options.hooks.choose = [&, native](const std::string& kind, const std::string& start) {
      const std::string title = kind == "vpx" ? "Choose your Visual Pinball installation" : "Choose your VPX tables folder";
      return onUi([&] { return Platform::ChooseFolder(native, title, start); });
   };
   options.hooks.show = [&, native] { window.dispatch([native] { Platform::BringToFront(native); }); };
   options.hooks.reveal = [&](const fs::path& path) { window.dispatch([path] { Platform::Reveal(path); }); };
   options.hooks.open = [&](const std::string& address) { window.dispatch([address] { Platform::OpenUrl(address); }); };
   options.reopen = true;
   options.hooks.quit = [&] { window.dispatch([&window] { window.terminate(); }); };
   Server server(std::move(options));
   WriteSession(session, server.Url());
   window.navigate(server.Url());
   window.run();
   server.Close();
   std::error_code ignored; fs::remove(session, ignored);
   return 0;
}
}

#if defined(_WIN32)
#include <shellapi.h>
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
   int count = 0;
   wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
   for (int i = 1; i < count; ++i) g_args.push_back(PathUtf8(std::filesystem::path(arguments[i])));
   LocalFree(arguments);
   try { return Run(); }
   catch (const std::exception& error) {
      MessageBoxW(nullptr, Utf8Path(error.what()).wstring().c_str(), L"ScoreTracker", MB_ICONERROR);
      return 1;
   }
}
#else
int main(int argc, char** argv) {
   for (int i = 1; i < argc; ++i) g_args.emplace_back(argv[i]);
   try { return Run(); }
   catch (const std::exception& error) {
      std::fprintf(stderr, "ScoreTracker: %s\n", error.what());
      return 1;
   }
}
#endif
