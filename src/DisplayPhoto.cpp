// license:GPLv3+
#include "DisplayPhoto.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>

namespace ScoreTracker {
namespace {
uint8_t Byte(float light) { return uint8_t(std::clamp(light, 0.f, 1.f) * 255.f + 0.5f); }

// A digit on a dot matrix: its columns, top to bottom.
struct Glyph {
   int left = 0, right = 0; // right is the first column after it.
   std::vector<uint32_t> columns;
};
struct Dots {
   int width, height;
   std::vector<bool> on;
   bool At(int x, int y) const { return on[size_t(y) * width + x]; }
};
constexpr int MinHeight = 5, MaxHeight = 26;

// Dark areas closed by the digit: none in 1, one in 0, two in 8.
int Holes(const Glyph& glyph, int height) {
   const int w = int(glyph.columns.size()) + 2, h = height + 2;
   std::vector<bool> dark(size_t(w) * h, true);
   for (int x = 1; x < w - 1; ++x)
      for (int y = 1; y < h - 1; ++y)
         if (glyph.columns[x - 1] >> (y - 1) & 1) dark[size_t(y) * w + x] = false;
   int areas = 0;
   std::vector<int> open;
   for (int start = 0; start < w * h; ++start) {
      if (!dark[start]) continue;
      ++areas; dark[start] = false; open.push_back(start);
      while (!open.empty()) {
         const int at = open.back(), x = at % w, y = at / w; open.pop_back();
         const auto visit = [&](int nx, int ny) {
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || !dark[size_t(ny) * w + nx]) return;
            dark[size_t(ny) * w + nx] = false; open.push_back(ny * w + nx);
         };
         visit(x + 1, y); visit(x - 1, y); visit(x, y + 1); visit(x, y - 1);
      }
   }
   return areas - 1;
}
bool PossibleHoles(char digit, int holes) {
   switch (digit) {
   case '0': return holes == 1 || holes == 2; // Some fonts draw a line through it.
   case '4': case '6': case '9': return holes == 0 || holes == 1;
   case '8': return holes == 2;
   default: return holes == 0;
   }
}
// Finds the score among the glyphs of one line without knowing the font: the same digit always has the
// same shape, different digits have different shapes, and each shape has the holes of its digit.
std::optional<std::pair<int, int>> FindInLine(const std::vector<Glyph>& line, int height, const std::string& score) {
   const int n = int(score.size());
   const float reach = std::max(4.f, height * 0.6f), comma = std::max(5.f, reach); // Between digits.
   for (int i = 0; i + n <= int(line.size()); ++i) {
      const auto digit = [&](int k) -> const Glyph& { return line[size_t(i) + k]; };
      const auto wide = [](const Glyph& g) { return g.right - g.left > 1; };
      if (i > 0 && wide(line[i - 1]) && digit(0).left - line[i - 1].right <= reach) continue; // Part of a longer number.
      if (i + n < int(line.size()) && wide(line[i + n]) && line[i + n].left - digit(n - 1).right <= reach) continue;
      bool match = true;
      std::array<const Glyph*, 10> shapes {};
      for (int k = 0; match && k < n; ++k) {
         if (k > 0 && digit(k).left - digit(k - 1).right > comma) match = false;
         auto& shape = shapes[size_t(score[k] - '0')];
         if (!shape) shape = &digit(k);
         else if (shape->columns != digit(k).columns) match = false;
      }
      for (int a = 0; match && a < 10; ++a) {
         if (!shapes[a]) continue;
         for (int b = a + 1; b < 10; ++b)
            if (shapes[b] && shapes[a]->columns == shapes[b]->columns) match = false;
         if (match && !PossibleHoles(char('0' + a), Holes(*shapes[a], height))) match = false;
      }
      if (match) return std::pair {digit(0).left, digit(n - 1).right};
   }
   return std::nullopt;
}
// Digits as connected dots, by their top and height. Works when a digit is next to other drawings.
std::map<std::pair<int, int>, std::vector<Glyph>> ConnectedGlyphs(const Dots& dots) {
   std::map<std::pair<int, int>, std::vector<Glyph>> lines;
   std::vector<bool> seen(dots.on.size());
   std::vector<int> open, found;
   for (int start = 0; start < int(dots.on.size()); ++start) {
      if (!dots.on[start] || seen[start]) continue;
      int left = dots.width, right = 0, top = dots.height, bottom = 0;
      found.clear(); open.assign(1, start); seen[start] = true;
      while (!open.empty()) {
         const int at = open.back(), x = at % dots.width, y = at / dots.width; open.pop_back();
         found.push_back(at);
         left = std::min(left, x); right = std::max(right, x + 1); top = std::min(top, y); bottom = std::max(bottom, y + 1);
         for (int ny = std::max(0, y - 1); ny <= std::min(dots.height - 1, y + 1); ++ny)
            for (int nx = std::max(0, x - 1); nx <= std::min(dots.width - 1, x + 1); ++nx) {
               const int next = ny * dots.width + nx;
               if (dots.on[next] && !seen[next]) { seen[next] = true; open.push_back(next); }
            }
      }
      const int height = bottom - top;
      if (height < MinHeight || height > MaxHeight || right - left > height + 4) continue;
      Glyph glyph {left, right, std::vector<uint32_t>(size_t(right - left))};
      for (const int at : found) glyph.columns[size_t(at % dots.width - left)] |= 1u << (at / dots.width - top);
      lines[{top, height}].push_back(std::move(glyph));
   }
   for (auto& [place, line] : lines) std::sort(line.begin(), line.end(), [](const Glyph& a, const Glyph& b) { return a.left < b.left; });
   return lines;
}
// Digits as columns between empty columns. Works for fonts made of separate dots.
std::vector<Glyph> ColumnGlyphs(const std::vector<uint64_t>& columns, int top, int height) {
   std::vector<Glyph> line;
   Glyph glyph;
   uint32_t all = 0;
   const uint32_t rows = (1u << height) - 1;
   for (int x = 0; x <= int(columns.size()); ++x) {
      const uint32_t column = x < int(columns.size()) ? uint32_t(columns[size_t(x)] >> top) & rows : 0;
      if (column) {
         if (glyph.columns.empty()) glyph.left = x;
         glyph.columns.push_back(column); all |= column;
      } else if (!glyph.columns.empty()) {
         glyph.right = x;
         if ((all & 1) && (all >> (height - 1) & 1)) line.push_back(std::move(glyph)); // Commas don't reach the top.
         glyph = {}; all = 0;
      }
   }
   return line;
}
ScoreView FindOnDots(const DisplayScreen& screen, const std::string& score) {
   const int width = int(screen.width), height = int(screen.height);
   if (height > 64) return {};
   const uint8_t brightest = *std::max_element(screen.dots.begin(), screen.dots.end());
   if (brightest == 0) return {};
   ScoreView view;
   int best = 0;
   std::vector<bool> previous;
   for (const float level : {0.75f, 0.45f, 0.2f}) { // A clear score is the same at every level.
      Dots dots {width, height, std::vector<bool>(screen.dots.size())};
      std::vector<uint64_t> columns(size_t(width), 0);
      for (size_t i = 0; i < screen.dots.size(); ++i)
         if (screen.dots[i] > brightest * level) { dots.on[i] = true; columns[i % width] |= uint64_t(1) << (i / width); }
      if (dots.on == previous) { view.clear += best > 0; continue; }
      best = 0;
      const auto found = [&](std::pair<int, int> place, int top, int h) {
         best = h;
         if (unsigned(h) > view.height) view = {view.clear, unsigned(h), place.first, place.second, top};
      };
      for (const auto& [place, line] : ConnectedGlyphs(dots))
         if (place.second > best)
            if (const auto at = FindInLine(line, place.second, score)) found(*at, place.first, place.second);
      for (int h = std::min(MaxHeight, height); h > std::max(best, MinHeight - 1); --h)
         for (int top = 0; top + h <= height; ++top) {
            const auto line = ColumnGlyphs(columns, top, h);
            if (line.size() < score.size()) continue;
            if (const auto at = FindInLine(line, h, score)) { found(*at, top, h); break; }
         }
      previous = std::move(dots.on);
      view.clear += best > 0;
   }
   return view;
}

// Segments: 0-5 around the digit from the top, clockwise; 6 and 11 the middle; 7 and 15 comma and dot;
// 9 and 13 the vertical in the middle, 8 on displays of 9 segments; the others are diagonals.
constexpr uint8_t Lit = 25;
bool HasComma(SegElementType type) { return type != CTLPI_SEG_LAYOUT_7 && type != CTLPI_SEG_LAYOUT_9 && type != CTLPI_SEG_LAYOUT_14 && type != CTLPI_SEG_LAYOUT_16; }
bool Alphanumeric(SegElementType type) { return type >= CTLPI_SEG_LAYOUT_14; }
char SegmentDigit(SegElementType type, const uint8_t* light) {
   unsigned lit = 0;
   for (unsigned i = 0; i < 16; ++i) if (light[i] > Lit) lit |= 1u << i;
   const unsigned around = lit & 0x3f;
   const bool middle = lit & (Alphanumeric(type) ? 0x840 : 0x40);
   const unsigned others = lit & (Alphanumeric(type) ? 0x7700 : type >= CTLPI_SEG_LAYOUT_9 ? 0x300 : 0);
   if (!lit) return ' ';
   if (others && around == 0 && !middle) return '1';
   if (Alphanumeric(type) && around == 0x3f && !middle) return '0'; // Some fonts draw a line through it.
   if (others) return '?';
   switch (around | (middle ? 0x40 : 0)) {
   case 0x3f: return '0';
   case 0x06: return '1';
   case 0x5b: return '2';
   case 0x4f: return '3';
   case 0x66: return '4';
   case 0x6d: return '5';
   case 0x7c: case 0x7d: return '6';
   case 0x07: case 0x27: return '7';
   case 0x7f: return '8';
   case 0x67: case 0x6f: return '9';
   default: return '?';
   }
}
bool SegmentsShow(const DisplayScreen::Segments& display, const std::string& score) {
   std::string text = " ";
   for (size_t i = 0; i < display.types.size(); ++i) text += SegmentDigit(display.types[i], &display.light[i * 16]);
   text += ' ';
   const auto digit = [](char c) { return c >= '0' && c <= '9'; };
   for (auto at = text.find(score); at != std::string::npos; at = text.find(score, at + 1))
      if (!digit(text[at - 1]) && !digit(text[at + score.size()])) return true;
   return false;
}

// The picture, one byte of light per pixel.
struct Picture {
   unsigned width = 0, height = 0;
   std::vector<uint8_t> light;
   Picture(unsigned w, unsigned h) : width(w), height(h), light(size_t(w) * h) {}
   void Set(int x, int y, uint8_t value) {
      if (x >= 0 && y >= 0 && x < int(width) && y < int(height)) light[size_t(y) * width + x] = std::max(light[size_t(y) * width + x], value);
   }
   void Line(int x0, int y0, int x1, int y1, uint8_t value) {
      const int steps = std::max({std::abs(x1 - x0), std::abs(y1 - y0), 1});
      for (int i = 0; i <= steps; ++i) {
         const int x = x0 + int(std::lround(double(x1 - x0) * i / steps)), y = y0 + int(std::lround(double(y1 - y0) * i / steps));
         Set(x, y, value); Set(x + 1, y, value); Set(x, y + 1, value); Set(x + 1, y + 1, value);
      }
   }
};
constexpr int CellWidth = 15, CellHeight = 22, Gap = 16;
void DrawSegments(Picture& picture, int x, int y, SegElementType type, const uint8_t* light) {
   struct Stroke { int x0, y0, x1, y1; };
   const bool alphanumeric = Alphanumeric(type);
   const std::array<Stroke, 16> strokes {{
      {1, 0, 8, 0}, {9, 1, 9, 7}, {9, 10, 9, 16}, {1, 17, 8, 17}, {0, 10, 0, 16}, {0, 1, 0, 7},
      {1, 8, alphanumeric ? 3 : 8, 8}, {12, 17, 11, 20},
      alphanumeric ? Stroke {2, 2, 3, 6} : Stroke {4, 1, 4, 7}, alphanumeric ? Stroke {4, 1, 4, 7} : Stroke {4, 10, 4, 16},
      {7, 2, 6, 6}, {6, 8, 8, 8}, {6, 11, 7, 15}, {4, 10, 4, 16}, {3, 11, 2, 15}, {12, 17, 12, 17}}};
   for (size_t i = 0; i < strokes.size(); ++i) {
      if (light[i] <= Lit || (i == 7 && !HasComma(type)) || (i == 15 && !HasComma(type))) continue;
      if (!alphanumeric && i > (type >= CTLPI_SEG_LAYOUT_9 ? 9u : 7u)) continue;
      const auto& s = strokes[i];
      picture.Line(x + s.x0, y + s.y0, x + s.x1, y + s.y1, light[i]);
   }
}
Picture Draw(const DisplayScreen& screen) {
   if (!screen.dots.empty()) {
      // Pictures on the website are four times as wide as high, like most displays.
      Picture picture(std::max(screen.width, screen.height * 4), std::max(screen.height, (screen.width + 3) / 4));
      const unsigned left = (picture.width - screen.width) / 2, top = (picture.height - screen.height) / 2;
      for (unsigned y = 0; y < screen.height; ++y)
         std::copy_n(&screen.dots[size_t(y) * screen.width], screen.width, &picture.light[size_t(y + top) * picture.width + left]);
      return picture;
   }
   // Short displays, one per player, go two in a row; long ones have their own row.
   struct Place { const DisplayScreen::Segments* display; int x, y; };
   std::vector<Place> places;
   int x = 0, y = 0, width = 0;
   for (const auto& display : screen.segments) {
      const int wide = int(display.types.size()) * CellWidth;
      if (x > 0 && (x / CellWidth + int(display.types.size()) > 20 || std::count_if(places.begin(), places.end(), [&](const Place& p) { return p.y == y; }) == 2)) { x = 0; y += CellHeight + 6; }
      places.push_back({&display, x, y});
      x += wide + Gap; width = std::max(width, x - Gap);
   }
   const int height = y + CellHeight;
   Picture picture(unsigned(std::max(width + 8, (height + 8) * 4)), unsigned(std::max(height + 8, (width + 8 + 3) / 4)));
   const int left = (int(picture.width) - width) / 2, top = (int(picture.height) - height) / 2;
   for (const auto& place : places)
      for (size_t i = 0; i < place.display->types.size(); ++i)
         DrawSegments(picture, left + place.x + int(i) * CellWidth, top + place.y, place.display->types[i], &place.display->light[i * 16]);
   return picture;
}

// A PNG of 16 shades of orange, without compression: these pictures only have a few kilobytes.
void Put32(std::vector<uint8_t>& out, uint32_t value) { for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(value >> shift)); }
void Chunk(std::vector<uint8_t>& png, const char* name, const std::vector<uint8_t>& data) {
   Put32(png, uint32_t(data.size()));
   const size_t start = png.size();
   png.insert(png.end(), name, name + 4);
   png.insert(png.end(), data.begin(), data.end());
   uint32_t crc = 0xffffffff;
   for (size_t i = start; i < png.size(); ++i) {
      crc ^= png[i];
      for (int bit = 0; bit < 8; ++bit) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
   }
   Put32(png, ~crc);
}
std::vector<uint8_t> Png(const Picture& picture) {
   std::vector<uint8_t> rows;
   for (unsigned y = 0; y < picture.height; ++y) {
      rows.push_back(0);
      for (unsigned x = 0; x < picture.width; x += 2) {
         const auto shade = [&](unsigned at) -> uint8_t {
            if (at >= picture.width) return 0;
            return uint8_t(std::lround(std::pow(picture.light[size_t(y) * picture.width + at] / 255., 1 / 2.2) * 15));
         };
         rows.push_back(uint8_t(shade(x) << 4 | shade(x + 1)));
      }
   }
   std::vector<uint8_t> png {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'}, header, palette, data {0x78, 0x01};
   Put32(header, picture.width); Put32(header, picture.height);
   header.insert(header.end(), {4, 3, 0, 0, 0}); // 4 bits per pixel, with a palette.
   for (int i = 0; i < 16; ++i) palette.insert(palette.end(), {uint8_t(i * 17), uint8_t(i * 17 * 0.55), uint8_t(i)});
   uint32_t a = 1, b = 0;
   for (const uint8_t byte : rows) { a = (a + byte) % 65521; b = (b + a) % 65521; }
   for (size_t at = 0; at < rows.size();) {
      const size_t size = std::min<size_t>(rows.size() - at, 65535);
      data.push_back(at + size == rows.size());
      data.insert(data.end(), {uint8_t(size), uint8_t(size >> 8), uint8_t(~size), uint8_t(~size >> 8)});
      data.insert(data.end(), rows.begin() + std::ptrdiff_t(at), rows.begin() + std::ptrdiff_t(at + size));
      at += size;
   }
   Put32(data, b << 16 | a);
   Chunk(png, "IHDR", header); Chunk(png, "PLTE", palette); Chunk(png, "IDAT", data); Chunk(png, "IEND", {});
   return png;
}
}

