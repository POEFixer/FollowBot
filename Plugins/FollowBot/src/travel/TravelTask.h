// TravelTask.h - follow the leader through the transition / portal he used
// (design §5.7). Exclusive task, started by the Brain at step 4.
//
// The Brain relies on:
//  - WantsToStart: the leader vanished (w.leader.vanish.active) with a kind the
//    settings allow following through (Transition / BossArena:
//    followTransitions, Portal: followPortals and a plausible portal kind, see
//    TravelLogic.h), our area counter has not changed since, and this vanish
//    (its atMs) has not already ended in Done / Failed since Start and is not
//    the one we are already beyond. Never pre-clicks: only after he went
//    through. A travel aborted by a hold or a preemption resumes for the same
//    vanish with the attempts it has left (bounded).
//    Or, while he stays in sight: his position jumped away from next to a
//    transition (LeaderState.jumps) to ground no walking route leads to, and we
//    can walk to that transition. Decided once per jump, when the transition can
//    be clicked; a blink skill next to an exit also jumps, but to ground we can
//    walk on.
//    Or, after a death (OnRevived): we came back to life before a transition of
//    this area we had followed him through, and he is still beyond it. Once per
//    revival.
//  - Start: takes w.leader.vanish as the target (interactableId, re-resolved by
//    id every tick; falls back to the nearest usable interactable of the same
//    kind to the leader's last position within fallbackRadius, e.g. another
//    map-device portal). An object not in our entity list yet (remembered or
//    not seen) is walked toward until it shows up. After a jump in sight only
//    the very transition he used is taken.
//  - Tick: WorldClick (approach to interactRange, dwell hover, press) -> wait
//    up to areaChangeTimeoutMs for OUR area counter to change, or for our own
//    position to jump (stairs, a lift: the area stays the same; a portal always
//    leads to another area, so there a jump is only logged) -> Done. Neither
//    -> re-approach with a slightly different aim and retry (maxAttempts). A
//    click cut off by your own input is repeated and uses up no try. Taken
//    through while the bot was held: noticed when the hold ends.
//    Failure -> Failed with FailReason(); the Brain then lets FollowTask seek
//    the last position. With seekOnFailure off the task instead stays Running,
//    holding still where it is with the reason, until the leader shows up again,
//    a new vanish happens or our area changes.
//  - Done also when our area changed for any reason or the leader is in sight
//    again (FollowTask takes over: reacquire after a zone change) - unless he is
//    in sight on ground we cannot walk to: then he took a transition of this
//    area, and the travel goes on. An area change after such a click is a
//    failure: he is still in the old area, and that object is not taken for his
//    way again.
//  - KeepThroughHold: Loading (the loading screen after the click is the goal)
//    and PanelUnknown (the inventory listing restarts after a zone change).
//  - AllowsCasts: Flask always; Self while walking up (never around the click or
//    while the character walks into the object after it); Self and Attack in the
//    wait with seekOnFailure off.
#pragma once

#include "../brain/Task.h"
#include "TravelLogic.h"
#include "WorldClick.h"

#include <optional>
#include <string>
#include <vector>

namespace fb {

// What the Travel tab's Diagnostics shows: the last vanish the task looked at
// and how it went. Written by the worker on changes, read by the UI (copy).
struct TravelDiag {
    bool         haveVanish = false;
    uint64_t     vanishAtMs = 0;
    VanishKind   kind = VanishKind::None;
    const char*  state = "";          // a key: "travel_state_following", "travel_state_arrived", ...
    LocText      detail;              // the latest step
    bool         haveObject = false;
    uint32_t     objectId = 0;
    InteractKind objectKind = InteractKind::Other;
    int          portalType = -1;
    std::string  objectName;          // metadata path without the common prefix
    float        objectDistance = -1.f;   // cells from us when it was chosen
    bool         fallbackObject = false;  // not the one he used (another of the same kind)
    int          attempts = 0;
    int          maxAttempts = 0;
    LocText      lastFailure;         // persists across travels
    uint64_t     lastFailureMs = 0;
    int          followed = 0;        // travels that arrived since the plugin loaded
    int          failed = 0;
};

class TravelTask : public Task {
public:
    const char* Name() const override { return Key("task_travel"); }

    bool WantsToStart(BotContext& ctx);
    void Start(BotContext& ctx);
    TaskStatus Tick(BotContext& ctx) override;
    void Abort(BotContext& ctx) override;
    bool AllowsCasts(CastClass c) const override;
    bool KeepThroughHold(GateReason r) const override {
        return r == GateReason::Loading || r == GateReason::PanelUnknown;
    }

    // The Brain: the character lives again, whoever respawned it.
    void OnRevived(BotContext& ctx);
    // The Brain, on Start: what failed or was interrupted before may be tried again. The transitions we followed him
    // through are kept, also one that took us through while the bot was stopped. Returns BotMemory::crossedVanishMs
    // for the new run: the vanish we are still beyond, 0 = none (you may have walked the character back meanwhile).
    uint64_t Restart(BotContext& ctx);

    const LocText& FailReason() const { return m_fail; }

