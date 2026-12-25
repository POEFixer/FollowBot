// PanelWatch.cpp - see PanelWatch.h.
#include "PanelWatch.h"

#include "../core/LocText.h"

#include <algorithm>
#include <utility>

namespace fb {

namespace {
bool Contains(const std::vector<PanelGrid>& v, const PanelGrid& g) {
    return std::any_of(v.begin(), v.end(), [&g](const PanelGrid& o) { return o.SamePlace(g); });
}
}  // namespace

std::string PanelGridNames(const std::vector<PanelGrid>& grids, bool withPlace) {
    std::string out;
    for (const PanelGrid& g : grids) {
        if (!out.empty()) out += ", ";
        if (g.cols == 0) {
            out += g.name;
            continue;
        }
        out += g.name + " (id " + std::to_string(g.id) + ", " + std::to_string(g.cols) + "x" + std::to_string(g.rows);
        if (withPlace) out += Num(", at %.0f,%.0f, cell %.1f", g.x, g.y, g.cell);
        out += ")";
    }
    return out;
}

void PanelWatch::Ignore(const std::vector<PanelGrid>& grids) {
    for (const PanelGrid& g : grids) {
        if (Contains(m_ignored, g)) continue;
        m_ignored.push_back(g);
        m_newlyIgnored.push_back(g);
    }
}

std::vector<PanelGrid> PanelWatch::TakeNewlyIgnored() { return std::exchange(m_newlyIgnored, {}); }

void PanelWatch::OnEscSent(uint64_t now) {
    m_lastEscMs = now;
    if (m_ownMenu) {
        ++m_menuTries;
        return;
    }
    m_closeEscMs = now;
    m_atEsc = m_open;
}

void PanelWatch::Observe(const InventoryState& inv, const PanelWatchInput& in) {
    // The menu our press opened: there was no panel for it to close.
    if (m_closeEscMs != 0 && in.escapeMenu) {
        if (in.now - m_closeEscMs <= kMenuWithinMs && in.lastUserActivityMs <= m_closeEscMs) {
            m_ownMenu = true;
            m_menuTries = 0;
            Ignore(m_atEsc);
        }
        m_closeEscMs = 0;
        m_fruitless = 0;
    }
    // The menu a task's Esc opened. The time of that press is the last press: a menu the
    // task has closed itself may still read as open for a moment.
    if (in.escapeMenu && !m_ownMenu && in.taskEscMs != 0 && in.taskEscMs != m_taskEscSeen &&
        in.now - in.taskEscMs <= kMenuWithinMs && in.lastUserActivityMs <= in.taskEscMs) {
        m_taskEscSeen = in.taskEscMs;
        m_ownMenu = true;
        m_menuTries = 0;
        m_lastEscMs = in.taskEscMs;
    }
    if (m_ownMenu && (!in.escapeMenu || (m_menuTries >= kMenuEscTries && in.now - m_lastEscMs >= kEscEveryMs)))
        m_ownMenu = false;

    m_open.clear();
    if (!inv.listingFresh) {   // nothing is known to be open (the gates hold on that by themselves)
        m_sinceMs = 0;
        return;
    }
    m_ignored.erase(std::remove_if(m_ignored.begin(), m_ignored.end(),
                                   [&inv](const PanelGrid& g) { return !Contains(inv.openGrids, g); }),
                    m_ignored.end());
    if (in.botOwnsPanel) {
        m_sinceMs = 0;
        m_closeEscMs = 0;
        m_fruitless = 0;
        return;
    }

    // A press whose effect this listing shows: what it was meant to close is still there?
    if (m_closeEscMs != 0 && inv.stamp >= m_closeEscMs + kEscEffectMs) {
        m_closeEscMs = 0;
        std::vector<PanelGrid> stayed;
        for (const PanelGrid& g : m_atEsc)
            if (Contains(inv.openGrids, g)) stayed.push_back(g);
        // Panels can lie over each other and close one by one: only a press that closed none counts.
        m_fruitless = stayed.size() < m_atEsc.size() ? 0 : m_fruitless + 1;
        if (m_fruitless >= kFruitlessEscs) {
            Ignore(stayed);
            m_fruitless = 0;
        }
    }

    for (const PanelGrid& g : inv.openGrids)
        if (!Contains(m_ignored, g)) m_open.push_back(g);
    if (m_open.empty()) {
        m_sinceMs = 0;
        m_fruitless = 0;
    } else if (in.selfDead) {
        m_sinceMs = 0;
    } else if (m_sinceMs == 0) {
        m_sinceMs = in.now;
    }
}

}  // namespace fb
