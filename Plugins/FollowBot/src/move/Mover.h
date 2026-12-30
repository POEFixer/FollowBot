// Mover.h - steering: the held move key + a cursor placed in the walking
// direction (design §5.5).
//
//  - Lookahead = the farthest path point within lookaheadCells (along the path)
//    that is in line of sight from the player.
//  - Cursor = player screen point + direction x cursorDistancePx (nearer when the
//    end of the path is, in a straight line: down to 70 px or 5 cells, whichever is
//    shorter on the screen), clamped into the safe rect (never onto the HUD / flask
//    bar). A fixed distance, not the waypoint itself: one next to the feet gives no
//    direction.
//    Re-aimed when it would move more than reaimPx, or every reaimMs + jitter.
//  - Activation click: after the game regains focus or after a zone-in, one
//    click 40 px below the feet before holding the move key (PoE swallows held
//    keys until a real click lands).
//  - Ignition gate: after a zone-in, stuck checks wait until the character moved
//    once or ignitionTimeoutMs passed since it was first read there (another
//    player's hideout streams in).
//  - Sprint: hold the Dodge/Sprint key on long, straight, enemy-free stretches of
//    a path; never in a move straight at a point.
#pragma once

#include "../input/Actuator.h"
#include "../world/Projection.h"
#include "../world/World.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace fb {

class PathPlanner;

struct MoverParams {
    int   moveKey = 'T';
    bool  clickToMove = false;
    int   sprintKey = 0;
    int   dodgeKey = 0;
    float lookaheadCells = 14.f;
    int   cursorDistancePx = 180;
    int   reaimMs = 50;
    int   reaimPx = 6;
    int   reaimJitterMs = 20;
    bool  activationClick = true;
    bool  sprint = true;
    float sprintDistance = 55.f;
    float sprintNoEnemyRadius = 35.f;
    int   sprintMaxHoldMs = 8000;
    int   sprintCooldownMs = 3000;
    int   ignitionTimeoutMs = 7000;
};

enum class MoveStatus : uint8_t {
    Moving = 0,   // move key held, cursor aimed
    Activating,   // the activation click was sent this tick
    Deferred,     // another plugin owns the cursor: held still this tick
    NoProjection, // the player is not read, or it or the target cannot be projected
    NoKey,        // no move key configured
    Aborted       // the actuator refused (game not in front / stop pending)
};

// Whether the Move key has ever walked the character. A key that was held for a
// while without a step is probably the wrong one (no "Move only" on that skill
// slot). Pure (tested).
class MoveKeyProof {
public:
    static constexpr int   kMinHeldMs = 2000;
    static constexpr float kWalkCells = 1.f;
    static constexpr float kCarriedCells = 12.f;   // farther than a dodge roll and a click carry him
    static constexpr float kJumpCells = 5.f;       // in one tick: a portal, not a step

    void Reset() { *this = MoveKeyProof{}; }
    // Every tick. `held` = the key is down; `alone` = nothing else can be moving
    // the character (no dodge roll, sprint or activation click a moment ago).
    void Observe(uint64_t now, const Vec2& pos, bool held, bool alone);
    bool NeverWalked() const { return !m_walked && m_heldMs >= kMinHeldMs; }

private:
    bool     m_walked = false;
    bool     m_held = false;
    Vec2     m_start;       // where this stretch of holding began
    Vec2     m_from;        // where the key began to act alone in it
    Vec2     m_last;
    uint64_t m_lastMs = 0;
    uint64_t m_heldMs = 0;
};

class Mover {
public:
    void Configure(const MoverParams& p) {
        if (p.moveKey != m_p.moveKey) m_keyProof.Reset();
        m_p = p;
    }
    const MoverParams& Params() const { return m_p; }

    // Call once per tick before any steering: tracks focus and zone changes
    // (activation click, ignition gate) and feeds the proof of the Move key.
    void BeginTick(const World& w, uint64_t now);

    // Steer along `path` (planner polyline, first point ~ the player) toward
    // `goal`. `planner` (optional) supplies line of sight for the lookahead.
    MoveStatus Steer(const World& w, const std::vector<Vec2>& path, const Vec2& goal, Actuator& act,
                     const PathPlanner* planner, uint64_t now);
    // Straight at `target` (recovery moves, short approaches).
    MoveStatus SteerToward(const World& w, const Vec2& target, Actuator& act, uint64_t now);

    void Stop(Actuator& act);   // releases move + sprint keys
    // Dodge roll along `dirGrid` (dodge key, else a tap of the sprint key).
    ActResult Dodge(const World& w, const Vec2& dirGrid, Actuator& act);
    bool HasDodgeKey() const { return m_p.dodgeKey != 0 || m_p.sprintKey != 0; }

    bool IsMoving() const { return m_moving; }
    bool Sprinting() const { return m_sprinting; }
    bool IgnitionPending(uint64_t now) const;
    // The Move key was held and has not moved the character once.
    bool MoveKeyNeverWalked() const { return !m_p.clickToMove && m_keyProof.NeverWalked(); }

    bool HasLookahead() const { return m_haveLookahead; }
    Vec2 Lookahead() const { return m_lookahead; }
    bool HasCursorTarget() const { return m_haveCursorTarget; }
    Vec2 CursorTarget() const { return m_cursorTarget; }

    // Pure helpers (tested).

    // Farthest point within `lookahead` path-length of the point nearest to the
    // player that `los(player, point)` accepts (the next point when none does).
    static Vec2 PickLookahead(const std::vector<Vec2>& path, const Vec2& player, float lookahead,
                              const std::function<bool(const Vec2&, const Vec2&)>& los);
    // Cursor point `distPx` from the player toward the target, clamped into `safe`.
    static Vec2 CursorToward(const Vec2& playerScreen, const Vec2& targetScreen, float distPx, const SafeRect& safe);
    // Whether the next `cells` of path are near-straight (all turns in them < maxTurnRad).
    static bool StraightAhead(const std::vector<Vec2>& path, const Vec2& player, float cells, float maxTurnRad);

private:
    MoveStatus AimAndHold(const World& w, const Vec2& lookaheadGrid, const Vec2& endGrid, Actuator& act, uint64_t now);
    void UpdateSprint(const World& w, const std::vector<Vec2>& path, const Vec2& goal, Actuator& act, uint64_t now);
    void ReleaseSprint(Actuator& act, uint64_t now);
    int  MoveVk() const { return m_p.clickToMove ? VK_LBUTTON : m_p.moveKey; }

    MoverParams m_p;
    bool     m_moving = false;
    bool     m_needActivation = true;
    bool     m_wasForeground = false;
    uint32_t m_area = 0;
    bool     m_haveArea = false;
    bool     m_haveZoneInPos = false;   // the character was read in this area
    uint64_t m_zoneInMs = 0;
    Vec2     m_zoneInPos;
    bool     m_ignited = true;
    uint64_t m_lastAimMs = 0;
    int      m_aimJitterMs = 0;
    bool     m_haveLookahead = false;
    Vec2     m_lookahead;
    bool     m_haveCursorTarget = false;
    Vec2     m_cursorTarget;
    bool     m_sprinting = false;
    uint64_t m_sprintStartMs = 0;
    uint64_t m_sprintStopMs = 0;
    MoveKeyProof m_keyProof;
    uint64_t m_tickMs = 0;
    uint64_t m_otherMoveMs = 0;   // the last dodge, sprint or activation click
};

}  // namespace fb
