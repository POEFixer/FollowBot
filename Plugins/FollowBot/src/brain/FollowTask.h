// FollowTask.h - the default behaviour: keep up with the leader (design §5.6),
// plus the debug "walk to the nearest X" task. Pure: no SDK.
//
// Hysteresis: start moving when the goal is farther than followDistance, stop
// when closer than stopDistance. Goal = the leader's position, optionally
// predicted (+ velocity x predictMs, kept on walkable ground), optionally the
// end of his route while he moves ("follow destination"), plus an optional
// formation offset (slot 1..5 x spacing, rotated by his heading).
// Leader just lost (no vanish yet, about 120 ms): go on as before. Vanished and
// not followed by the travel task (he died, warped, went out of range or for an
// unknown reason, or travel is off or failed): walk to his last position and wait
// there, saying why. Followed through a transition inside the area (stairs, a lift)
// and he ran on: wait where we arrived. After our own area change: wait up to
// reacquireMs for him to appear before reporting "leader not in this area".
#pragma once

#include "../travel/WorldClick.h"
#include "Task.h"

namespace fb {

class FollowTask : public Task {
public:
    enum class Mode : uint8_t {
        NoLeader = 0,     // no name set (and auto-pick off)
        Disabled,         // following off here (town / hideout option)
        Reacquire,        // we just changed area: waiting for him
        NotHere,          // he is not in this area (reacquire timed out)
        Holding,          // close enough: standing
        Following,        // walking toward him
        Seeking,          // walking to his last known position
        WaitingAtLast,    // at his last position, waiting (reason shown)
        WaitingBeyond,    // followed him to another part of the area, he is out of sight
        GaveUp            // stuck: retrying after followRetryMs
    };

    const char* Name() const override { return Key("task_follow"); }
    TaskStatus Tick(BotContext& ctx) override;   // always Running
    void Abort(BotContext& ctx) override;
    void Reset(BotContext& ctx);   // Start: Abort, and the wait after giving up is over
    void Pause(BotContext& ctx) { StopMoving(ctx); }   // stand, but keep the goal and whether we were walking to it
    bool AllowsCasts(CastClass) const override { return true; }

    Mode CurrentMode() const { return m_mode; }
    static const char* ModeName(Mode m);   // the mode's key (lang/en.json)
    bool HasGoal() const { return m_haveGoal; }
    Vec2 Goal() const { return m_goal; }
    bool Moving() const { return m_moving; }

    // Offset of formation slot 1..5 in the leader's frame (behind him), rotated
    // by his heading; zero for slot 0.
    static Vec2 FormationOffset(int slot, float spacing, const Vec2& heading);
    // Hysteresis: the next "moving" state for a goal distance.
    static bool NextMoving(bool moving, float dist, float followDistance, float stopDistance) {
        if (!moving && dist > followDistance) return true;
        if (moving && dist < stopDistance) return false;
        return moving;
    }

private:
    TaskStatus TickInner(BotContext& ctx);
    TaskStatus Hold(BotContext& ctx, const Vec2& leader);
    Vec2 ComputeGoal(BotContext& ctx) const;
    void MoveToward(BotContext& ctx, const Vec2& goal, float arrival);
    void StopMoving(BotContext& ctx);

    Mode     m_mode = Mode::NoLeader;
    bool     m_wantMove = false;   // the follow / stop hysteresis (NextMoving); a deferred or failed steer keeps it
    bool     m_moving = false;     // steered this tick
    bool     m_haveGoal = false;
    Vec2     m_goal;
    uint64_t m_giveUpUntilMs = 0;  // stuck: no steering until then (0 = not given up) ...
    uint32_t m_giveUpArea = 0;     // ... in this area
    bool     m_steered = false;   // the stuck recovery was ticked this tick
};

// Debug tool: walk to the nearest interactable of a kind (no leader needed) and
// optionally click it - tests the walk, the projection and the click.
class WalkToTask : public Task {
public:
    void Configure(InteractKind kind, bool click) {
        m_kind = kind;
        m_click = click;
    }
    const char* Name() const override { return Key("task_debug_walk"); }
    void Start(BotContext& ctx);
    TaskStatus Tick(BotContext& ctx) override;
    void Abort(BotContext& ctx) override;
    bool AllowsCasts(CastClass) const override { return false; }
    // A test started from the POEFixer menu waits while the menu is open, the
    // game is not in front or you just clicked; stop / pause end it.
    bool KeepThroughHold(GateReason r) const override {
        return r != GateReason::Stopped && r != GateReason::Paused && r != GateReason::OverrideHeld &&
               r != GateReason::MaxRuntime;
    }
    const LocText& Result() const { return m_result; }

private:
    InteractKind m_kind = InteractKind::Stash;
    bool         m_click = true;
    float        m_range = 0.f;          // how close counts as arrived
    uint32_t     m_targetId = 0;
    WorldClick   m_wc;
    LocText      m_result;
};

}  // namespace fb
