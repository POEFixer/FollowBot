// Empties the backpack into the own or the guild stash. An exclusive task; its decisions are in StashLogic.h,
// StashPlanner and PortalTrip.
//
// When it starts (DecideStashTrigger):
//  - Manual: mem.manualStashRequested (hotkey, button). Consumed by Start, by the end of a run (a press while
//    it was on; not when it gave way), and with a log line when refused (not in town / hideout and no portal
//    key). In a map with a portal key it runs the portal trip.
//  - Opportunistic: in town / hideout, the target stash known, stashWhenUsedCells or mem.inventoryFull, the
//    leader idle for leaderIdleMs or absent. Gives way, before the stash is clicked, when the leader leaves
//    through something the bot follows.
//  - LeaveMap: leaveMapTrip on, in a map, tripWhenUsedCells or mem.inventoryFull, no hostile within
//    tripNoEnemyRadius, portalKey bound: a PortalTrip around the run.
//  - Automatic runs also need something to stash, something new since the last run (LastRun) and no cooldown:
//    failCooldownMs after a failure; after three in one area none starts there until the area changes, a run
//    succeeds, or Start.
//  - A run that left items behind (a tab looked full, a routed tab unusable) pauses the automatic ones
//    (mem.stashBlocked) until a manual run moves items with nothing left behind, the backpack shrinks below its
//    size after that run, or Start.
//
// Tabs: "the open tab" is the one selected when the stash opened. Tabs the stash does not have are found out
// before the first switch, and items for the open tab that come up after one go back to it first.
//
// The cursor (inventory 13) is proven empty by a scan of its own before the first and after the last click. An
// item on it stops the bot and leaves the panel open: a click could drop the item. A cursor that cannot be
// read ends the run before the deposit, and is a warning after it.
//
// Holds (KeepThroughHold): input is released, the run resumes and checks again. In the middle of the deposit
// you may have taken an item or moved some: the cursor is checked and the plan made again. The panel on screen
// may be yours: no click and no Esc until a new listing shows the stash the bot opened, or nothing
// (JudgeHeldPanel). With another window there the run ends, leaves it as it is, and the panel is no longer the
// bot's. No Ctrl+click ever goes out while the stash is not on screen.
//
// Trips: one interrupted in the town / hideout resumes (stash, then back through the portal) unless JudgeTrip
// says it is over. A trip never leaves the leader: when he is in the town / hideout before the portal back is
// clicked, the run ends there. A failure closes the panel and goes back through the portal before it is
// reported; a failed way back waits stranded (3 more tries, 5 s apart) until the area changes or the leader is
// here.
//
// act.SetUiTaskActive (no chat input) is on from the first click on the stash until the panel is closed.
#pragma once

#include "../brain/Task.h"
#include "../travel/WorldClick.h"
#include "PortalTrip.h"
#include "StashLogic.h"
#include "StashPlanner.h"

#include <string>
#include <vector>

namespace fb {

class StashTask : public Task {
public:
    enum class Trigger : uint8_t { None = 0, Manual, Opportunistic, LeaveMap };

    const char* Name() const override { return Key("task_stash"); }

    bool WantsToStart(BotContext& ctx);
    void Start(BotContext& ctx);
    TaskStatus Tick(BotContext& ctx) override;
    void Abort(BotContext& ctx) override;
    bool AllowsCasts(CastClass c) const override;
    bool KeepThroughHold(GateReason r) const override;
    // Start of the bot (no run on): forget the last run, the failures and the cooldown, so
    // that automatic runs begin anew.
    void Reset() { *this = StashTask{}; }

    // The stash panel is, or is being, opened by this task: the Gates do not count it as a foreign panel.
    bool OwnsPanel() const { return m_ownsPanel; }
    const LocText& FailReason() const { return m_fail; }
    static const char* TriggerName(Trigger t);   // the trigger's key (lang/en.json)

