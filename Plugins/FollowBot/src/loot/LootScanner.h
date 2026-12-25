// Turns this tick's ground items (World::items) into resolved, filtered pickup candidates.
//
// Update does at most one pass per 150 ms: it resolves new items (cached per entity id until the area
// changes, at most 24 reads per pass, an unreadable item retried at most once a second), prices, classifies
// and filters them, and judges whether each fits the backpack.
//
// Prices are looked up only while a rule uses them (the value rule, a category minimum) or the Diagnostics
// list is open, priceLookupBudget per pass: a host lookup that misses scans the whole price list. An answer
// is kept for the area under the item's identity (ItemPriceKey), or under the shown name on a host that
// cannot price by item. Magic and rare equipment has no price.
//
// Update (LootScanner.cpp, plugin build only) does nothing without an SDK; it calls UpdateWith, the core in
// LootScanCore.h. The unit tests link their own Update with a fake host.
//
// Threads: everything runs on the worker except RequestDiagnostics / Diagnostics, which the settings tab
// calls from the render thread.
#pragma once

#include "../brain/Task.h"
#include "LootFilter.h"
#include "LootHost.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace fb {

struct LootCandidate {
    GroundItem   item;
    LootItemInfo info;
    LootDecision decision;
    bool         fits = true;         // room in the backpack: a rectangle, a stack, or none needed
    bool         blacklisted = false; // gave up on it for a while (All() only)
};

// One row of the Diagnostics list (published for the render thread).
struct LootDiagRow {
    std::string  name;                // unique name, else base name, else the path's last part
    ItemCategory category = ItemCategory::Other;
    int          rarity = -1;
    int          stack = 1;
    float        dist = 0.f;
    bool         priceKnown = false;
    float        value = 0.f;         // LootSettings::currency, per stack
    bool         pick = false;
    const char*  reason = "";         // a key (lang/en.json), static
    bool         fits = true;
    bool         blacklisted = false;
};

struct LootDiagnostics {
    uint64_t     atMs = 0;
    std::vector<LootDiagRow> rows;    // resolved items within the scan radius, nearest first
    int          unresolved = 0;      // within the radius, not readable yet
    int          wanted = 0;          // rows with pick && !blacklisted
    int          blacklisted = 0;     // entries in the blacklist still running
    bool         inventoryValid = false;
    int          freeCells = 0;       // backpack (incl. items picked since the last read)
    bool         inventoryFull = false;
    size_t       priceMemo = 0;       // memoised price answers
    RefCurrency  currency = RefCurrency::Exalted;
};

class LootScanner {
public:
    void Update(BotContext& ctx);
    void UpdateWith(BotContext& ctx, ILootHost& host);
    void Clear();

    // Wanted items, nearest first (blacklisted ones excluded).
    const std::vector<LootCandidate>& Candidates() const { return m_candidates; }
    // Every resolved item of the last pass with its decision, nearest first.
    const std::vector<LootCandidate>& All() const { return m_all; }

    // The next Update runs a pass at once (after a pickup, the list changed).
    void RequestPass() { m_forcePass = true; }
    // A picked item is in the backpack before the next inventory read: `fits`
    // accounts for it until a read newer than the pickup arrives.
    void NotePickedUp(const LootItemInfo& info, uint64_t now);

    // Within the scan radius but not readable yet (last pass).
    int UnresolvedCount() const { return m_unresolved; }
    // Free backpack cells of the last pass, including picks not read back yet.
    int FreeCells() const { return m_freeCells; }
    // The last pass had a read backpack (else FreeCells is a guess: all of them).
    bool FreeCellsKnown() const { return m_freeCellsKnown; }
    // A pickup is counted on top of the last read, which may already hold it.
    bool PickupsPending() const { return !m_pending.empty(); }
    uint64_t Passes() const { return m_passes; }

    // Render thread: ask for a Diagnostics snapshot (published while asked for
    // within the last second) and read the latest one.
    void RequestDiagnostics(uint64_t nowMs) const { m_diagWantedMs.store(nowMs, std::memory_order_relaxed); }
    bool DiagnosticsWanted(uint64_t nowMs) const {
        const uint64_t t = m_diagWantedMs.load(std::memory_order_relaxed);
        return t != 0 && (t >= nowMs || nowMs - t <= 1000);
    }
    std::shared_ptr<const LootDiagnostics> Diagnostics() const {
        std::lock_guard<std::mutex> lock(m_diagMu);
        return m_diag;
    }

private:
    struct Entry {
        uintptr_t    address = 0;
        bool         resolved = false;
        int          tries = 0;
        uint64_t     retryAtMs = 0;
        LootItemInfo info;
        LootItemKeys keys;
        bool         priceDone = false;   // looked up (or nothing to look up)
        bool         priceTrusted = false;
        // Priced by name because the host could not read the item (its item data still downloading): asked
        // by item again from this time; 0 = not so.
        uint64_t     priceRetryAtMs = 0;
        float        unitChaos = 0.f, unitDivine = 0.f, unitExalt = 0.f;
        uint64_t     decidedFor = 0;      // settings fingerprint the decision belongs to
        LootDecision decision;
    };
    struct PriceMemo {
        bool  trusted = false;
        float chaos = 0.f, divine = 0.f, exalt = 0.f;
    };
    struct PendingPickup {
        std::string path;
        int         w = 1, h = 1, maxStack = 0;
        uint64_t    atMs = 0;
    };

    std::vector<LootCandidate> m_candidates;
    std::vector<LootCandidate> m_all;
    uint64_t m_lastUpdateMs = 0;
    uint32_t m_area = 0;
    bool     m_haveArea = false;
    bool     m_forcePass = false;

    std::unordered_map<uint32_t, Entry>         m_cache;
    std::unordered_map<std::string, PriceMemo>  m_prices;
    uint64_t m_priceRevision = 0;
    uint64_t m_pricesClearedMs = 0;
    uint64_t m_settingsHash = 0;
    LootNameMatcher m_include, m_exclude;
    std::vector<PendingPickup> m_pending;
    int      m_unresolved = 0;
    int      m_freeCells = kBackpackCells;
    bool     m_freeCellsKnown = false;
    uint64_t m_passes = 0;

    mutable std::mutex m_diagMu;
    std::shared_ptr<const LootDiagnostics> m_diag;
    mutable std::atomic<uint64_t> m_diagWantedMs{0};
};

}  // namespace fb
