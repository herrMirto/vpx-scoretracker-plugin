// license:GPLv3+
#include "Nvram.h"
#include "GameRecord.h"
#include "Host.h"
#include "Scores.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <optional>
#include <regex>
#include <stdexcept>

namespace ScoreTracker::Viewer {
namespace {
using MapJson = nlohmann::json;
constexpr double MaxSafeInteger = 9007199254740991.0;

std::string Lower(std::string text) {
   for (char& c : text) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
   return text;
}
// JavaScript Number() coercion, as used by the maps' numeric fields (which may be hex strings).
double JsNumber(const MapJson& value) {
   if (value.is_null()) return 0;
   if (value.is_boolean()) return value.get<bool>() ? 1 : 0;
   if (value.is_number()) return value.get<double>();
   if (!value.is_string()) return NAN;
   std::string text = value.get<std::string>();
   const auto start = text.find_first_not_of(" \t\r\n"), end = text.find_last_not_of(" \t\r\n");
   if (start == std::string::npos) return 0;
   text = text.substr(start, end - start + 1);
   int base = 10;
   if (text.size() > 2 && text[0] == '0') {
      const char prefix = char(text[1] | 0x20);
      base = prefix == 'x' ? 16 : prefix == 'o' ? 8 : prefix == 'b' ? 2 : 10;
   }
   try {
      size_t used = 0;
      if (base != 10) {
         const auto digits = text.substr(2);
         const double number = double(std::stoull(digits, &used, base));
         return used == digits.size() ? number : NAN;
      }
      if (text == "Infinity" || text == "+Infinity") return INFINITY;
      if (text == "-Infinity") return -INFINITY;
      if (text.find_first_not_of("0123456789+-.eE") != std::string::npos) return NAN;
      const double number = std::stod(text, &used);
      return used == text.size() ? number : NAN;
   } catch (...) { return NAN; }
}
double Integer(const MapJson& object, const char* key, double fallback = 0) {
   const double number = object.contains(key) ? JsNumber(object[key]) : fallback;
   if (!std::isfinite(number) || std::trunc(number) != number || std::fabs(number) > MaxSafeInteger)
      throw std::runtime_error("Invalid map address or length");
   return number;
}
MapJson ReadJson(const fs::path& path) {
   std::ifstream in(path, std::ios::binary);
   if (!in) throw std::runtime_error("Cannot read " + PathUtf8(path));
   return MapJson::parse(in);
}
fs::path MapFile(const fs::path& root, const std::string& name) {
   const auto path = fs::canonical(root / Utf8Path(name));
   if (!IsWithin(root, path)) throw std::runtime_error("Map file is outside the maps folder");
   return path;
}
std::vector<std::string> CodePoints(const std::string& text) {
   std::vector<std::string> points;
   for (size_t i = 0; i < text.size();) {
      const auto lead = uint8_t(text[i]);
      const size_t size = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 1;
      points.push_back(text.substr(i, size));
      i += size;
   }
   return points;
}
// Code point of a UTF-8 character, to apply the same control-character filter as the TypeScript Viewer.
uint32_t CodePoint(const std::string& c) {
   const auto b = [&](size_t i) { return i < c.size() ? uint32_t(uint8_t(c[i])) : 0u; };
   if (c.empty()) return 0;
   if (b(0) < 0x80) return b(0);
   if ((b(0) >> 5) == 6) return ((b(0) & 0x1f) << 6) | (b(1) & 0x3f);
   if ((b(0) >> 4) == 14) return ((b(0) & 0x0f) << 12) | ((b(1) & 0x3f) << 6) | (b(2) & 0x3f);
   return ((b(0) & 0x07) << 18) | ((b(1) & 0x3f) << 12) | ((b(2) & 0x3f) << 6) | (b(3) & 0x3f);
}
std::string Latin1(uint8_t byte) {
   if (byte < 0x80) return std::string(1, char(byte));
   return {char(0xc0 | (byte >> 6)), char(0x80 | (byte & 0x3f))};
}
std::string TrimJs(const std::string& text) {
   size_t start = 0, end = text.size();
   const auto space = [&](size_t i, bool forward) -> size_t {
      if (forward) {
         if (text[i] == ' ' || (text[i] >= '\t' && text[i] <= '\r')) return 1;
         if (text.compare(i, 2, "\xc2\xa0") == 0) return 2;
      } else {
         if (text[i - 1] == ' ' || (text[i - 1] >= '\t' && text[i - 1] <= '\r')) return 1;
         if (i >= 2 && text.compare(i - 2, 2, "\xc2\xa0") == 0) return 2;
      }
      return 0;
   };
   while (start < end) { const auto n = space(start, true); if (!n) break; start += n; }
   while (end > start) { const auto n = space(end, false); if (!n) break; end -= n; }
   return text.substr(start, end - start);
}
std::string Text(const MapJson& value, const char* key, const std::string& fallback) {
   return value.contains(key) && value[key].is_string() ? value[key].get<std::string>() : fallback;
}
std::optional<fs::path> NewestNvram(const fs::path& root, const std::string& rom) {
   std::optional<fs::path> best;
   fs::file_time_type bestModified{};
   const auto wanted = Lower(rom);
   const std::function<void(const fs::path&, int)> visit = [&](const fs::path& directory, int depth) {
      if (depth >= 6) return;
      for (const auto& entry : fs::directory_iterator(directory)) {
         if (entry.is_symlink()) continue;
         if (entry.is_directory()) { visit(entry.path(), depth + 1); continue; }
         if (!entry.is_regular_file() || Lower(PathUtf8(entry.path().extension())) != ".nv") continue;
         const auto stem = PathUtf8(entry.path().stem());
         if (Lower(stem.substr(0, stem.find('-'))) != wanted) continue;
         const auto modified = entry.last_write_time();
         if (!best || modified > bestModified) { best = entry.path(); bestModified = modified; }
      }
   };
   visit(root, 0);
   return best;
}
}

NvramContext LoadMap(const fs::path& maps, const std::string& rom) {
   const auto root = fs::canonical(maps);
   const auto index = ReadJson(MapFile(root, "index.json"));
   if (!index.is_object() || !index.contains(rom) || !index[rom].is_string()) throw std::runtime_error("No NVRAM map is available for " + rom);
   NvramContext context;
   context.map = ReadJson(MapFile(root, index[rom].get<std::string>()));
   if (!context.map.is_object() || !context.map.contains("_metadata") || !context.map["_metadata"].is_object())
      throw std::runtime_error("Map has no _metadata");
   const auto& metadata = context.map["_metadata"];
   MapJson platform = MapJson::object();
   if (metadata.contains("platform") && metadata["platform"].is_string() && !metadata["platform"].get<std::string>().empty())
      platform = ReadJson(MapFile(root, "platforms/" + metadata["platform"].get<std::string>() + ".json"));
   double fileBase = 0;
   if (platform.is_object() && platform.contains("memory_layout") && platform["memory_layout"].is_array()) {
      for (const auto& region : platform["memory_layout"]) {
         if (!region.is_object() || region.value("type", MapJson{}) != "nvram") continue;
         const double size = Integer(region, "size");
         if (size < 0) throw std::runtime_error("Invalid NVRAM segment size");
         context.segments.push_back({Integer(region, "address"), size, fileBase, Text(region, "nibble", "both")});
         fileBase += size;
      }
   }
   context.little = platform.is_object() && platform.value("endian", MapJson{}) == "little";
   if (metadata.contains("char_map") && metadata["char_map"].is_string()) {
      context.hasCharMap = !metadata["char_map"].get<std::string>().empty();
      context.charMap = CodePoints(metadata["char_map"].get<std::string>());
   }
   return context;
}

Decoded Decode(const MapJson& value, const NvramContext& context, const std::vector<uint8_t>& data) {
   if (!value.is_object()) return {};
   const double start = Integer(value, "start");
   const double end = value.contains("length") ? start + Integer(value, "length", 1) - 1 : Integer(value, "end", start);
   if (end - start > 1048576) throw std::runtime_error("NVRAM descriptor is too large");
   std::vector<double> addresses;
   if (value.contains("offsets") && value["offsets"].is_array()) {
      for (const auto& address : value["offsets"]) {
         const MapJson wrapper = {{"v", address}};
         addresses.push_back(Integer(wrapper, "v"));
      }
   } else for (double address = start; address <= end; ++address) addresses.push_back(address);
   const std::string own = Text(value, "nibble", "");
   std::string nibble = "both";
   std::vector<uint32_t> raw;
   for (const double address : addresses) {
      const NvramSegment* segment = nullptr;
      for (const auto& s : context.segments) if (address >= s.address && address < s.address + s.size) { segment = &s; break; }
      if (!context.segments.empty() && !segment) return {};
      const double offset = segment ? segment->fileBase + address - segment->address : address;
      if (offset < 0 || offset >= double(data.size())) return {};
      const std::string kind = !own.empty() ? own : segment ? segment->nibble : "both";
      if (raw.empty()) nibble = kind;
      const uint8_t byte = data[size_t(offset)];
      uint32_t result = kind == "low" ? byte & 15u : kind == "high" ? byte >> 4 : byte;
      if (value.contains("mask")) result &= uint32_t(int64_t(Integer(value, "mask")));
      raw.push_back(result);
   }
   const std::string encoding = Text(value, "encoding", "");
   if (encoding == "ch") {
      std::string text;
      const bool terminate = value.value("null", MapJson{}) == "terminate";
      for (const auto byte : raw) {
         if (terminate && byte == 0) break;
         const std::string c = context.hasCharMap ? (byte < context.charMap.size() ? context.charMap[byte] : std::string{}) : Latin1(uint8_t(byte));
         const auto point = CodePoint(c);
         if (!c.empty() && !(point <= 0x1f || (point >= 0x7f && point <= 0x9f))) text += c;
      }
      return TrimJs(text);
   }
   const std::string endian = Text(value, "endian", "");
   if (!endian.empty() ? endian == "little" : context.little) std::reverse(raw.begin(), raw.end());
   double number = 0;
   for (const auto byte : raw) {
      if (encoding == "bcd") {
         number = nibble != "both" ? number * 10 + (byte <= 9 ? byte : 0)
            : number * 100 + ((byte >> 4) <= 9 ? byte >> 4 : 0) * 10 + ((byte & 15) <= 9 ? byte & 15 : 0);
      } else number = number * 256 + byte;
   }
   if (encoding == "bool") number = number != 0 ? 1 : 0;
   const double scale = value.contains("scale") && !value["scale"].is_null() ? JsNumber(value["scale"]) : 1;
   const double shift = value.contains("offset") && !value["offset"].is_null() ? JsNumber(value["offset"]) : 0;
   return std::floor(number * scale + shift + 0.5);
}

nlohmann::ordered_json LoadNvram(const fs::path& tables, const std::string& source, const std::string& rom,
   const fs::path& vpx, const std::string& mapsOverride) {
   static const std::regex valid(R"(^[a-z0-9_]+$)", std::regex::icase);
   if (!std::regex_match(rom, valid)) throw std::runtime_error("Invalid ROM identifier");
   const auto root = fs::canonical(tables);
   const auto path = ResolveSource(root, source);
   const auto context = LoadMap(ResolveMaps(root, source, vpx, mapsOverride), rom);
   auto nvram = NewestNvram(path.parent_path(), rom);
   if (!nvram && path.parent_path() != root) nvram = NewestNvram(root, rom);
   if (!nvram) return nullptr;
   std::ifstream in(*nvram, std::ios::binary);
   const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
   nlohmann::ordered_json scores = nlohmann::ordered_json::array();
   if (context.map.contains("high_scores")) {
      if (!context.map["high_scores"].is_array()) throw std::runtime_error("Map high_scores is not a list");
      for (const auto& entry : context.map["high_scores"]) {
         if (!entry.is_object()) continue;
         const auto initials = entry.contains("initials") ? Decode(entry["initials"], context, data) : Decoded{};
         const auto score = entry.contains("score") ? Decode(entry["score"], context, data) : Decoded{};
         const std::string text = std::holds_alternative<std::string>(initials) ? std::get<std::string>(initials) : "";
         const double points = std::holds_alternative<double>(score) ? std::get<double>(score) : 0;
         if (points <= 0 && text.empty()) continue;
         nlohmann::ordered_json item = {{"label", entry.contains("label") && !entry["label"].is_null() ? entry["label"] : MapJson("High Score")},
            {"shortLabel", entry.contains("short_label") ? entry["short_label"] : MapJson(nullptr)}, {"initials", text}};
         if (std::isfinite(points) && std::fabs(points) <= MaxSafeInteger) item["score"] = int64_t(points);
         else item["score"] = points;
         scores.push_back(std::move(item));
      }
   }
   return {{"rom", rom}, {"highScores", scores}};
}
}
