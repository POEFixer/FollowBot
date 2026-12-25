// InventoryScan.h - which inventory scan to ask the host for, and when, and whose
// backpack reading to believe (design §5.1). Pure: no SDK (tests/test_stash.cpp).
//
// A full scan says which item grids are on screen, but the host reads a grid's items
// only while it is on screen and repeats its last reading otherwise. The bot runs with
// the inventory closed, so the backpack gets a targeted scan (always read) whenever its
// reading is old; while it is on screen the full scans keep it fresh and none is sent.
//
// The host keeps one request: a pending full scan swallows a targeted one, a later
// request replaces it. So the two are never sent together, and a targeted one is sent
// again until a reading that began after it arrives.
#pragma once

#include "InventoryModel.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace fb {

// One targeted scan, from the first request to its answer.
class TargetedScan {
public:
    static constexpr uint64_t kResendMs = 60;   // a few host ticks

    void Begin(uint64_t now) {
        m_sinceMs = now;
        m_sentMs = 0;
    }
    void End() { m_sinceMs = 0; }
    bool Active() const { return m_sinceMs != 0; }
    uint64_t SinceMs() const { return m_sinceMs; }
    // A reading whose scan began after Begin (host stamps and NowMs share one clock).
    bool AnsweredBy(uint64_t stamp) const { return Active() && stamp > m_sinceMs; }
    // True when the request goes out now: the first time, then every kResendMs.
    bool SendDue(uint64_t now) {
        if (!Active() || (m_sentMs != 0 && now - m_sentMs < kResendMs)) return false;
        m_sentMs = now;
        return true;
    }

private:
    uint64_t m_sinceMs = 0;
    uint64_t m_sentMs = 0;
};

class InventoryScans {
public:
    static constexpr uint64_t kListingEveryMs = 400, kListingEveryFastMs = 200;
    static constexpr uint64_t kListingDelayMs = 80;       // the host has served a full scan by then
    static constexpr uint64_t kBackpackEveryMs = 1000, kBackpackEveryFastMs = 500;
    static constexpr uint64_t kBackpackWaitMs = 300;      // unanswered: the panel listing goes on without it

    enum class Act : uint8_t { None = 0, ScanAll, ReadListing, ScanBackpack };

    void Reset() { *this = InventoryScans{}; }
    // When the listing that is read next (or was read last) was requested.
    uint64_t ListingRequestedMs() const { return m_listingMs; }
    // A backpack scan is out: read the backpack before Next.
    bool AwaitsBackpack() const { return m_backpack.Active(); }

    // What to do this tick. `backpackStamp`: when the scan of the latest backpack reading began (0 = none).
    Act Next(uint64_t now, bool fast, uint64_t backpackStamp) {
        if (m_listingPending) {
            if (now - m_listingMs < kListingDelayMs) return Act::None;
            m_listingPending = false;
            return Act::ReadListing;
        }
        if (m_backpack.Active()) {
            if (!m_backpack.AnsweredBy(backpackStamp) && now - m_backpack.SinceMs() < kBackpackWaitMs)
                return m_backpack.SendDue(now) ? Act::ScanBackpack : Act::None;
            m_backpack.End();
        }
        if (m_listingMs == 0 || now - m_listingMs >= (fast ? kListingEveryFastMs : kListingEveryMs)) {
            m_listingMs = now;
            m_listingPending = true;
            return Act::ScanAll;
        }
        // The stamp may lie a moment after `now`, which is when this tick began.
        if (now >= (std::max)(backpackStamp, m_backpackMs) + (fast ? kBackpackEveryFastMs : kBackpackEveryMs)) {
            m_backpackMs = now;
            m_backpack.Begin(now);
            m_backpack.SendDue(now);
            return Act::ScanBackpack;
        }
        return Act::None;
    }

private:
    uint64_t     m_listingMs = 0;       // the last full scan was requested
    bool         m_listingPending = false;
    TargetedScan m_backpack;
    uint64_t     m_backpackMs = 0;      // the last backpack scan was first requested
};

// One reading of the backpack's items.
struct BackpackReading {
    bool     ready = false;             // its items were really read (a listed inventory may never have been)
    uint32_t area = 0;                  // the area counter it belongs to
    uint64_t stamp = 0;                 // when its scan began
    std::vector<BagItem> items;
};

// Takes a new reading of this area (true) whose scan began at `notBefore` or later: the host
// hands out its last reading however old it is. Anything else leaves the state as it is: a
// backpack nobody has read yet is unknown, not empty.
inline bool TakeBackpack(InventoryState& st, uint32_t area, uint64_t notBefore, BackpackReading&& r) {
    if (!r.ready || r.area != area || r.stamp == 0 || r.stamp < notBefore || r.stamp == st.itemsStamp) return false;
    st.valid = true;
    st.itemsStamp = r.stamp;
    st.items = std::move(r.items);
    st.usedCells = ComputeOccupancy(st.items, st.occupied);
    st.freeCells = kBackpackCells - st.usedCells;
    return true;
}

}  // namespace fb
