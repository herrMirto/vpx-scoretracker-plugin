// license:GPLv3+
// Durable scores.json primitives shared by the plugin writer and the Viewer.
#pragma once
#include <chrono>
#include <filesystem>
#include <optional>
#include <nlohmann/json.hpp>

namespace ScoreTracker {
// The OS lock on <directory>/.scoretracker.lock serializes every history writer.
// Without a timeout the constructor blocks; with one it throws once it expires.
class HistoryLock {
public:
   explicit HistoryLock(const std::filesystem::path& directory,
      std::optional<std::chrono::milliseconds> timeout = std::nullopt);
   ~HistoryLock();
   HistoryLock(const HistoryLock&) = delete;
   HistoryLock& operator=(const HistoryLock&) = delete;
private:
#ifdef _WIN32
   void* m_handle = nullptr;
#else
   int m_fd = -1;
#endif
};
void SyncDirectory(const std::filesystem::path& path);
// Writes pretty-printed JSON through a flushed temporary file and an atomic rename.
void AtomicWrite(const std::filesystem::path& target, const nlohmann::ordered_json& document);
// Parses a JSON file, refusing duplicate object keys.
nlohmann::ordered_json ReadJsonFile(const std::filesystem::path& path);
}