DisplayScreen ReadScreen(const std::vector<DisplaySrcId>& displays, const std::vector<SegSrcId>& segments, uint32_t endpoint, int64_t time) {
   DisplayScreen screen;
   screen.time = time;
   // The machine's own display: colorized and enlarged versions of it come from other plugins.
   const DisplaySrcId* dots = nullptr;
   for (const auto& display : displays)
      if (display.id.endpointId == endpoint && display.overrideId.id == 0 && display.frameFormat == CTLPI_DISPLAY_FORMAT_LUM32F && display.GetRenderFrame
         && (!dots || display.width * display.height > dots->width * dots->height)) dots = &display;
   if (dots) {
      const auto frame = dots->GetRenderFrame(dots->callContext);
      if (!frame.frame) return screen;
      const auto* light = static_cast<const float*>(frame.frame);
      screen.width = dots->width; screen.height = dots->height;
      screen.dots.resize(size_t(dots->width) * dots->height);
      std::transform(light, light + screen.dots.size(), screen.dots.begin(), Byte);
      return screen;
   }
   for (const auto& display : segments) {
      if (display.id.endpointId != endpoint || !display.GetState || display.nElements == 0 || display.nElements > CTLPI_SEG_MAX_DISP_ELEMENTS) continue;
      const auto state = display.GetState(display.callContext);
      if (!state.frame) continue;
      auto& copy = screen.segments.emplace_back();
      copy.types.assign(display.elementType, display.elementType + display.nElements);
      copy.light.resize(size_t(display.nElements) * 16);
      std::transform(state.frame, state.frame + copy.light.size(), copy.light.begin(), Byte);
      for (unsigned i = 0; i < display.nElements; ++i) {
         if (display.elementType[i] != CTLPI_SEG_LAYOUT_16) continue;
         // Two segments at the top and two at the bottom: put them in the order of the others.
         auto* light = &copy.light[size_t(i) * 16];
         const std::vector<uint8_t> own(light, light + 16);
         light[0] = std::max(own[0], own[1]); light[1] = own[2]; light[2] = own[3]; light[3] = std::max(own[4], own[5]);
         light[4] = own[6]; light[5] = own[7]; light[6] = own[15]; light[7] = light[15] = 0;
      }
   }
   return screen;
}

