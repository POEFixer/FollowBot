// The stash run's pure decisions: when to start, which stash object, which tab, and the per-item deposit
// confirmation. StashTask (the adapter) feeds it what it read and sends the input it decides.
#pragma once

#include "../common/Geometry.h"
#include "../common/Strings.h"
#include "../world/InventoryScan.h"
#include "../world/Interactables.h"
#include "../world/World.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fb {

// Same values as StashTask::Trigger (static_assert in StashTask.cpp).
enum class StashTrigger : uint8_t { None = 0, Manual, Opportunistic, LeaveMap };

struct TriggerInputs {
    bool enabled = true;
    bool manual = false;              // the "Stash now" hotkey / button
    bool opportunistic = true;        // setting
    bool leaveMapTrip = false;        // setting
    bool inTownOrHideout = false;
    bool inMap = false;
    bool stashKnown = false;          // a stash object of the target domain in this area
    int  usedCells = 0;
    bool inventoryFull = false;       // a wanted item found no room
    int  stashWhenUsedCells = 40;
    int  tripWhenUsedCells = 52;
    bool leaderIdleOrAbsent = true;
    int  hostilesNear = 0;            // within tripNoEnemyRadius
    bool portalKeyBound = false;
    bool coolingDown = false;         // an automatic run failed a moment ago
    bool somethingToStash = true;     // the plan has at least one item to deposit
    bool grewSinceLastRun = true;     // something new since the last run (LastRun::Grew)
    bool tripPending = false;         // a leave-map trip is unfinished: we are in town / hideout away from its map
    bool stashBlocked = false;        // a run left items behind (tab full / missing): automatic runs wait
};

struct TriggerDecision {
    StashTrigger trigger = StashTrigger::None;
    bool         needsTrip = false;   // leave the map through an own portal around the run
    const char*  why = "";            // why nothing starts (or what starts): a key (lang/en.json)
};

inline TriggerDecision DecideStashTrigger(const TriggerInputs& in) {
    TriggerDecision d;
    auto none = [&d](const char* why) {
        d.trigger = StashTrigger::None;
        d.why = why;
        return d;
    };
    if (!in.enabled) return none(Key("stash_why_off"));
    if (in.tripPending && in.inTownOrHideout) {
        d.trigger = StashTrigger::LeaveMap;
        d.needsTrip = true;
        d.why = Key("stash_why_finishing_trip");
        return d;
    }
    if (in.manual) {
        if (in.inTownOrHideout) {
            d.trigger = StashTrigger::Manual;
            d.why = Key("stash_why_now");
            return d;
        }
        if (in.inMap && in.portalKeyBound) {
            d.trigger = StashTrigger::Manual;
            d.needsTrip = true;
            d.why = Key("stash_why_now_portal");
            return d;
        }
        return none(in.inMap ? Key("stash_why_now_no_portal_key") : Key("stash_why_now_wrong_area"));
    }
    // A full or missing tab does not empty itself: an automatic run (a portal
    // trip each time) would only leave the same items behind again.
    if (in.stashBlocked) return none(Key("stash_why_blocked"));
    if (in.coolingDown) return none(Key("stash_why_cooling_down"));
    const bool full = in.inventoryFull;
    if (in.inTownOrHideout) {
        if (!in.opportunistic) return none(Key("stash_why_town_off"));
        if (!in.stashKnown) return none(Key("stash_why_no_stash"));
        if (in.usedCells < in.stashWhenUsedCells && !full) return none(Key("stash_why_below_threshold"));
        if (!in.somethingToStash) return none(Key("stash_why_nothing"));
        if (!in.grewSinceLastRun) return none(Key("stash_why_nothing_new"));
        if (!in.leaderIdleOrAbsent) return none(Key("stash_why_leader_moving"));
        d.trigger = StashTrigger::Opportunistic;
        d.why = Key("stash_why_full_enough");
        return d;
    }
    if (in.inMap) {
        if (!in.leaveMapTrip) return none(Key("stash_why_trip_off"));
        if (!in.portalKeyBound) return none(Key("stash_why_no_portal_key"));
        if (in.usedCells < in.tripWhenUsedCells && !full) return none(Key("stash_why_below_trip_threshold"));
        if (!in.somethingToStash) return none(Key("stash_why_nothing"));
        if (!in.grewSinceLastRun) return none(Key("stash_why_nothing_new"));
        if (in.hostilesNear > 0) return none(Key("stash_why_enemies"));
        d.trigger = StashTrigger::LeaveMap;
        d.needsTrip = true;
        d.why = Key("stash_why_trip");
        return d;
    }
    return none(Key("stash_why_wrong_area"));
}

