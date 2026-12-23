// MouseMoveFilter.h - tells a person moving the mouse from a mouse that only
// trembles, while the bot moves the same cursor. Pure: no Win32 (tested).
//
// Movement counts once it leads thresholdPx away from an anchor: the point of the
// bot's own last cursor move, or where the cursor rested. The distance is net, not
// the path: a sensor that jitters by a pixel adds up to nothing, while a slow hand
// (a pixel per event at 1000 Hz) gets there within a few events.
#pragma once

#include <cstdint>

namespace fb {

class MouseMoveFilter {
public:
    static constexpr uint64_t kRestMs = 200;   // no event for this long: the cursor rested

    // An injected event put the cursor at (x, y).
    void OnInjected(long x, long y) { SetAnchor(x, y); }

    // A physical move brought the cursor to (x, y). True when the person moves it.
    bool OnPhysical(long x, long y, uint64_t now, int thresholdPx) {
        if (!m_have) {
            SetAnchor(x, y);
            m_lastMs = now;
            return false;
        }
        if (now - m_lastMs > kRestMs) SetAnchor(m_lastX, m_lastY);
        m_lastX = x;
        m_lastY = y;
        m_lastMs = now;
        if (Abs(x - m_anchorX) < thresholdPx && Abs(y - m_anchorY) < thresholdPx) return false;
        // The next count starts here: a tremble after the movement is no movement.
        SetAnchor(x, y);
        return true;
    }

private:
    static long Abs(long v) { return v < 0 ? -v : v; }
    void SetAnchor(long x, long y) {
        m_anchorX = m_lastX = x;
        m_anchorY = m_lastY = y;
        m_have = true;
    }

    bool     m_have = false;
    long     m_anchorX = 0, m_anchorY = 0;
    long     m_lastX = 0, m_lastY = 0;   // where the last event left the cursor
    uint64_t m_lastMs = 0;               // the last physical move
};

}  // namespace fb
