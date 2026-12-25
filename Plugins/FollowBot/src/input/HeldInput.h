// HeldInput.h - the keys and mouse buttons a person holds down right now, as the
// input hook sees them. Pure: no Win32 (tested).
//
// Holding a button still, or a key after another one was pressed, sends no event,
// yet the person plays. The hook reports every physical press and release; while
// something is held it calls StillHeld every kTickMs. A release can be lost (a UAC
// prompt or the lock screen had the input): what Windows no longer reports as down is
// dropped, and so is everything after a minute without any physical event at all, so
// that a key Windows believes to be down does not count for good. What was held before
// the hook was there is asked for once (FindHeld); nobody saw it go down, so it counts
// for a minute at most unless an event of its own confirms it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace fb {

class HeldInput {
public:
    static constexpr unsigned kTickMs = 200;
    static constexpr uint64_t kQuietMs = 60000;

    void Clear() { *this = HeldInput{}; }
    // The hook has just been installed: what `isDown(vk)`, Windows, reports as held already.
    template <class IsDown>
    void FindHeld(uint64_t now, const IsDown& isDown) {
        OnEvent(now);
        m_foundMs = now;
        for (int vk = 1; vk < kKeys; ++vk) {
            State& s = m_keys[static_cast<size_t>(vk)];
            if (s != State::Up || IsSideless(vk) || !isDown(vk)) continue;
            s = State::Found;
            ++m_count;
        }
    }
    // Any physical event, a move of the mouse included.
    void OnEvent(uint64_t now) { m_lastEventMs = now; }
    void OnDown(int vk) {
        if (!Valid(vk)) return;
        State& s = m_keys[static_cast<size_t>(vk)];
        if (s == State::Up) ++m_count;
        s = State::Down;
    }
    // True when it was held.
    bool OnUp(int vk) {
        if (!Valid(vk) || m_keys[static_cast<size_t>(vk)] == State::Up) return false;
        m_keys[static_cast<size_t>(vk)] = State::Up;
        --m_count;
        return true;
    }
    bool Any() const { return m_count > 0; }

    // Whether anything is still held. `isDown(vk)`: what Windows says now. One look may come before Windows has
    // taken in a press the hook has just reported, so only two in a row drop a key.
    template <class IsDown>
    bool StillHeld(uint64_t now, const IsDown& isDown) {
        if (now - m_lastEventMs >= kQuietMs) Clear();
        for (int vk = 1; m_count > 0 && vk < kKeys; ++vk) {
            State& s = m_keys[static_cast<size_t>(vk)];
            if (s == State::Up) continue;
            if (s == State::Found) {
                if (now - m_foundMs >= kQuietMs || !isDown(vk)) OnUp(vk);
                continue;
            }
            if (isDown(vk)) s = State::Down;
            else if (s == State::Down) s = State::Doubted;
            else OnUp(vk);
        }
        return Any();
    }

private:
    static constexpr int kKeys = 256;
    enum class State : uint8_t { Up = 0, Found, Down, Doubted };
    static bool Valid(int vk) { return vk > 0 && vk < kKeys; }
    // Shift, Ctrl and Alt without a side: Windows reports them as down beside the key of its side, the only one
    // the hook names.
    static bool IsSideless(int vk) { return vk >= 0x10 && vk <= 0x12; }

    std::array<State, kKeys> m_keys{};
    int      m_count = 0;
    uint64_t m_lastEventMs = 0;
    uint64_t m_foundMs = 0;
};

}  // namespace fb