// An unfinished leave-map trip while no run is on. The bot may have been paused or
// interrupted in the town / hideout and played on since.
enum class TripState : uint8_t { Unfinished = 0, BackInMap, LeaderHere, Elsewhere };

inline TripState JudgeTrip(const World& w, uint32_t originArea, const std::string& originAreaId) {
    const GameGate& g = w.gate;
    const bool away = g.areaCounter != originArea;
    // Over for good, not only while he is in sight: the way back would leave him.
    if (g.isTown || g.isHideout) return away && w.leader.visible ? TripState::LeaderHere : TripState::Unfinished;
    if (g.areaId.empty()) return TripState::Unfinished;
    if (g.areaId == originAreaId) return TripState::BackInMap;
    return away ? TripState::Elsewhere : TripState::Unfinished;
}

// What the last finished run left in the backpack: an automatic run needs something new
// since then, or it would only repeat itself (in a map with a portal trip each time).
class LastRun {
public:
    // `usedCells` right after the deposit (< 0: not readable); `leftItems`: the stash did not take some items.
    void Note(int usedCells, bool leftItems) {
        if (usedCells < 0) return;
        m_used = usedCells;
        m_left = leftItems;
    }
    void Observe(int usedCells) {
        if (m_used >= 0 && usedCells < m_used) m_used = usedCells;
    }
    // More cells in use than then; or no room for a wanted item (`full`), unless the run
    // left items it could not deposit: they are what fills the backpack, not something new.
    bool Grew(int usedCells, bool full) const { return m_used < 0 || usedCells > m_used || (full && !m_left); }

private:
    int  m_used = -1;
    bool m_left = false;
};

// Failed runs of one area: after a few the automatic ones stop there. By the area's id,
// not our area counter: a portal trip ends in the same map under a new counter.
class RunFailures {
public:
    static constexpr int kPerArea = 3;

    void Observe(const std::string& areaId) {
        if (areaId != m_areaId) m_count = 0;
    }
    void Note(const std::string& areaId) {
        Observe(areaId);
        m_areaId = areaId;
        ++m_count;
    }
    void Clear() { m_count = 0; }
    bool Exhausted() const { return m_count >= kPerArea; }

private:
    std::string m_areaId;
    int         m_count = 0;
};

// The stash object of the domain to use: the unskinned object (rank 2) before a
// skin / affinity / pet stash (rank 1), each nearest first; nullptr when none.
inline const Interactable* PickStashObject(const std::vector<Interactable>& list, bool guild, const Vec2& self) {
    const InteractKind want = guild ? InteractKind::GuildStash : InteractKind::Stash;
    const Interactable* best = nullptr;
    int bestRank = -1;
    float bestD = 0.f;
    for (const auto& it : list) {
        if (it.kind != want) continue;
        int rank = it.path.empty() ? 1 : StashPathRank(it.path, guild);
        if (rank <= 0) rank = 1;   // classified as this domain by the host list
        const float d = Dist(it.grid, self);
        if (!best || rank > bestRank || (rank == bestRank && d < bestD)) {
            best = &it;
            bestRank = rank;
            bestD = d;
        }
    }
    return best;
}

// "The leader has not moved for N ms": position-based (the speed EMA lags), and
// reset whenever it was not fed for a while (no evidence in between).
class LeaderIdleTracker {
public:
    void Update(bool visible, const Vec2& pos, uint64_t now) {
        const bool gap = m_lastMs == 0 || now < m_lastMs || now - m_lastMs > kGapMs;
        m_lastMs = now;
        if (!visible) {
            m_since = 0;
            m_have = false;
            return;
        }
        if (gap || !m_have || Dist(pos, m_anchor) > kMoveCells) {
            m_anchor = pos;
            m_have = true;
            m_since = now;
        }
    }
    bool IdleFor(uint64_t now, int ms) const {
        return m_since != 0 && now >= m_since && now - m_since >= static_cast<uint64_t>(ms < 0 ? 0 : ms);
    }
    uint64_t Since() const { return m_since; }

private:
    static constexpr uint64_t kGapMs = 400;
    static constexpr float kMoveCells = 1.5f;
    uint64_t m_lastMs = 0;
    uint64_t m_since = 0;
    Vec2     m_anchor;
    bool     m_have = false;
};

