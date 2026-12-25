// DeathLogic.h - the pure decisions of the death task (design §5.8): when a
// death is confirmed and when it ends (counted once), whether to press the
// death screen's button, whether its rectangle is clickable, the death limits.
// No SDK: tests/test_death.cpp.
#pragma once

#include "../core/LocText.h"
#include "DeathSettings.h"
#include "RespawnTexts.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace fb::death {

// The death screen is built in the game's code (its .ui file is not loaded): one
// respawn button, whose text says where it leads. Read live 2026-12-23 (1.0.0c);
// Debug -> "Test death screen lookup" shows what the game offers now.
inline constexpr const char* kDeathScreen = "death_screen";
inline constexpr const char* kRespawn = "respawn_button";
// The question or notice the game may show after the click.
inline constexpr const char* kConfirmWindow = "confirmation_window";
inline constexpr const char* kConfirmMessage = "message_label";
inline constexpr const char* kConfirmAction = "action_button";

inline constexpr int kDeathScreenDepth = 12;   // search depth below the game UI root
inline constexpr int kButtonDepth = 6;         // search depth below death_screen / the window

// UI element flag: the button reacts to a click (clear = drawn greyed).
inline constexpr uint32_t kButtonEnabledFlag = 0x2000;

// After maxRetries tries in a row the bot keeps trying, but only this often.
inline constexpr uint64_t kSlowRetryMs = 15000;

enum class RespawnPlace : uint8_t {
    Unknown = 0,   // the button's text could not be read or is not a known one
    Here,          // at a checkpoint / in this area
    Elsewhere,     // in town or the hideout: leaves the area
    WaitForParty   // no respawn yet: party members can still revive you, or the map owner respawns the party
};

inline RespawnPlace JudgeButtonText(const std::string& label) {
    if (IsOneOf(label, kRespawnHere)) return RespawnPlace::Here;
    if (IsOneOf(label, kRespawnElsewhere)) return RespawnPlace::Elsewhere;
    if (IsOneOf(label, kWaitForParty)) return RespawnPlace::WaitForParty;
    return RespawnPlace::Unknown;
}

enum class ButtonStep : uint8_t { Click = 0, WaitForParty, KeepOut, CannotTell };

// What to do with the respawn button. leaveArea: respawning in town / the
// hideout is allowed too. greyedMs: how long it has looked greyed. A greyed button
// that still offers a respawn is clicked now and then all the same: the click does
// nothing if it really is greyed, and a wrongly read flag must not keep us dead.
inline ButtonStep DecideButton(bool enabled, RespawnPlace place, bool leaveArea, uint64_t greyedMs = 0) {
    if (place == RespawnPlace::WaitForParty) return ButtonStep::WaitForParty;
    if (!enabled && greyedMs < kSlowRetryMs) return ButtonStep::WaitForParty;
    if (leaveArea || place == RespawnPlace::Here) return ButtonStep::Click;
    return place == RespawnPlace::Elsewhere ? ButtonStep::KeepOut : ButtonStep::CannotTell;
}

// A window of the game over the death screen: may the bot press its confirm button?
// Only when it is known by its text: anything else (respawning the whole party, a trade
// or party invitation) is the player's to answer. The question about leaving the area
// must follow a click of the bot on the respawn button of this death.
inline bool MayConfirm(const std::string& message, bool afterOwnClick, bool leaveArea) {
    if (IsOneOf(message, kBossNotice)) return true;
    return IsOneOf(message, kLeaveAreaQuestions) && afterOwnClick && leaveArea;
}

// The wait after try number `tries` in a row.
inline uint64_t RetryDelayMs(int tries, const DeathSettings& s) {
    const uint64_t fast = static_cast<uint64_t>(s.retryIntervalMs);
    return tries >= s.maxRetries && fast < kSlowRetryMs ? kSlowRetryMs : fast;
}

