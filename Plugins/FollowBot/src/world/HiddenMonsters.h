// HiddenMonsters.h - monsters that still lie in wait: underground, or placed for a
// wave that has not begun. The game lists them among the living ones under a buff
// that makes them hidden and impossible to damage: nobody can fight them yet, so
// they are no enemies nearby. Being untargetable is something else: a monster
// that burrows in the middle of a fight still counts. Pure: the caller reads the
// buffs (tested).
#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>

namespace fb {

// The BuffDefinitions ids that grant is_hidden_monster together with
// base_cannot_be_damaged. Other ids with "hidden_monster" in them grant neither.
inline bool IsHiddenMonsterBuff(std::string_view name) {
    return name.starts_with("hidden_monster") || name.starts_with("yugul_hidden_monster");
}

// The last answer per monster, refreshed with a bounded number of reads per tick.
class HiddenMonsters {
public:
    static constexpr int      kReadsPerTick = 24;
    static constexpr uint64_t kRefreshMs = 400;    // one that wakes is an enemy again within this
    static constexpr uint64_t kTrustMs = 1200;     // an answer that could not be refreshed: an enemy

    // Once per tick, before Check. Entity ids belong to one area.
    void BeginTick(uint64_t now, uint32_t area) {
        m_now = now;
        m_reads = 0;
        if (area != m_area) {
            m_area = area;
            m_known.clear();
        }
        if (now - m_prunedMs >= 2000) {
            m_prunedMs = now;
            std::erase_if(m_known, [now](const auto& e) { return now - e.second.readMs > 5000; });
        }
    }

    // `read(buffsAddr)`: whether the monster carries the buff now (false when its
    // buffs cannot be read). Not read yet = not hidden.
    template <class Read>
    bool Check(uint32_t id, uintptr_t buffsAddr, const Read& read) {
        if (buffsAddr == 0) return false;
        const auto it = m_known.find(id);
        const bool due = it == m_known.end() || m_now - it->second.readMs >= kRefreshMs;
        if (due && m_reads < kReadsPerTick) {
            ++m_reads;
            const bool hidden = read(buffsAddr);
            m_known[id] = {m_now, hidden};
            return hidden;
        }
        return it != m_known.end() && it->second.hidden && m_now - it->second.readMs <= kTrustMs;
    }

private:
    struct Entry {
        uint64_t readMs = 0;
        bool     hidden = false;
    };
    std::unordered_map<uint32_t, Entry> m_known;
    uint32_t m_area = 0;
    uint64_t m_now = 0;
    uint64_t m_prunedMs = 0;
    int      m_reads = 0;
};

}  // namespace fb
