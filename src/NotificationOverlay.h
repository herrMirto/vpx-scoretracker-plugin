// license:GPLv3+

#pragma once

#include <chrono>
#include <cstdint>

struct SDL_Window;

namespace ScoreTracker
{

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
