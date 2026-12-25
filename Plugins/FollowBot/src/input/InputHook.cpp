// InputHook.cpp - see InputHook.h.
#include "InputHook.h"

#include "../common/Clock.h"
#include "Win32Input.h"

namespace fb {

namespace {
std::atomic<UserActivityMonitor*> g_monitor{nullptr};

// Mouse movement within this many pixels does not count (jitter of a resting mouse, MouseMoveFilter.h).
constexpr int kMoveThresholdPx = 3;

// The button a mouse message is about (0 = a move or the wheel) and whether it went down.
int ButtonOf(WPARAM message, DWORD mouseData, bool& down) {
    down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN;
    switch (message) {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: return VK_LBUTTON;
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: return VK_RBUTTON;
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: return VK_MBUTTON;
        case WM_XBUTTONDOWN: case WM_XBUTTONUP: return HIWORD(mouseData) == XBUTTON2 ? VK_XBUTTON2 : VK_XBUTTON1;
        default: return 0;
    }
}

// What Windows reports now. Left and right may be swapped in its settings: either counts for both.
bool ReadsDown(int vk) {
    if (vk == VK_LBUTTON || vk == VK_RBUTTON) return win::IsKeyDown(VK_LBUTTON) || win::IsKeyDown(VK_RBUTTON);
    return win::IsKeyDown(vk);
}
}  // namespace

bool UserActivityMonitor::Start() {
    if (m_running.load()) return true;
    UserActivityMonitor* expected = nullptr;
    if (!g_monitor.compare_exchange_strong(expected, this)) return false;
    m_running.store(true);
    m_exited.store(false);
    m_thread = std::thread(&UserActivityMonitor::ThreadMain, this);
    return true;
}

void UserActivityMonitor::Stop() {
    if (!m_running.exchange(false)) return;
    // The loop may not have published its id yet: retry until it has or exited.
    for (int i = 0; i < 200 && m_thread.joinable() && !m_exited.load(); ++i) {
        const DWORD id = m_threadId.load();
        if (id != 0 && ::PostThreadMessageW(id, WM_QUIT, 0, 0)) break;
        ::Sleep(5);
    }
    if (m_thread.joinable()) m_thread.join();
    m_threadId.store(0);
    UserActivityMonitor* self = this;
    g_monitor.compare_exchange_strong(self, nullptr);
}

bool UserActivityMonitor::GameInFront() const {
    const HWND game = reinterpret_cast<HWND>(m_game.load());
    return game && ::GetForegroundWindow() == game;
}

void UserActivityMonitor::Stamp() { m_lastActivityMs.store(NowMs()); }

void UserActivityMonitor::NoteDown(int vk) {
    m_held.OnDown(vk);
    WatchHeld();
}

void UserActivityMonitor::WatchHeld() {
    if (m_holdTimer == 0) m_holdTimer = ::SetTimer(nullptr, 0, HeldInput::kTickMs, nullptr);
}

void UserActivityMonitor::OnHoldTimer() {
    if (!m_held.StillHeld(NowMs(), ReadsDown)) {
        ::KillTimer(nullptr, m_holdTimer);
        m_holdTimer = 0;
    } else if (GameInFront()) {
        Stamp();
    }
}

LRESULT CALLBACK UserActivityMonitor::MouseProc(int code, WPARAM wp, LPARAM lp) {
    UserActivityMonitor* self = g_monitor.load();
    if (code == HC_ACTION && self && lp) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if ((ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED)) != 0) {
            // The bot (or another plugin) moved the cursor: a physical event after it
            // starts from there.
            self->m_moves.OnInjected(ms->pt.x, ms->pt.y);
        } else {
            // The filter and the held buttons follow the mouse in every window; only the game counts.
            const uint64_t now = NowMs();
            self->m_held.OnEvent(now);
            bool down = false;
            if (const int vk = ButtonOf(wp, ms->mouseData, down)) {
                if (down) self->NoteDown(vk);
                else self->NoteUp(vk);
            }
            const bool acted = wp != WM_MOUSEMOVE ||
                               self->m_moves.OnPhysical(ms->pt.x, ms->pt.y, now, kMoveThresholdPx);
            if (acted && self->GameInFront()) self->Stamp();
        }
    }
    return ::CallNextHookEx(nullptr, code, wp, lp);
}

LRESULT CALLBACK UserActivityMonitor::KeyboardProc(int code, WPARAM wp, LPARAM lp) {
    UserActivityMonitor* self = g_monitor.load();
    if (code == HC_ACTION && self && lp) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        if ((kb->flags & (LLKHF_INJECTED | LLKHF_LOWER_IL_INJECTED)) == 0) {
            const int vk = static_cast<int>(kb->vkCode);
            self->m_held.OnEvent(NowMs());
            bool acted = true;
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) self->NoteDown(vk);
            else acted = self->NoteUp(vk);   // the pause runs from letting go
            if (acted && self->GameInFront()) self->Stamp();
        }
    }
    return ::CallNextHookEx(nullptr, code, wp, lp);
}

void UserActivityMonitor::ThreadMain() {
    // Create the message queue before publishing the id (PostThreadMessage needs it).
    MSG msg;
    ::PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    m_threadId.store(::GetCurrentThreadId());
    m_moves = MouseMoveFilter{};   // where the cursor was the last time says nothing now
    m_held.Clear();
    m_holdTimer = 0;
    HINSTANCE mod = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&UserActivityMonitor::MouseProc), &mod);
    HHOOK mouse = ::SetWindowsHookExW(WH_MOUSE_LL, &UserActivityMonitor::MouseProc, mod, 0);
    HHOOK keyboard = ::SetWindowsHookExW(WH_KEYBOARD_LL, &UserActivityMonitor::KeyboardProc, mod, 0);
    // A button or key you held before the hooks were there: only its release would be reported. (What changes
    // during this look is not lost: its event waits for the message loop.) The Pause key never reads as held,
    // and asking for it would take a press of the hotkey away from the frame (HotkeyPoll.h).
    m_held.FindHeld(NowMs(), [](int vk) { return vk != VK_PAUSE && win::IsKeyDown(vk); });
    if (m_held.Any()) WatchHeld();
    while (m_running.load()) {
        const BOOL r = ::GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0 || r == -1) break;
        if (msg.message == WM_TIMER && msg.hwnd == nullptr) {
            OnHoldTimer();
            continue;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    if (m_holdTimer != 0) ::KillTimer(nullptr, m_holdTimer);
    if (mouse) ::UnhookWindowsHookEx(mouse);
    if (keyboard) ::UnhookWindowsHookEx(keyboard);
    m_exited.store(true);
}

}  // namespace fb