struct TabInfo {
    int         index = -1;
    int         active = -1;          // 1 selected, 0 not, -1 unknown
    bool        onScreen = false;
    float       x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    std::string name;

    Vec2 Center() const { return {x + w * 0.5f, y + h * 0.5f}; }
    bool Clickable() const { return onScreen && w > 1.f && h > 1.f; }
};

// Index of the tab named `wanted` (trimmed, case-insensitive), -1 when none.
inline int FindTab(const std::vector<TabInfo>& tabs, std::string_view wanted) {
    const std::string key = FoldCase(Trim(wanted));
    if (key.empty()) return -1;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (FoldCase(Trim(tabs[i].name)) == key) return static_cast<int>(i);
    return -1;
}

enum class TabAction : uint8_t {
    AlreadyActive = 0,  // the wanted tab is selected
    Click,           // click its rect
    OpenList,        // its list entry is hidden: click the list toggle first
    NotFound,        // no tab of that name
    NotVisible       // found, but not on screen and no toggle to open its list
};

// How to select the tab at place `i` of the list (-1: not in it).
inline TabAction DecideTab(const std::vector<TabInfo>& tabs, bool toggleClickable, int i) {
    if (i < 0) return TabAction::NotFound;
    const TabInfo& t = tabs[static_cast<size_t>(i)];
    if (t.active == 1) return TabAction::AlreadyActive;
    if (t.Clickable()) return TabAction::Click;
    if (toggleClickable) return TabAction::OpenList;
    return TabAction::NotVisible;
}

// The selected tab, a TabInfo with active != 1 when the host cannot tell which it is.
inline TabInfo SelectedTab(const std::vector<TabInfo>& tabs) {
    for (const auto& t : tabs)
        if (t.active == 1) return t;
    return {};
}

// A tab of an earlier reading in a fresh one: by its place in the list and its name (two
// tabs may share a name), else by the name alone; -1 when it is gone.
inline int FindTabAgain(const std::vector<TabInfo>& tabs, const TabInfo& was) {
    const std::string key = FoldCase(Trim(was.name));
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].index == was.index && FoldCase(Trim(tabs[i].name)) == key) return static_cast<int>(i);
    return FindTab(tabs, was.name);
}

// "The open tab" is the one that was selected when the stash opened, not the one the bot
// clicked last.
enum class OpenTabStep : uint8_t {
    AsItIs = 0,   // the bot has clicked no tab yet: deposit into whatever is selected
    SwitchBack,   // select the remembered tab first
    Unknown       // the host could not name it: no deposit into a tab you did not choose
};

inline OpenTabStep DecideOpenTab(bool tabClicked, const TabInfo& openTab) {
    if (!tabClicked) return OpenTabStep::AsItIs;
    return openTab.active == 1 ? OpenTabStep::SwitchBack : OpenTabStep::Unknown;
}

enum class SwitchCheck : uint8_t { Switched = 0, NotYet, Unknown };

// After a tab click: is the wanted tab (place `i` of the list) selected now? The host's IsActive decides when
// it knows; else, for the own stash only, a changed open storage inventory id counts as the switch.
inline SwitchCheck CheckTabSwitched(const std::vector<TabInfo>& tabs, int i, int openIdBefore, int openIdNow, bool guild) {
    if (i >= 0) {
        const int a = tabs[static_cast<size_t>(i)].active;
        if (a == 1) return SwitchCheck::Switched;
        if (a == 0) return SwitchCheck::NotYet;
    }
    if (!guild && openIdBefore != 0 && openIdNow != 0 && openIdNow != openIdBefore) return SwitchCheck::Switched;
    return SwitchCheck::Unknown;
}

// The backpack's grid is on screen and readable: every deposit click is placed by it. A
// listing without the backpack carries an empty grid, which reads as the window's corner.
inline bool GridUsable(const InventoryState& inv) {
    return inv.backpackOpen && inv.backpack.valid && inv.backpack.cell > 1.f;
}

