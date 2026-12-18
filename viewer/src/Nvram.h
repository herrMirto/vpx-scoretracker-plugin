// license:GPLv3+
// Read-only decoding of PinMAME NVRAM high scores through pinmame-nvram-maps.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>
#include <nlohmann/json.hpp>

namespace ScoreTracker::Viewer {
namespace fs = std::filesystem;

struct NvramSegment { double address; double size; double fileBase; std::string nibble; };
struct NvramContext {
   nlohmann::json map;
   std::vector<NvramSegment> segments;
   bool little = false;
   bool hasCharMap = false;
   std::vector<std::string> charMap; // UTF-8 code points
};
using Decoded = std::variant<std::monostate, double, std::string>;

NvramContext LoadMap(const fs::path& maps, const std::string& rom);
Decoded Decode(const nlohmann::json& value, const NvramContext& context, const std::vector<uint8_t>& data);
// {rom, highScores} or null when no NVRAM file of the ROM exists yet.
nlohmann::ordered_json LoadNvram(const fs::path& tables, const std::string& source, const std::string& rom,
   const fs::path& vpx, const std::string& mapsOverride = {});
}
