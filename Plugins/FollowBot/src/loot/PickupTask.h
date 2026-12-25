// Picks up wanted ground items. An exclusive task; a vanish the bot follows preempts it (Brain).
//
// - Starts outside town / hideout only (unless lootInTownHideout), with the leader in sight and within
//   maxLeaderDistance of us and of the item (no such rule without a configured leader), and with no hostile
//   within enemyRadius of us or of the item (unless lootDuringCombat).
// - A wanted item without room sets mem.inventoryFull, which feeds the stash trigger; it is cleared once the
//   backpack has more free cells than at that moment (stashed or used up).
// - Each item: WorldClick, then VanishWatch. After maxAttempts failed attempts it is blacklisted for
//   blacklistMs; at once when no path leads to it or we got stuck on the way. A refused input (the game lost
//   focus, a stop is pending) costs no attempt.
// - A run ends Done after maxContinuousMs and yields to Follow for yieldCooldownMs. It ends Failed when the
//   leader left or is farther than maxLeaderDistance + preemptLeaderExtra, or enemies appear, and does not
//   start again for 1 s.
// - The scan radius decides what to start; a target under way is kept beyond it (the way round a wall). A run
//   that ends on a long way to a target the leader is still near counts as an attempt at it (OnALongWay), or
//   the same walk would begin again and again.
#pragma once

#include "../brain/Task.h"
#include "../travel/WorldClick.h"
#include "LootScanner.h"

#include <atomic>
#include <string>
#include <unordered_map>

namespace fb {

// The vanish check after a pickup click.
class VanishWatch {
public:
    enum class Result : uint8_t { Pending = 0, Vanished, TimedOut };

    // An empty item list may be a failed read rather than "everything picked
    // up": an item missing from an empty list must stay missing this long.
    static constexpr uint64_t kEmptyListConfirmMs = 300;
    // After the last step toward the item, the pickup gets this long to land.
    static constexpr uint64_t kAfterApproachMs = 400;
    // A step toward the item: the distance shrank by at least this much.
    static constexpr float kApproachStepCells = 0.2f;

    void Start(uint64_t clickMs, float distToItem, int waitMs, int movingWaitMs);
    Result Update(uint64_t now, bool present, bool listEmpty, float distToItem);
    uint64_t Deadline() const { return m_deadlineMs; }
    bool Approaching(uint64_t now) const { return m_lastApproachMs != 0 && now - m_lastApproachMs <= kAfterApproachMs; }

private:
    uint64_t m_deadlineMs = 0;
    uint64_t m_capMs = 0;
    uint64_t m_lastApproachMs = 0;
    uint64_t m_absentSinceMs = 0;
    float    m_minDist = 0.f;
};

class PickupTask : public Task {
public:
    const char* Name() const override { return Key("task_pickup"); }

    bool WantsToStart(BotContext& ctx);
    void Start(BotContext& ctx);
    TaskStatus Tick(BotContext& ctx) override;
    void Abort(BotContext& ctx) override;
    bool AllowsCasts(CastClass c) const override;
    // The panel listing is late after a long click (a slow cursor): the wait for the item goes on after it.
    bool KeepThroughHold(GateReason r) const override { return r == GateReason::PanelUnknown; }

    // Keeps the scanner (and its Diagnostics) live while the bot holds or is
    // stopped; does nothing unless the settings tab asked for Diagnostics
    // within the last second. The Brain calls it every tick before the gates.
    void Observe(BotContext& ctx);

    LootScanner& Scanner() { return m_scanner; }
    const LootScanner& Scanner() const { return m_scanner; }

    // Why the last run ended (empty while running / after a normal Done).
    const LocText& FailReason() const { return m_failReason; }
    // What the loot logic does or why it does not loot right now: a key (a
    // static string; safe to read from the render thread).
    const char* Status() const { return m_status.load(std::memory_order_relaxed); }
    // Items picked up since the bot started (render thread: atomic).
    int PickedTotal() const { return m_pickedTotal.load(std::memory_order_relaxed); }

private:
    enum class Phase : uint8_t { Choose = 0, Click, WaitVanish };

    void TrackArea(BotContext& ctx);
    void UpdateFullFlag(BotContext& ctx);
    void NoteNoRoom(BotContext& ctx);   // a wanted item found no room: the inventory-full flag
    const char* BlockReason(const BotContext& ctx) const;
    const char* PreemptReason(const BotContext& ctx) const;
    const LootCandidate* ChooseTarget(const BotContext& ctx, bool* anyNoRoom) const;
    bool StillWanted(const BotContext& ctx) const;
    // Still on the way to a target the leader has not walked away from: the way there is
    // what ends this run.
    bool OnALongWay(const BotContext& ctx) const;
    void BeginTarget(BotContext& ctx, const LootCandidate& c);
    // `why`: a key (lang/en.json).
    void AttemptFailed(BotContext& ctx, const char* why);
    void GiveUp(BotContext& ctx, const char* why);
    TaskStatus Finish(BotContext& ctx, TaskStatus st, const char* why, int cooldownMs);
    void AddMarkers(BotContext& ctx, uint32_t chosenId) const;
    void SetStatus(const char* s) { m_status.store(s, std::memory_order_relaxed); }

    LootScanner m_scanner;
    WorldClick  m_click;
    uint32_t    m_targetId = 0;
    uint64_t    m_startMs = 0;
    uint64_t    m_targetSinceMs = 0;   // when the approach to this target began
    std::unordered_map<uint32_t, int> m_attempts;

    Phase        m_phase = Phase::Choose;
    uint32_t     m_pendingId = 0;      // chosen by WantsToStart, taken by Start
    GroundItem   m_targetItem;
    LootItemInfo m_targetInfo;
    std::string  m_targetName;
    VanishWatch  m_vanish;
    bool         m_vanishRuns = false;     // m_vanish was started for this click
    float        m_clickDist = 0.f;        // cells to the item when it was clicked
    uint64_t     m_cooldownUntilMs = 0;
    uint32_t     m_area = 0;
    bool         m_haveArea = false;
    int          m_fullAtFreeCells = -1;   // free cells when the inventory-full flag was set
    int          m_pickedRun = 0;
    LocText      m_failReason;
    std::atomic<const char*> m_status{Key("loot_status_idle")};
    std::atomic<int>         m_pickedTotal{0};
    uint64_t     m_startedSession = 0;     // BotMemory::startedMs the total belongs to
};

}  // namespace fb
