// license:GPLv3+
// Competition mode: what this computer keeps about competition games, one file per game in <data>/competition.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace ScoreTracker {
// An active competition, as the website describes it. Tables without a ROM are recognized by their file.
struct Competition {
   std::string rom, vpxHash;
   std::vector<std::string> romZips; // The ZIPs that can have the ROM's files.
};
// Empty while Online Sync or competition mode is off. Without a connection it is the last known list,
// because games can still be sent later.
std::vector<Competition> ActiveCompetitions(const std::filesystem::path& data);

std::filesystem::path CompetitionFile(const std::filesystem::path& data, const std::string& game, const char* extension);
// The proof the website asks for. It is written before the game, so the game is never sent without it.
void SaveCompetitionEntry(const std::filesystem::path& data, const std::string& game, const std::vector<std::string>& romCodes);
// Null when the game isn't waiting to be sent to a competition.
nlohmann::ordered_json CompetitionEntry(const std::filesystem::path& data, const std::string& game);
// The website's answer takes the place of the entry; null when there was no competition after all.
void SaveCompetitionAnswer(const std::filesystem::path& data, const std::string& game, const nlohmann::ordered_json& answer);
// Game id -> {id, counted, reason}, for the Viewer.
nlohmann::ordered_json CompetitionAnswers(const std::filesystem::path& data);
void SendPhotos(const std::filesystem::path& data, const std::string& key);
void ForgetCompetitionGame(const std::filesystem::path& data, const std::string& game);
}