// The wanted stash itself is on screen: its storage grid is listed or, while a tab switch
// replaces that grid, the host's tab list of it says it is open (`tabsStatus` >= 0). The
// backpack alone proves nothing: a vendor and a trade show it too, and a Ctrl+click there
// sells or hands over the item.
inline bool StashPanelThere(const InventoryState& inv, bool guild, int tabsStatus) {
    if (tabsStatus >= 0) return true;
    return guild ? inv.guildOpen : inv.stashOpen && !inv.guildOpen;
}

// Whose window is on screen after a hold: you may have closed the stash the bot opened and
// opened something else.
enum class HeldPanel : uint8_t {
    Unknown = 0,  // not told yet: no click and no Esc
    Ours,         // the stash is still open
    Closed,       // nothing is open
    Yours         // the stash is not there, and something else may be
};

// `there`: StashPanelThere on this listing. Only a listing requested after the hold ended
// (`sinceMs`) counts; the stash may still be opening, so it gets `waitMs` to show.
inline HeldPanel JudgeHeldPanel(const InventoryState& inv, bool there, uint64_t sinceMs, uint64_t now, uint64_t waitMs) {
    if (inv.stamp >= sinceMs) {
        if (there) return HeldPanel::Ours;
        if (!inv.anyPanelOpen) return HeldPanel::Closed;
    }
    return now - sinceMs > waitMs ? HeldPanel::Yours : HeldPanel::Unknown;
}

// Per-item confirmation of a deposit: the rule of the host's Tracker (POEFixer/core/StashTransferPolicy.h).
//
// A Ctrl+click puts the item in flight for confirmWindowMs. In that time it is never clicked again and never
// given up on, and the queue goes on to the next item: the server queues moves, and a guild stash confirms
// only after a round trip. Only the item vanishing from a backpack listing scanned after the click confirms
// the move. Still present in a listing scanned after the window = one failed attempt; maxConfirmWindows of
// them = skipped. tabFullSkips skips in a row without a move between them = the tab is full: nothing is
// clicked any more, the items in flight still get the rest of their window. A hold ends the queue: StashTask
// plans again.

struct DepositParams {
    int clickDelayMs = 70;
    int confirmWindowMs = 1500;
    int maxConfirmWindows = 3;
    int tabFullSkips = 3;
};

class DepositQueue {
public:
    enum class State : uint8_t { Running = 0, Done, TabFull };
    enum class ItemState : uint8_t { Pending = 0, InFlight, Moved, Skipped, Gone };

    struct Entry {
        uintptr_t item = 0;
        ItemState state = ItemState::Pending;
        int       attempts = 0;
        uint64_t  clickMs = 0;
        uint64_t  deadline = 0;
        bool      present = true;     // in the latest listing
    };

    // `items` in click order (largest first); duplicates and 0 are ignored.
    void Begin(const std::vector<uintptr_t>& items, const DepositParams& p, uint64_t now) {
        m_entries.clear();
        m_entries.reserve(items.size());
        for (uintptr_t it : items) {
            if (it == 0) continue;
            bool dup = false;
            for (const auto& e : m_entries)
                if (e.item == it) { dup = true; break; }
            if (dup) continue;
            Entry e;
            e.item = it;
            m_entries.push_back(e);
        }
        m_p = p;
        m_p.confirmWindowMs = std::max(1, m_p.confirmWindowMs);
        m_p.maxConfirmWindows = std::max(1, m_p.maxConfirmWindows);
        m_p.tabFullSkips = std::max(1, m_p.tabFullSkips);
        m_nextClickMs = now;
        m_lastStamp = 0;
        m_consecutiveSkips = 0;
        m_tabFull = false;
    }

    // A valid backpack listing whose scan was requested at `scanStampMs`.
    void OnListing(const std::vector<uintptr_t>& present, uint64_t scanStampMs) {
        if (scanStampMs > m_lastStamp) m_lastStamp = scanStampMs;
        for (auto& e : m_entries) {
            e.present = std::find(present.begin(), present.end(), e.item) != present.end();
            if (e.present) continue;
            const bool clicked = e.state == ItemState::InFlight || (e.state == ItemState::Pending && e.attempts > 0);
            if (clicked && scanStampMs > e.clickMs) {
                e.state = ItemState::Moved;   // a late confirmation of an expired window counts too
                m_consecutiveSkips = 0;
            } else if (e.state == ItemState::Pending && e.attempts == 0) {
                e.state = ItemState::Gone;    // removed by something else (you, the game)
            }
        }
    }