    // What the run does right now: a key ("" when idle).
    const char* PhaseText() const;

private:
    enum class Phase : uint8_t {
        Idle = 0,
        TripLeave,    // leaving the map through an own portal
        Locate,       // finding the stash object
        Approach,     // walking to it and clicking it
        WaitOpen,     // waiting for the panel
        Prepare,      // cursor check + the plan
        SelectTab,    // switching to the group's tab
        Deposit,      // Ctrl+clicking the group's items
        Closing,      // Esc until the panel is gone
        TripReturn,   // back through the portal
        Stranded      // the way back failed: waiting in town / hideout
    };

    TaskStatus Step(BotContext& ctx);
    void SetPhase(BotContext& ctx, Phase p);
    TaskStatus TickLocate(BotContext& ctx);
    TaskStatus TickApproach(BotContext& ctx);
    TaskStatus TickWaitOpen(BotContext& ctx);
    TaskStatus TickPrepare(BotContext& ctx);
    TaskStatus TickSelectTab(BotContext& ctx);
    TaskStatus TickDeposit(BotContext& ctx);
    TaskStatus TickClosing(BotContext& ctx);
    TaskStatus TickTripReturn(BotContext& ctx);
    TaskStatus TickStranded(BotContext& ctx);

    // Failure: close the panel / go back through the portal first, then report.
    TaskStatus FailRun(BotContext& ctx, const LocText& why);
    // An item on the cursor: stop the bot, leave everything as it is. `when`: a key.
    TaskStatus StopForCursor(BotContext& ctx, const char* when);
    // One step of the cursor check (starts it; call every tick until it is not Waiting).
    CursorHold CheckCursor(BotContext& ctx);
    // `countAsRun` false: the run gave way (no cooldown, no baseline).
    TaskStatus Finish(BotContext& ctx, TaskStatus st, bool countAsRun = true);
    TaskStatus AfterPanelClosed(BotContext& ctx);
    // The leader is in this town / hideout: ends the trip (true), there is no way back to take.
    bool LeaderEndsTrip(BotContext& ctx);
    // Back to the cursor check and a new plan, from the middle of the deposit.
    void PlanAgain(BotContext& ctx);
    void TakeListing(BotContext& ctx);    // what the latest backpack reading says about the group
    void StartStashClick(BotContext& ctx, const Interactable& stash);
    void BeginGroup(BotContext& ctx);
    void EndGroup(BotContext& ctx, bool tabFull);
    // The group's tab cannot be used: its items go into the open tab, or stay.
    void FallbackToOpenTab(BotContext& ctx, const LocText& why);
    void LeaveGroup(BotContext& ctx, const LocText& why);
    void WarnItemsStay(BotContext& ctx, const LocText& why, int items);
    // Before the first tab click: which tabs of the plan the stash has.
    void ResolveTabs(BotContext& ctx);
    bool ReadTabs(BotContext& ctx);
    bool PanelOpen(const World& w) const;
    bool PanelGone(const World& w) const;
    // The stash of this run is on screen (StashPanelThere). Judged once per listing; the host is
    // asked for its tab list only when the listing shows no storage grid.
    bool StashThere(BotContext& ctx);
    HeldPanel JudgeHeld(BotContext& ctx);        // after a hold (m_heldMs)
    // Another window is where the stash was: the run ends without an Esc, and with an item of
    // yours on the cursor the bot stops.
    TaskStatus GiveUpPanel(BotContext& ctx);
    // The backpack's grid or the stash is not on screen since `sinceMs`: wait a while, then fail.
    TaskStatus WaitForGrid(BotContext& ctx, uint64_t sinceMs);
    void ReleaseCtrl(BotContext& ctx);
    void Warn(BotContext& ctx, const LocText& text);
    int  RarityOf(BotContext& ctx, const BagItem& it);
    bool SomethingToStash(BotContext& ctx);
    void BuildPlan(BotContext& ctx, const std::vector<BagItem>& items, DepositPlan& out);
    void PublishPlan(const DepositPlan& plan, uint64_t now);
    void UpdateDetail();

