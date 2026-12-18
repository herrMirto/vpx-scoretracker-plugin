// license:GPLv3+
// Read-side of scores.json for the Viewer: discovery, validation and stable-id removal.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>

namespace ScoreTracker::Viewer {
namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

struct Cancelled : std::runtime_error { Cancelled() : std::runtime_error("The operation was aborted") {} };

bool IsWithin(const fs::path& root, const fs::path& path);
// Canonical path of a scores.json inside the tables folder, or throws.
fs::path ResolveSource(const fs::path& tables, const std::string& source);
// Validated Viewer records of one history (throws on unsupported or malformed files).
Json HistoryRecords(const fs::path& path, const std::string& source);
// Breadth-first scan of the tables folder. progress receives sorted snapshots at most every 500 ms.
Json ScanScores(const fs::path& tables, const std::function<void(const Json&)>& progress = {},
   const std::atomic<bool>* cancelled = nullptr);
// SHA-256 of the single (or folder-named) VPX file next to a history; nullopt when none.
std::optional<std::string> HashVpx(const fs::path& tables, const std::string& source);
void RemoveGame(const fs::path& tables, const std::string& source, const std::string& id);
std::string IsoTimestampNow();
}
