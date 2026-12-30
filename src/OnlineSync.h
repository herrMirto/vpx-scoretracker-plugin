// license:GPLv3+
// Online Sync: sends finished games to the website. Shared by the plugin and the Viewer.
#pragma once
#include <atomic>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ScoreTracker {
// ScoreTracker's own folder for this user: the Viewer's settings and the online player.
std::filesystem::path DataDirectory();
std::string SiteUrl();

// The secret key identifies this installation on the website; the public id is derived from it.
// The website chooses the username, so it is empty until the first games are sent.
struct OnlinePlayer { std::string key, initials, username; bool enabled = false, competition = false; };
// Creates the player, with sync off, the first time.
OnlinePlayer LoadPlayer(const std::filesystem::path& data);
OnlinePlayer SavePlayer(const std::filesystem::path& data, bool enabled, const std::string& initials,
   std::optional<bool> competition = std::nullopt); // Without a value it stays as it is.
std::string PlayerId(const std::string& key);

struct SyncResult {
   std::map<std::string, std::string> games; // Game id -> empty when synced, else why the website refused it.
   std::string error; // Why the remaining games were not sent; they are kept for the next time.
};
// Sends the games of these scores.json files that were not sent yet and marks them there.
// Does nothing while sync is off. stop ends it after the current request, so a game finished
// right before closing VPX is still sent. The photos of competition games go after the games. sendPlayer also updates the initials when there is no game to send.
SyncResult SyncGames(const std::filesystem::path& data, const std::vector<std::filesystem::path>& histories,
   const std::atomic<bool>& stop, bool sendPlayer = false);
}
