// StashSearch.h - when to ask the host for its wider entity scan (design §5.1).
// Pure: no SDK (tests/test_world.cpp).
//
// The scan finds a stash the entity list leaves out. It also brings back what
// sleeps, such as a player who has left the area, and hosts up to POEFixer 420
// do not mark those: the leader would stand there for good and his portal would
// never be followed. So it is asked for only while a stash of the wanted kind is
// looked for in a town or hideout: a short time after entering, longer when none
// is known yet, and whenever a run looks for its stash. A stash stays known until
// the area changes (InteractableMemory).
#pragma once

#include <cstdint>

namespace fb {

class StashSearch {
public:
    // Counted from the host's first answer. The first list can lack a stash that still
    // sleeps, and one from the entity list may be a pet's or an affinity stash.
    static constexpr uint64_t kSettleMs = 1000;
    static constexpr uint64_t kGiveUpMs = 5000;   // none so far: there is none within reach

    void Reset() { *this = StashSearch{}; }

    // Every tick in a town or hideout: whether the scan is wanted now. `known`: a stash
    // of the wanted kind is known in this area; `forRun`: a stash run is looking for one.
    bool Wants(uint64_t now, uint32_t area, bool guild, bool known, bool forRun) {
        if (!m_have || area != m_area || guild != m_guild) {
            Reset();
            m_have = true;
            m_area = area;
            m_guild = guild;
        }
        if (forRun && !known) return true;
        return m_answeredMs == 0 || now - m_answeredMs < (known ? kSettleMs : kGiveUpMs);
    }
    void Answered(uint64_t now) {
        if (m_answeredMs == 0) m_answeredMs = now;
    }
    // The host's list was read in this area: what it held stays worth showing.
    bool HasAnswer(uint32_t area) const { return m_have && area == m_area && m_answeredMs != 0; }

private:
    bool     m_have = false;
    uint32_t m_area = 0;
    bool     m_guild = false;
    uint64_t m_answeredMs = 0;   // the host's first list since the search began (0 = none yet)
};

}  // namespace fb
