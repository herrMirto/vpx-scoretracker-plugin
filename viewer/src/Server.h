// license:GPLv3+
// Loopback HTTP API consumed by the Viewer interface (companion/src).
#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace ScoreTracker::Viewer {
namespace fs = std::filesystem;

struct Settings { std::string tablesRoot, mapsRoot, vpxRoot; };
struct DesktopHooks {
   std::function<std::optional<std::string>(const std::string& kind, const std::string& start)> choose;
   std::function<void()> show;
   std::function<void()> quit;
   std::function<void(const fs::path&)> reveal;
   std::function<void(const std::string& url)> open;
};
struct ServerOptions {
   fs::path data;
   std::string html;
   std::string version;
   std::optional<Settings> service; // Read-only network service instead of the desktop session
   std::string host = "127.0.0.1";
   int port = 0;
   DesktopHooks hooks;
   bool reopen = false; // Open the window again after an update.
};

class Server {
public:
   explicit Server(ServerOptions options);
   ~Server();
   // Address of the interface; desktop sessions carry their token in the fragment.
   const std::string& Url() const;
   void Close();
private:
   struct Impl;
   std::unique_ptr<Impl> m_impl;
};
}