    // Thread-safe copy of the diagnostics (render thread).
    static TravelDiag Diagnostics();

private:
    enum class Phase : uint8_t { Idle = 0, Seek, Click, WaitArea, Stranded };
    enum class Walk : uint8_t { Moving = 0, Arrived, Unreachable, Stuck, NoKey, Waiting };

    bool CanCross(const BotContext& ctx) const;
    bool WantsToCross(BotContext& ctx);
    bool WantsToCrossAgain(BotContext& ctx);
    void NoteCrossing(const BotContext& ctx);
    void ForgetCrossingsFromHere(const BotContext& ctx);
    void GiveUpInterrupted(BotContext& ctx, VanishKind kind);
    travel::Route RouteToLeader(const BotContext& ctx) const;
    bool LeaderCutOff(const BotContext& ctx) const { return RouteToLeader(ctx) == travel::Route::No; }
    bool TookAnotherWay(const BotContext& ctx) const;
    // How our own position changed between two looks (gapMs apart).
    struct SelfJump {
        Vec2     from, to;
        uint64_t gapMs = 0;
    };
    std::optional<SelfJump> SelfJumped(const BotContext& ctx);
    bool CrossedOver(BotContext& ctx);
    bool LedOutBefore(const World& w, const Vec2& object) const;
    void NoteLedOut();
    TaskStatus Finish(BotContext& ctx, TaskStatus st, const LocText& why);
    TaskStatus AttemptFailed(BotContext& ctx, const LocText& why, uint64_t pauseMs = 350);
    void BeginClick(BotContext& ctx, const Interactable& it);
    void EnterSeek();
    void NewAttemptDeadline(const BotContext& ctx);
    WorldClickTarget MakeTarget(const Interactable& it) const;
    Walk WalkToward(BotContext& ctx, const Vec2& goal, float arrival, uint64_t pursuit);   // pursuit: PathPlanner::Update
    void SetDetail(BotContext& ctx, LocText text);
    void PublishObject(const BotContext& ctx, const Interactable& it);

    WorldClick  m_click;
    LocText     m_fail;
    Phase       m_phase = Phase::Idle;
    // The vanish (or the jump in sight) being followed.
    uint64_t     m_vanishAtMs = 0;          // the vanish this state belongs to
    uint64_t     m_finishedVanishAtMs = 0;  // ended in Done / Failed: never started again
    uint64_t     m_skipLoggedAtMs = 0;      // "not followed" logged for this vanish
    VanishKind   m_kind = VanishKind::None;
    InteractKind m_targetKind = InteractKind::Count;
    uint32_t     m_usedId = 0;              // the object he used (0 = none known)
    uint32_t     m_targetId = 0;            // the object being clicked now
    std::vector<uint32_t> m_gone;           // remembered objects that are gone: not picked until seen again
    Vec2         m_anchor;                  // where his object stood / his last position
    Vec2         m_leaderLast;
    uint32_t     m_startArea = 0;
    std::string  m_startHash;
    float        m_reach = 0.f;             // cells: another object this close to his last position may be used instead
    // Following him inside this area while he is in sight.
    bool         m_inSight = false;
    LeaderJump   m_jump;                    // the one WantsToStart chose (atMs 0 = none)
    uint64_t     m_jumpsDoneMs = 0;         // his jumps up to this one are decided
    uint64_t     m_jumpsLookMs = 0;         // the next look at one that could not be decided
    bool         m_routeChecked = false;    // looked for a walking route once more before this click
    std::string  m_ledOutHash;              // the transition that took us out of an area he was still in:
    Vec2         m_ledOutGrid;              // area hash and position
    // The transitions of this area we followed him through (atMs = that vanish or jump), the last one at the end;
    // after a death the ones to take again.
    std::vector<LeaderJump> m_crossings;
    std::vector<LeaderJump> m_again;
    uint32_t     m_crossingsArea = 0;
    uint64_t     m_againLookMs = 0;
    int          m_againLooks = 0;          // looks left
    // Our own position, to see a click move us inside this area.
    bool         m_haveSelf = false;
    Vec2         m_selfGrid;
    uint64_t     m_selfMs = 0;
    bool         m_pressed = false;         // the button went down: from now on it may take us through
    bool         m_jumpLogged = false;      // a jump next to a portal, once per press
    bool         m_interrupted = false;     // stopped (Abort) in that state: look once where we stand
    bool         m_crossed = false;         // it moved us inside this area
    // Progress.
    int      m_attempts = 0;                // failed cycles (approach + click + wait)
    int      m_resumes = 0;                 // restarts after an abort, same vanish
    uint64_t m_firstStartMs = 0;
    uint64_t m_clickMs = 0;                 // the press that should take us through
    uint64_t m_arrivedAnchorMs = 0;         // reached his last position without seeing the object
    uint64_t m_unreachableSinceMs = 0;
    uint64_t m_retryAfterMs = 0;            // short pause between attempts
    uint64_t m_attemptDeadlineMs = 0;       // walking + finding + clicking of this attempt ends by then
    Vec2     m_aimOffset;                   // this attempt's nudge (cells)
};

}  // namespace fb
