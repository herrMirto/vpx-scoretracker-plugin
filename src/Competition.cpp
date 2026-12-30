// license:GPLv3+
#include "Competition.h"
#include "HistoryFile.h"
#include "Http.h"
#include "OnlineSync.h"
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace ScoreTracker {
namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;
namespace {
std::string Text(const Json& object, const char* key) {
   return object.contains(key) && object[key].is_string() ? object[key].get<std::string>() : std::string{};
}
std::vector<fs::path> Files(const fs::path& data, const char* extension) {
   std::vector<fs::path> files;
   std::error_code error;
   for (fs::directory_iterator it(data / "competition", error), end; !error && it != end; it.increment(error))
      if (it->path().extension() == extension) files.push_back(it->path());
   return files;
}
Json Read(const fs::path& path) {
   try {
      auto saved = ReadJsonFile(path);
      return saved.is_object() ? saved : Json(nullptr);
   } catch (const std::exception&) { return nullptr; } // Missing or damaged: the game is still a normal one.
}
}
std::vector<Competition> ActiveCompetitions(const fs::path& data) {
   const auto player = LoadPlayer(data);
   std::vector<Competition> active;
   if (!player.enabled || !player.competition) return active;
   const auto known = data / "online" / "competitions.json";
   Json list;
   try {
      const auto response = HttpGet(SiteUrl() + "/api/v1/competitions");
      if (response.status != 200) throw std::runtime_error("The website answered with error " + std::to_string(response.status));
      list = Json::parse(response.body);
      AtomicWrite(known, list);
   } catch (const std::exception&) {
      if (!fs::exists(known)) throw;
      list = ReadJsonFile(known);
   }
   for (const auto& found : list)
      active.push_back({Text(found, "rom"), Text(found, "vpx_hash"), found.at("rom_zips").get<std::vector<std::string>>()});
   return active;
}
fs::path CompetitionFile(const fs::path& data, const std::string& game, const char* extension) {
   return data / "competition" / (game + extension);
}
void SaveCompetitionEntry(const fs::path& data, const std::string& game, const std::vector<std::string>& romCodes) {
   fs::create_directories(data / "competition");
   AtomicWrite(CompetitionFile(data, game, ".json"), Json{{"rom_codes", romCodes}});
}
Json CompetitionEntry(const fs::path& data, const std::string& game) {
   const auto file = CompetitionFile(data, game, ".json");
   std::error_code error;
   if (!fs::exists(file, error)) return nullptr;
   auto entry = Read(file);
   return entry.contains("rom_codes") ? entry : Json(nullptr);
}
void SaveCompetitionAnswer(const fs::path& data, const std::string& game, const Json& answer) {
   AtomicWrite(CompetitionFile(data, game, ".json"), answer.is_object() ? answer : Json{{"counted", nullptr}});
}
Json CompetitionAnswers(const fs::path& data) {
   Json answers = Json::object();
   for (const auto& file : Files(data, ".json"))
      if (auto saved = Read(file); saved.contains("counted") && saved["counted"].is_boolean()) answers[file.stem().string()] = std::move(saved);
   return answers;
}
void SendPhotos(const fs::path& data, const std::string& key) {
   for (const auto& photo : Files(data, ".png")) {
      const auto game = photo.stem().string();
      const auto saved = Read(CompetitionFile(data, game, ".json"));
      if (!saved.contains("counted")) continue; // The game wasn't sent yet.
      if (saved["counted"] == true) {
         std::ifstream file(photo, std::ios::binary);
         const std::string png {std::istreambuf_iterator<char>(file), {}};
         const auto status = HttpPost(SiteUrl() + "/api/v1/games/" + game + "/photo", key, png, "image/png").status;
         // Any other answer is final: the photo was saved, or it came too late.
         if (status == 429 || status >= 500) throw std::runtime_error("The website answered with error " + std::to_string(status));
      }
      std::error_code error;
      fs::remove(photo, error);
   }
}
void ForgetCompetitionGame(const fs::path& data, const std::string& game) {
   std::error_code error;
   for (const char* extension : {".json", ".png"}) fs::remove(CompetitionFile(data, game, extension), error);
}
}
