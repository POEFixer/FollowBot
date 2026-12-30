// Actuator.h - every input the bot sends goes through here (design §5.3).
// Worker thread only (another thread once the worker is joined).
//
// - Held-key tracker: every key / button the bot pressed and has not released;
//   ReleaseAll() lifts them all (stop, pause, gate hold, focus loss, fault,
//   disable). A key is never left held: a release Windows refuses (a UAC prompt or the
//   lock screen has the input) is sent again with every ReleaseAll until it goes through.
// - Global action gate: a click, a key tap and a chat line wait for min interval +
//   uniform jitter since the previous one. Cursor moves, the move key and KeyDown
//   are free: who holds a skill key checks and marks the gate himself.
// - Every press, click and cursor move first checks that the game window itself is
//   in front (not the POEFixer overlay) and that no stop / pause / override is
//   pending; a failed check aborts the action and releases every held key.
// - Clicks get a centre-biased jitter; world clicks hover with a dwell first
//   (the game must register the hover) and may verify the hover through a
//   callback (Targetable.IsTargetedByPlayer).
// - The cursor busy channel is written while the bot clicks / aims, and read
//   (CursorBusyByOther) before cursor work. A world click keeps its claim alive
//   until it is over, however slow the cursor is.
#pragma once

#include "../common/Geometry.h"
#include "../common/Random.h"
#include "Coordination.h"

#include <Windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fb {

class BotLog;

// Min interval + jitter between server-relevant events. Pure (tested).
class ActionGate {
public:
    void Configure(int minIntervalMs, int jitterMs) {
        m_minMs = minIntervalMs < 0 ? 0 : minIntervalMs;
        m_jitterMs = jitterMs < 0 ? 0 : jitterMs;
    }
    int JitterMs() const { return m_jitterMs; }
    bool Ready(uint64_t nowMs) const { return nowMs >= m_nextMs; }
    uint64_t NextMs() const { return m_nextMs; }
    // An event happened at `nowMs`; `jitterRollMs` in [0, jitter] (rolled by the caller).
    void Mark(uint64_t nowMs, int jitterRollMs) {
        const int roll = jitterRollMs < 0 ? 0 : (jitterRollMs > m_jitterMs ? m_jitterMs : jitterRollMs);
        m_nextMs = nowMs + static_cast<uint64_t>(m_minMs) + static_cast<uint64_t>(roll);
    }
    // Pushes the next allowed time out to at least nowMs + extraMs (a cast gate).
    void Extend(uint64_t nowMs, int extraMs) {
        const uint64_t t = nowMs + static_cast<uint64_t>(extraMs < 0 ? 0 : extraMs);
        if (t > m_nextMs) m_nextMs = t;
    }
    void Reset() { m_nextMs = 0; }

private:
    int      m_minMs = 100;
    int      m_jitterMs = 60;
    uint64_t m_nextMs = 0;
};

enum class ActResult : uint8_t {
    Ok = 0,
    Aborted,     // stop / pause / override pending, or the game is not in front: keys released
    NotReady,    // the action gate did not open within the wait
    CursorBusy,  // another plugin owns the cursor right now
    Refused      // not allowed now (e.g. chat while a UI task runs) or bad arguments
};

const char* ActResultName(ActResult r);   // the result's key (lang/en.json)

// What a world click did, whatever its result: one cut off in the hold has pressed.
struct WorldClickNote {
    bool pressed = false;   // the button went down
    bool hovered = false;   // the hover check passed before that
};

struct ActuatorConfig {
    int   gateMinMs = 100;
    int   gateJitterMs = 60;
    int   clickJitterPx = 4;
    bool  humanMouse = true;
    float humanSpeed = 0.45f;
    float humanCurvature = 0.25f;
    float humanTremor = 0.2f;
};

class Actuator {
public:
    Actuator();
    ~Actuator();
    Actuator(const Actuator&) = delete;
    Actuator& operator=(const Actuator&) = delete;

    void Configure(const ActuatorConfig& c);
    const ActuatorConfig& Config() const { return m_cfg; }
    void SetLog(BotLog* log) { m_log = log; }