    // Expired windows and completion. Call every tick.
    State Update(uint64_t now) {
        for (auto& e : m_entries) {
            if (e.state != ItemState::InFlight || now < e.deadline) continue;
            if (m_lastStamp <= e.deadline || !e.present) continue;   // no evidence after the window yet
            if (e.attempts >= m_p.maxConfirmWindows) {
                e.state = ItemState::Skipped;
                ++m_consecutiveSkips;
            } else {
                e.state = ItemState::Pending;   // still here: click it again
            }
        }
        if (m_consecutiveSkips >= m_p.tabFullSkips) m_tabFull = true;
        // Every time, not only when it turns full: an item in flight at that moment becomes
        // Pending later, and Next() gives out none any more.
        if (m_tabFull)
            for (auto& e : m_entries)
                if (e.state == ItemState::Pending) e.state = ItemState::Skipped;
        for (const auto& e : m_entries)
            if (e.state == ItemState::InFlight || e.state == ItemState::Pending) return State::Running;
        return m_tabFull ? State::TabFull : State::Done;
    }

    // The item to click now; 0 = none (the click delay runs, everything is in
    // flight, or the group is finished).
    uintptr_t Next(uint64_t now) const {
        if (m_tabFull || now < m_nextClickMs) return 0;
        for (const auto& e : m_entries)
            if (e.state == ItemState::Pending && e.present) return e.item;
        return 0;
    }

    void OnClicked(uintptr_t item, uint64_t now) {
        for (auto& e : m_entries) {
            if (e.item != item) continue;
            e.state = ItemState::InFlight;
            ++e.attempts;
            e.clickMs = now;
            e.deadline = now + static_cast<uint64_t>(m_p.confirmWindowMs);
            break;
        }
        m_nextClickMs = now + static_cast<uint64_t>(std::max(0, m_p.clickDelayMs));
    }

    int Count(ItemState s) const {
        int n = 0;
        for (const auto& e : m_entries)
            if (e.state == s) ++n;
        return n;
    }
    int  Moved() const { return Count(ItemState::Moved); }
    int  Skipped() const { return Count(ItemState::Skipped); }
    int  Total() const { return static_cast<int>(m_entries.size()); }
    bool TabFull() const { return m_tabFull; }
    int  ConsecutiveSkips() const { return m_consecutiveSkips; }

private:
    std::vector<Entry> m_entries;
    DepositParams      m_p;
    uint64_t           m_nextClickMs = 0;
    uint64_t           m_lastStamp = 0;
    int                m_consecutiveSkips = 0;
    bool               m_tabFull = false;
};

enum class CursorHold : uint8_t { Waiting = 0, Empty, Held, Unknown };

// Is an item on the cursor? Only a scan of the cursor's own inventory tells: no grid on
// screen shows it, so a full scan never reads it and only repeats an old reading. Just the
// reading asked for after Begin counts; without one in time the answer is Unknown.
class CursorCheck {
public:
    static constexpr uint64_t kWaitMs = 1500;

    void Begin(uint64_t now) { m_scan.Begin(now); }
    void Reset() { m_scan.End(); }
    bool Active() const { return m_scan.Active(); }
    bool ScanDue(uint64_t now) { return m_scan.SendDue(now); }
    // `ready`: the cursor's inventory was read in this area, by a scan that began at `stamp`.
    CursorHold Judge(uint64_t now, bool ready, uint64_t stamp, size_t items) {
        CursorHold h = CursorHold::Waiting;
        if (ready && m_scan.AnsweredBy(stamp)) h = items != 0 ? CursorHold::Held : CursorHold::Empty;
        else if (now - m_scan.SinceMs() >= kWaitMs) h = CursorHold::Unknown;
        if (h != CursorHold::Waiting) m_scan.End();
        return h;
    }

private:
    TargetedScan m_scan;
};

}  // namespace fb
