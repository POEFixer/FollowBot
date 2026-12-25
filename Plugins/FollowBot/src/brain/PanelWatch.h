// PanelWatch.h - which item grids on screen are a panel the bot did not open,
// and what its Esc did about them. Pure: no SDK (tests/test_brain.cpp).
//
// The host's listing can name a grid that is no open panel (seen after a death:
// the hold "A panel is open" never ended). An Esc tells the two apart: it closes a
// real panel, and with no panel on screen it opens the game menu. So a grid the
// bot's own Esc did not close - the game menu opened instead, or two presses
// changed nothing - is ignored until it leaves the listing or moves, and the menu
// that Esc opened is closed again. The menu a task's own Esc opened (its panel was
// already gone) is closed the same way: the task does not run while the menu is up.
#pragma once

#include "../world/World.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fb {

// "MainInventory1 (id 1, 12x5)", joined with ", "; withPlace adds the position and
// the cell size. For the decision log.
std::string PanelGridNames(const std::vector<PanelGrid>& grids, bool withPlace = false);

struct PanelWatchInput {
    uint64_t now = 0;
    bool     escapeMenu = false;          // the game menu is open
    bool     botOwnsPanel = false;        // the stash task opened what is on screen
    bool     selfDead = false;            // no panel is timed: a respawn closes them
    uint64_t lastUserActivityMs = 0;      // 0 = none / not tracked
    uint64_t taskEscMs = 0;               // a task's last Esc (BotMemory::lastTaskEscMs), 0 = none
};

class PanelWatch {
public:
    static constexpr uint64_t kEscEveryMs = 1500;    // between two presses
    static constexpr uint64_t kEscEffectMs = 500;    // a listing scanned this long after a press shows its effect
    static constexpr uint64_t kMenuWithinMs = 2000;  // a menu this soon after a press was opened by it
    static constexpr int      kFruitlessEscs = 2;    // even: a menu that was not recognised is closed again
    static constexpr int      kMenuEscTries = 3;

    void Reset() { *this = PanelWatch{}; }
    void Observe(const InventoryState& inv, const PanelWatchInput& in);

    // A panel the bot did not open is on screen (from a fresh listing only).
    bool Foreign() const { return !m_open.empty(); }
    uint64_t SinceMs() const { return m_sinceMs; }                  // 0 = none
    const std::vector<PanelGrid>& Open() const { return m_open; }   // the grids that hold the bot
    const std::vector<PanelGrid>& Ignored() const { return m_ignored; }
    std::vector<PanelGrid> TakeNewlyIgnored();

    // The game menu on screen was opened by the bot's Esc: the bot closes it.
    bool OwnMenu() const { return m_ownMenu; }
    // There is something for an Esc to close and the last press had its time.
    bool EscDue(uint64_t now) const {
        return (m_ownMenu || Foreign()) && (m_lastEscMs == 0 || now - m_lastEscMs >= kEscEveryMs);
    }
    void OnEscSent(uint64_t now);

private:
    void Ignore(const std::vector<PanelGrid>& grids);

    std::vector<PanelGrid> m_open, m_ignored, m_newlyIgnored;
    std::vector<PanelGrid> m_atEsc;     // what the last press was meant to close
    uint64_t m_sinceMs = 0;
    uint64_t m_lastEscMs = 0;           // any press
    uint64_t m_closeEscMs = 0;          // a press for a panel whose effect is not judged yet (0 = none)
    int      m_fruitless = 0;           // presses for m_atEsc that changed nothing
    bool     m_ownMenu = false;
    int      m_menuTries = 0;
    uint64_t m_taskEscSeen = 0;         // the task's Esc a menu was already put down to: once per press
};

}  // namespace fb
