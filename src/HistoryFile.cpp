// license:GPLv3+
#include "HistoryFile.h"
#include "GameRecord.h"
#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace ScoreTracker {
namespace fs = std::filesystem;

HistoryLock::HistoryLock(const fs::path& directory, std::optional<std::chrono::milliseconds> timeout) {
   const auto deadline = std::chrono::steady_clock::now() + timeout.value_or(std::chrono::milliseconds(0));
   const auto wait = [&] {
      if (std::chrono::steady_clock::now() >= deadline) return false;
      std::this_thread::sleep_for(std::chrono::milliseconds(25));
      return true;
   };
#ifdef _WIN32
   HANDLE handle = CreateFileW((directory / ".scoretracker.lock").c_str(), GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
   if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open history lock");
   const DWORD flags = LOCKFILE_EXCLUSIVE_LOCK | (timeout ? LOCKFILE_FAIL_IMMEDIATELY : 0);
   while (true) {
      OVERLAPPED overlap{};
      if (LockFileEx(handle, flags, 0, 1, 0, &overlap)) break;
      if (timeout && GetLastError() == ERROR_LOCK_VIOLATION && wait()) continue;
      CloseHandle(handle);
      throw std::runtime_error(timeout ? "History is busy; try again" : "Cannot lock history");
   }
   m_handle = handle;
#else
   m_fd = open((directory / ".scoretracker.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
   if (m_fd < 0) throw std::system_error(errno, std::generic_category(), "Cannot open history lock");
   while (flock(m_fd, LOCK_EX | (timeout ? LOCK_NB : 0)) != 0) {
      const int error = errno;
      if (error == EINTR || (timeout && error == EWOULDBLOCK && wait())) continue;
      close(m_fd); m_fd = -1;
      if (timeout && error == EWOULDBLOCK) throw std::runtime_error("History is busy; try again");
      throw std::system_error(error, std::generic_category(), "Cannot lock history");
   }
#endif
}

HistoryLock::~HistoryLock() {
#ifdef _WIN32
   if (m_handle) CloseHandle(static_cast<HANDLE>(m_handle));
#else
   if (m_fd >= 0) { flock(m_fd, LOCK_UN); close(m_fd); }
#endif
}

void SyncDirectory(const fs::path& path) {
#ifndef _WIN32
   const int fd = open(path.c_str(), O_RDONLY);
   if (fd < 0) throw std::system_error(errno, std::generic_category(), "Cannot open history directory");
   const int result = fsync(fd), error = errno;
   close(fd);
   if (result != 0) throw std::system_error(error, std::generic_category(), "Cannot sync history directory");
#else
   (void)path;
#endif
}

void AtomicWrite(const fs::path& target, const nlohmann::ordered_json& document) {
   const auto temp = target.parent_path() / (target.filename().string() + "." + NewGameId() + ".tmp");
   const std::string bytes = document.dump(2) + '\n';
   try {
#ifdef _WIN32
      HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create temporary history");
      size_t offset = 0;
      bool good = true;
      while (offset < bytes.size()) {
         DWORD written = 0;
         const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, 1024 * 1024));
         if (!WriteFile(file, bytes.data() + offset, chunk, &written, nullptr) || written == 0) { good = false; break; }
         offset += written;
      }
      good = good && FlushFileBuffers(file);
      const bool closed = CloseHandle(file);
      if (!good || !closed) throw std::runtime_error("Cannot flush temporary history");
      if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
         throw std::runtime_error("Cannot replace history");
#else
      const int fd = open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
      if (fd < 0) throw std::system_error(errno, std::generic_category(), "Cannot create temporary history");
      size_t offset = 0;
      int error = 0;
      while (offset < bytes.size()) {
         const auto written = write(fd, bytes.data() + offset, bytes.size() - offset);
         if (written < 0 && errno == EINTR) continue;
         if (written <= 0) { error = written < 0 ? errno : EIO; break; }
         offset += size_t(written);
      }
      if (error == 0 && fsync(fd) != 0) error = errno;
      if (close(fd) != 0 && error == 0) error = errno;
      if (error) throw std::system_error(error, std::generic_category(), "Cannot flush temporary history");
      fs::rename(temp, target);
      SyncDirectory(target.parent_path());
#endif
   } catch (...) {
      std::error_code ignored; fs::remove(temp, ignored);
      throw;
   }
}

nlohmann::ordered_json ReadJsonFile(const fs::path& path) {
   using Json = nlohmann::ordered_json;
   std::ifstream in(path, std::ios::binary);
   if (!in) throw std::runtime_error("Cannot read " + PathUtf8(path));
   bool duplicate = false;
   std::vector<std::set<std::string>> objects;
   auto value = Json::parse(in, [&](int, Json::parse_event_t event, Json& parsed) {
      if (event == Json::parse_event_t::object_start) objects.emplace_back();
      else if (event == Json::parse_event_t::object_end) objects.pop_back();
      else if (event == Json::parse_event_t::key && !objects.back().insert(parsed.get<std::string>()).second) duplicate = true;
      return true;
   });
   if (duplicate) throw std::runtime_error("Duplicate JSON keys; original preserved");
   return value;
}
}