    Trigger     m_pending = Trigger::None;
    Trigger     m_active = Trigger::None;
    bool        m_ownsPanel = false;
    WorldClick  m_click;
    PortalTrip  m_trip;
    DepositPlan m_plan;
    LocText     m_fail;

    Phase       m_phase = Phase::Idle;
    bool        m_pendingTrip = false;    // the pending decision runs a portal trip
    bool        m_tripRun = false;        // this run goes through a portal
    bool        m_guild = false;
    uint64_t    m_runStartMs = 0;
    uint64_t    m_phaseMs = 0;
    uint64_t    m_lastTickMs = 0;
    uint64_t    m_tickEndMs = 0;          // when the last tick returned: a gap from here is a hold, no slow click
    int         m_attempt = 0;            // stash clicks (open attempts) this run
    uint32_t    m_stashId = 0;
    uint64_t    m_clickMs = 0;            // the last stash click
    uint64_t    m_openMs = 0;             // the panel was seen open (listing scan time)
    uint64_t    m_heldMs = 0;             // a hold ended here and the panel on screen is not judged yet (0 = none)
    bool        m_panelLost = false;      // it is another window: no Esc
    uint64_t    m_thereStamp = 0;         // the panel listing m_there was judged on
    bool        m_there = false;
    uint64_t    m_escMs = 0;
    int         m_escTries = 0;
    LocText     m_pendingFail;            // reported after closing / going back
    bool        m_stopAfter = false;      // stop the bot when the run ends
    // Plan + deposit.
    std::vector<BagItem> m_planItems;
    size_t      m_group = 0;
    DepositQueue m_queue;
    bool        m_groupActive = false;
    uint64_t    m_lastItemsStamp = 0;     // the backpack reading the deposit judged last
    uint64_t    m_lastListingSeenMs = 0;      // when the deposit last got a new one
    uint64_t    m_gridSeenMs = 0;         // when the deposit last had the stash and a backpack grid to click on
    std::vector<uintptr_t> m_present;     // scratch
    uint64_t    m_ctrlMs = 0;
    uint64_t    m_lastDepositClickMs = 0;
    bool        m_cursorCheckPending = false;  // the cursor is checked after the deposit
    CursorCheck m_cursorCheck;
    bool        m_cursorPlaced = false;
    uintptr_t   m_cursorItem = 0;
    Vec2        m_cursorAt;
    uint64_t    m_cursorMs = 0;
    int         m_moved = 0, m_skipped = 0;
    bool        m_runLeftItems = false;   // a group stayed behind (tab full, or a routed tab unusable)
    int         m_usedAfter = -1;         // used cells when the panel closed (a trip ends in another area)
    // Tabs.
    std::vector<TabInfo> m_tabs;
    TabInfo     m_toggle;
    int         m_tabsStatus = -3;
    int         m_tabStep = 0;
    int         m_tabTries = 0;
    int         m_tabIndex = -1;
    int         m_openIdBefore = 0;
    uint64_t    m_tabClickMs = 0;
    TabInfo     m_openTab;                // selected when the stash opened (active == 1), while the host can tell
    bool        m_tabClicked = false;     // the bot has clicked a tab this run: the selected one is its own
    bool        m_toOpenTab = false;      // this group goes into the open tab
    LocText     m_groupTabLabel;          // what the detail line calls the group's tab
    std::vector<LocText> m_warned;        // warnings already given this run
    // Stranded.
    uint64_t    m_strandedMs = 0;
    uint32_t    m_strandedArea = 0;
    int         m_strandRetries = 0;
    // Trigger state.
    uint64_t    m_retryAfterMs = 0;
    RunFailures m_failures;
    LastRun     m_lastRun;
    uint64_t    m_yieldedVanishMs = 0;
    LeaderIdleTracker m_leaderIdle;
    uint64_t    m_trigStamp = 0;
    bool        m_trigSomething = false;
    const char* m_lastWhy = nullptr;
    struct RarityEntry { uintptr_t addr; std::string path; int rarity; };
    std::vector<RarityEntry> m_rarity;
    LocText     m_detail;
};

}  // namespace fb
