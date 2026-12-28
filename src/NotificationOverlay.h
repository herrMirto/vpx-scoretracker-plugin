// license:GPLv3+

#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

struct SDL_Window;

namespace ScoreTracker
{

// VPX names the playfield window after the table ("Table - Visual Pinball"), except in
// its frontend and in older builds, where it is "Visual Pinball Player".
inline bool IsPlayfieldTitle(std::string_view title)
{
   return title == "Visual Pinball Player" || title.ends_with(" - Visual Pinball");
}

class NotificationOverlay final
{
public:
   bool ShowScoreSaved();
   void Update();
   void Hide();

private:
   static SDL_Window* FindPlayfieldWindow();
   static bool Draw(SDL_Window* window);

   uint32_t m_windowId = 0;
   std::chrono::steady_clock::time_point m_expiresAt{};
};

}
