// license:GPLv3+
// The photo of a finished game: the display's own picture, at the moment it shows the final score.
#pragma once
#include "plugins/ControllerPlugin.h"
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace ScoreTracker {
// What the table's displays showed at one moment. Tables have either a dot matrix or displays made of segments.
struct DisplayScreen {
   struct Segments {
      std::vector<SegElementType> types;
      std::vector<uint8_t> light; // 16 segments per element.
      bool operator==(const Segments&) const = default;
   };
   int64_t time = 0;
   unsigned width = 0, height = 0;
   std::vector<uint8_t> dots; // Linear light, as VPX gives it.
   std::vector<Segments> segments;
   bool Empty() const { return dots.empty() && segments.empty(); }
   bool SamePicture(const DisplayScreen& other) const {
      return width == other.width && height == other.height && dots == other.dots && segments == other.segments;
   }
};
DisplayScreen ReadScreen(const std::vector<DisplaySrcId>& displays, const std::vector<SegSrcId>& segments, uint32_t endpoint, int64_t time);

// Where a screen shows the score. clear is 1-3, higher when no other picture is mixed with it, or 0 if it isn't there.
struct ScoreView {
   unsigned clear = 0, height = 0;
   int left = 0, right = 0, top = 0;
};
ScoreView FindScore(const DisplayScreen& screen, int64_t score);

struct DisplayPhoto {
   std::vector<uint8_t> png;
   int64_t time = 0;
   bool showsScore = false;
};
DisplayPhoto ChoosePhoto(const std::deque<DisplayScreen>& screens, int64_t score, int64_t end);

// Some games show the final score only before the end and others only after the match, so the
// screens of both moments are kept until one is chosen.
class DisplayRecorder {
public:
   static constexpr int64_t Interval = 50, Before = 8000, After = 16000;
   bool Due(int64_t time) const { return screens.empty() || time - last >= Interval; }
   void Add(DisplayScreen screen);
   void Reset() { *this = {}; }
   // The screens from Before until now.
   const std::deque<DisplayScreen>& Screens() const { return screens; }
   // While true, screens are kept for a finished game instead of the last seconds only.
   bool keep = false;
private:
   std::deque<DisplayScreen> screens;
   int64_t last = 0;
};
}