ScoreView FindScore(const DisplayScreen& screen, int64_t score) {
   if (score < 100) return {}; // Too short to tell it from the ball number or the credits.
   const auto digits = std::to_string(score);
   if (!screen.dots.empty()) return FindOnDots(screen, digits);
   return std::any_of(screen.segments.begin(), screen.segments.end(), [&](const auto& display) { return SegmentsShow(display, digits); })
      ? ScoreView {1, 1, 0, 0, 0} : ScoreView {};
}

DisplayPhoto ChoosePhoto(const std::deque<DisplayScreen>& screens, int64_t score, int64_t end) {
   // The score didn't change or move between two screens. The rest of the picture may be moving.
   const auto sameScore = [&](const ScoreView& view, size_t a, size_t b) {
      if (b >= screens.size() || screens[a].width != screens[b].width || screens[a].height != screens[b].height) return false;
      for (int y = view.top; y < view.top + int(view.height); ++y)
         for (int x = view.left; x < view.right; ++x) {
            const size_t at = size_t(y) * screens[a].width + size_t(x);
            if (std::abs(screens[a].dots[at] - screens[b].dots[at]) > 16) return false;
         }
      return true;
   };
   const DisplayScreen* best = nullptr;
   std::array<int64_t, 5> rank {};
   for (size_t i = 0; i < screens.size(); ++i) {
      const auto view = FindScore(screens[i], score);
      if (!view.clear) continue;
      const bool lasting = i + 1 == screens.size() || screens[i + 1].time - screens[i].time >= 3 * DisplayRecorder::Interval;
      const bool still = lasting || screens[i].dots.empty() || sameScore(view, i, i + 1) || sameScore(view, i, i - 1);
      const std::array<int64_t, 5> now {still, view.clear, view.height, lasting, -std::abs(screens[i].time - end)};
      if (!best || now > rank) { best = &screens[i]; rank = now; }
   }
   const bool showsScore = best;
   if (!best) // No screen shows the score: the one at the end of the game.
      for (const auto& screen : screens) if (screen.time <= end || !best) best = &screen;
   if (!best) return {};
   return {Png(Draw(*best)), best->time, showsScore};
}

void DisplayRecorder::Add(DisplayScreen screen) {
   last = screen.time;
   if (screen.Empty()) return;
   if (screens.empty() || !screen.SamePicture(screens.back())) screens.push_back(std::move(screen));
   if (keep) return;
   // The screen before the limit is still the one shown at the limit.
   while (screens.size() > 1 && screens[1].time < last - Before) screens.pop_front();
}
}
