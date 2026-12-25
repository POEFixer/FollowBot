// InputHook.h - user-activity detection for the "pause while I play" gate
// (design §5, input hook thread).
//
// A thread with WH_MOUSE_LL + WH_KEYBOARD_LL hooks and a message loop. It
// counts only NON-injected events (LLMHF_INJECTED / LLKHF_INJECTED clear: the
// bot's own SendInput never counts) while the game window is in front. A key or
// button that is simply held counts for as long as it is held (HeldInput.h): a timer
// of the hook thread stamps meanwhile, and runs only then. It never blocks or
// swallows input: every event of the PC waits for the callback, which only stamps
// and passes it on. Only one monitor may run per process (the hook procedures are
// global); a second Start() fails.
#pragma once

#include "HeldInput.h"
#include "MouseMoveFilter.h"

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace fb {

class UserActivityMonitor {
public:
    UserActivityMonitor() = default;
    ~UserActivityMonitor() { Stop(); }
    UserActivityMonitor(const UserActivityMonitor&) = delete;
    UserActivityMonitor& operator=(const UserActivityMonitor&) = delete;

    bool Start();
    void Stop();
    bool Running() const { return m_running.load(); }

    // The game window whose foreground state gates counting (any thread).
    void SetGameWindow(HWND game) { m_game.store(reinterpret_cast<uintptr_t>(game)); }

    // steady ms (fb::NowMs) of the last user event while the game was in front; 0 = none.
    uint64_t LastActivityMs() const { return m_lastActivityMs.load(); }
    // The user did something the hook could not see (it was not running).
    void NoteNow() { Stamp(); }

private:
    static LRESULT CALLBACK MouseProc(int code, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK KeyboardProc(int code, WPARAM wp, LPARAM lp);
    void ThreadMain();
    void Stamp();
    // Hook thread only: a physical press (release) of a key or button, and the timer while one is held.
    void NoteDown(int vk);
    void WatchHeld();
    bool NoteUp(int vk) { return m_held.OnUp(vk); }
    void OnHoldTimer();
    bool GameInFront() const;

    std::thread           m_thread;
    std::atomic<bool>     m_running{false};
    std::atomic<bool>     m_exited{false};
    std::atomic<DWORD>    m_threadId{0};
    std::atomic<uintptr_t> m_game{0};
    std::atomic<uint64_t> m_lastActivityMs{0};
    MouseMoveFilter       m_moves;   // hook thread only, like the two below
    HeldInput             m_held;
    UINT_PTR              m_holdTimer = 0;   // 0 = nothing held
};

}  // namespace fb
