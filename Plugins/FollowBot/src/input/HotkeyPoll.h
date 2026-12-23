// HotkeyPoll.h - one frame's read of the plugin's hotkeys.
//
// A hotkey counts while its key reads as down. The Pause key is different: the
// keyboard sends its press and its release together, so a frame hardly ever sees it
// down. For that key a press since the last read counts too. The system keeps that
// mark until somebody reads it, so Read() takes it every frame, also while the
// hotkeys are not listened to: a press made in another window, or to bind the key in
// the menu, must not count later.
#pragma once

#include "Win32Input.h"

namespace fb {

class HotkeyPoll {
public:
    // Once per frame. `listen` = the game or the overlay is in front and no key is
    // being bound. `waitReleaseVk` = a key just bound: not a hotkey before it reads as
    // released once (set to 0 then).
    static HotkeyPoll Read(bool listen, int& waitReleaseVk) {
        HotkeyPoll p;
        p.m_pause = win::PollKey(VK_PAUSE);
        p.m_listen = listen;
        p.m_justBoundVk = waitReleaseVk;
        if (waitReleaseVk != 0 && !win::IsKeyDown(waitReleaseVk)) waitReleaseVk = 0;
        return p;
    }

    bool Down(int vk) const {
        if (vk == 0 || !m_listen || vk == m_justBoundVk) return false;
        return vk == VK_PAUSE ? m_pause.down || m_pause.pressed : win::IsKeyDown(vk);
    }

private:
    win::KeyPoll m_pause;
    bool         m_listen = false;
    int          m_justBoundVk = 0;
};

}  // namespace fb