// A rectangle (client pixels, Ui.ComputeScreenRect) the bot may click: finite,
// at least 4 x 4 px, its centre inside the client area when the size is known.
inline bool RectClickable(float x, float y, float w, float h, int screenW, int screenH) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)) return false;
    if (w < 4.f || h < 4.f) return false;
    const float cx = x + w * 0.5f, cy = y + h * 0.5f;
    if (cx < 0.f || cy < 0.f) return false;
    if (screenW > 0 && cx >= static_cast<float>(screenW)) return false;
    if (screenH > 0 && cy >= static_cast<float>(screenH)) return false;
    return true;
}

// After a death was counted: whether a limit stops the bot, and why.
struct LimitVerdict {
    bool    stop = false;
    LocText reason;   // death_limit_map / death_limit_session with {deaths} and {limit}
};

inline LimitVerdict CheckDeathLimits(int deathsMap, int deathsSession, bool diedInMap, const DeathSettings& s) {
    LimitVerdict v;
    if (diedInMap && s.maxDeathsPerMap > 0 && deathsMap >= s.maxDeathsPerMap) {
        v.stop = true;
        v.reason = TrF("death_limit_map", {{"deaths", std::to_string(deathsMap)}, {"limit", std::to_string(s.maxDeathsPerMap)}});
        return v;
    }
    if (s.maxDeathsPerSession > 0 && deathsSession >= s.maxDeathsPerSession) {
        v.stop = true;
        v.reason = TrF("death_limit_session",
                       {{"deaths", std::to_string(deathsSession)}, {"limit", std::to_string(s.maxDeathsPerSession)}});
    }
    return v;
}

// The per-map death counter counts per map INSTANCE: its area id plus the area
// hash (GameGate::areaHash = AreaInstance::GetAreaHash as "%08X"; "" or
// "00000000" = not read). A new instance = another area id, or the same id with
// a different known hash (a new waystone of the same map); an unknown hash on
// either side never splits an instance, so coming back through a portal keeps
// the count. While a death is being handled the same id is the same map whatever
// its hash: the game may respawn the party in a new instance of it.
inline bool KnownAreaHash(const std::string& hash) { return !hash.empty() && hash != "00000000"; }

inline bool IsNewMapInstance(const std::string& lastId, const std::string& lastHash, const std::string& id,
                             const std::string& hash, bool deathPending = false) {
    if (id != lastId) return true;
    if (deathPending) return false;
    return KnownAreaHash(hash) && KnownAreaHash(lastHash) && hash != lastHash;
}

// One death from the first life-0 read to being alive again. Fed with every
// tick the brain gets to see (the death task's WantsToStart and Tick): a death
// is confirmed after confirmMs of life 0, and ends - Revived, counted exactly
// once - at the first alive read after that, whoever respawned (the bot, you,
// a party member). Unread vitals change nothing.
class DeathTracker {
public:
    enum class Event : uint8_t { None = 0, Confirmed, Revived };

    Event Observe(bool valid, bool dead, uint64_t now, int confirmMs) {
        if (!valid) return Event::None;
        if (dead) {
            if (m_deadSinceMs == 0) m_deadSinceMs = now == 0 ? 1 : now;
            if (!m_confirmed && now >= m_deadSinceMs &&
                now - m_deadSinceMs >= static_cast<uint64_t>(confirmMs < 0 ? 0 : confirmMs)) {
                m_confirmed = true;
                m_confirmedMs = now;
                return Event::Confirmed;
            }
            return Event::None;
        }
        m_deadSinceMs = 0;
        if (m_confirmed) {
            m_confirmed = false;
            return Event::Revived;
        }
        return Event::None;
    }

    bool     Confirmed() const { return m_confirmed; }
    uint64_t DeadSinceMs() const { return m_deadSinceMs; }
    uint64_t ConfirmedMs() const { return m_confirmedMs; }
    void     Reset() { *this = DeathTracker{}; }

private:
    uint64_t m_deadSinceMs = 0;   // first life-0 read of this death (0 = alive)
    uint64_t m_confirmedMs = 0;
    bool     m_confirmed = false;
};

}  // namespace fb::death