    // The game window (each tick) and the plugin's stop / pause / user-activity test.
    void SetGameWindow(HWND game) { m_game = game; }
    void SetAbortCheck(std::function<bool()> abort) { m_abort = std::move(abort); }

    // The game window itself is in front and nothing asks the bot to stop.
    bool CanAct() const;

    // Held keys
    ActResult KeyDown(int vk);          // tracked; a mouse VK presses the button at the cursor
    void      KeyUp(int vk);
    bool      IsHeld(int vk) const;
    bool      AnyHeld() const { return !m_held.empty(); }
    bool      AllReleased() const { return m_held.empty() && m_unreleased.empty(); }
    void      ReleaseAll();             // lifts every tracked key and button (works without focus)

    // The move key (or the left button in click-to-move mode).
    ActResult SetMoveKey(int vk, bool down);
    bool      MoveKeyHeld() const { return m_moveVk != 0 && IsHeld(m_moveVk); }

    // Cursor (free, not gated)
    ActResult MoveCursor(const Vec2& client);
    bool      HasCursor() const { return m_haveCursor; }
    Vec2      LastCursor() const { return m_cursor; }

    // The global action gate
    ActionGate& Gate() { return m_gate; }
    bool      GateReady() const;
    ActResult WaitGate(int maxWaitMs);  // blocks (cancellable) until the gate opens, NotReady after maxWaitMs
    void      MarkGate();               // an event was just sent

    // Gated events
    // Instant UI click (inventory cell, button) at a client point.
    ActResult UiClick(const Vec2& client, int vk = VK_LBUTTON, bool jitter = true);
    // World object click: move (human path when on), dwell, optional hover
    // verification with up to `reHovers` small re-hovers, then press-hold.
    ActResult WorldClick(const Vec2& client, int dwellMs, int holdMs, int vk,
                         const std::function<bool()>& verifyHover, int reHovers = 2, WorldClickNote* note = nullptr);
    ActResult TapKey(int vk, int holdMs = 30);     // a mouse VK clicks at the cursor
    ActResult PressAt(int vk, const Vec2& client, int holdMs);  // aim (instant) + press (skills)
    // Enter, the text, Enter (about 130 ms; not cancelled by the user once the first Enter is
    // out). Refused while a UI task (stash) runs.
    ActResult TypeChatCommand(const std::string& utf8);
    void      SetUiTaskActive(bool on) { m_uiTask = on; }

    // Sleeps up to `ms`, polling the abort check every few ms; false = aborted.
    bool SleepCancellable(int ms);

    // Coordination
    bool CursorBusyByOther() const { return m_busy.BusyByOther(); }
    void MarkCursorBusy(uint32_t ms) { m_busy.MarkBusy(ms); }

    Vec2     ClickJitter();
    Rng&     Random() { return m_rng; }

private:
    ActResult Abort(const char* why);   // `why`: a key (lang/en.json) for the log
    ActResult MoveCursorHuman(const Vec2& client);   // trajectory, blocks, cancellable
    void      KeepClaim();   // at every poll of a blocking action: renews the cursor claim of a world click
    void      Track(int vk, bool down);
    bool      Press(int vk, const POINT* at);               // tracked
    void      Release(int vk, const POINT* at = nullptr);   // untracked; kept in m_unreleased when refused
    POINT     ToPoint(const Vec2& v) const;

    ActuatorConfig    m_cfg;
    BotLog*           m_log = nullptr;
    HWND              m_game = nullptr;
    std::function<bool()> m_abort;
    std::vector<int>  m_held;
    std::vector<int>  m_unreleased;   // released by the bot, but Windows refused the event: still down
    int               m_moveVk = 0;
    bool              m_haveCursor = false;
    Vec2              m_cursor;
    ActionGate        m_gate;
    Rng               m_rng;
    CursorBusyChannel m_busy;
    bool              m_claiming = false;   // a world click is under way
    uint64_t          m_claimedMs = 0;      // its last claim
    bool              m_uiTask = false;
};

}  // namespace fb
