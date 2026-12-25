// PathPlanner.cpp - see PathPlanner.h.
#include "PathPlanner.h"

#include "../core/LocText.h"

#include <algorithm>

namespace fb {

const char* PlanStatusName(PlanStatus s) {
    switch (s) {
        case PlanStatus::Idle:         return Key("plan_idle");
        case PlanStatus::NoGrid:       return Key("plan_no_grid");
        case PlanStatus::AtGoal:       return Key("plan_at_goal");
        case PlanStatus::Path:         return Key("plan_path");
        case PlanStatus::Direct:       return Key("plan_direct");
        case PlanStatus::KeptPrevious: return Key("plan_kept_previous");
        case PlanStatus::Unreachable:  return Key("plan_unreachable");
    }
    return Key("common_unknown");
}

ReplanReason DecideReplan(const PlannerState& st, const Vec2& player, const Vec2& goal, uint64_t now,
                          uint64_t navGeneration, uint64_t overlayGeneration, const PlannerParams& p) {
    if (st.retryAfterMs != 0 && now < st.retryAfterMs) return ReplanReason::None;
    if (!st.hasPath || st.path.empty()) return ReplanReason::NoPath;
    if (st.requested) return ReplanReason::Requested;
    if (navGeneration != st.navGeneration || overlayGeneration != st.overlayGeneration) return ReplanReason::NavChanged;
    const float remaining = RemainingLength(player, st.path);
    const float moveLimit = (std::max)(p.goalMoveMinCells, p.goalMoveFraction * remaining);
    if (Dist(goal, st.planGoal) > moveLimit) return ReplanReason::GoalMoved;
    if (PolylineDistance(player, st.path) > p.corridorCells) return ReplanReason::OffCorridor;
    if (now >= st.planMs && now - st.planMs >= static_cast<uint64_t>(p.replanMs)) return ReplanReason::Timer;
    return ReplanReason::None;
}

void PathPlanner::SetGrid(std::shared_ptr<const NavGrid> grid) {
    if (grid == m_grid) return;
    m_grid = std::move(grid);
    m_overlay.Clear();
    Clear();
}

void PathPlanner::Clear() {
    m_state = PlannerState{};
    m_unreachableStreak = 0;
    m_status = m_planned = PlanStatus::Idle;
    m_lastSuccessMs = 0;
    m_lastFail = AStarFail::None;
}

bool PathPlanner::LineOfSight(const Vec2& a, const Vec2& b, int minClearance) const {
    return m_grid && fb::LineOfSight(*m_grid, &m_overlay, a, b, minClearance);
}

bool PathPlanner::SightLine(const Vec2& a, const Vec2& b) const {
    return m_grid && fb::LineOfSight(*m_grid, nullptr, a, b, 1);
}

bool PathPlanner::IsWalkable(const Vec2& p) const {
    return m_grid && IsPassable(*m_grid, &m_overlay, NavGrid::CellOf(p.x), NavGrid::CellOf(p.y));
}

bool PathPlanner::SnapToWalkable(const Vec2& in, Vec2& out, int radius) const {
    if (!m_grid) {
        out = in;
        return false;
    }
    const int cx = NavGrid::CellOf(in.x), cy = NavGrid::CellOf(in.y);
    if (IsPassable(*m_grid, &m_overlay, cx, cy)) {
        out = in;
        return true;
    }
    int ox = 0, oy = 0;
    if (!NearestPassable(*m_grid, &m_overlay, cx, cy, radius, ox, oy)) return false;
    out = NavGrid::CellCenter(ox, oy);
    return true;
}

PlanStatus PathPlanner::Update(const Vec2& player, const Vec2& goal, uint64_t now, uint64_t pursuit) {
    if (pursuit != m_pursuit) {
        Clear();
        m_pursuit = pursuit;
    }
    if (m_overlay.Expire(now)) m_state.requested = true;
    if (!m_grid) {
        m_state.hasPath = true;
        m_state.path = {player, goal};
        m_state.planGoal = goal;
        m_status = PlanStatus::NoGrid;
        return m_status;
    }
    if (Dist(player, goal) < 1.0f) {
        m_status = PlanStatus::AtGoal;
        return m_status;
    }
    const uint64_t navGen = m_grid->Generation();
    const uint64_t ovGen = m_overlay.Generation();
    const ReplanReason reason = DecideReplan(m_state, player, goal, now, navGen, ovGen, m_params);
    if (reason == ReplanReason::None) {
        m_status = m_planned;   // what it said before a tick at the goal
        return m_status;
    }
    m_state.requested = false;
    m_state.navGeneration = navGen;
    m_state.overlayGeneration = ovGen;
    const auto planned = [this](PlanStatus s) {
        m_planned = m_status = s;
        return s;
    };

    // Short, clear moves need no search.
    if (Dist(player, goal) <= m_params.directLosMaxCells && LineOfSight(player, goal, 1)) {
        m_state.hasPath = true;
        m_state.path = {player, goal};
        m_state.planGoal = goal;
        m_state.planMs = now;
        m_state.retryAfterMs = 0;
        m_lastSuccessMs = now;
        m_lastFail = AStarFail::None;
        m_unreachableStreak = 0;
        return planned(PlanStatus::Direct);
    }

    bool searched = false;
    const auto search = [&] {
        AStarResult found = FindPath(*m_grid, &m_overlay, player, goal, m_params.astar);
        if (found.iterations > 0) {
            searched = true;
            ++m_searches;
        }
        return found;
    };
    AStarResult r = search();
    if ((!r.found || r.path.empty()) && m_overlay.DropBlocks()) {
        // A temporary block only guesses what the character snagged on. In a narrow
        // passage it closes the only way: drop it and search again, so the walk goes
        // on and the stuck recovery takes its next step (a door, for one).
        m_state.overlayGeneration = m_overlay.Generation();
        r = search();
    }
    if (r.found && !r.path.empty()) {
        m_state.hasPath = true;
        m_state.path = std::move(r.path);
        if (m_state.path.front() != player) m_state.path.insert(m_state.path.begin(), player);
        m_state.planGoal = goal;
        m_state.planMs = now;
        m_state.retryAfterMs = 0;
        m_lastSuccessMs = now;
        m_lastFail = AStarFail::None;
        m_unreachableStreak = 0;
        return planned(PlanStatus::Path);
    }

    m_lastFail = r.fail;
    m_state.planMs = now;
    m_state.retryAfterMs = searched ? now + static_cast<uint64_t>(m_params.failRetryMs) : 0;
    // Keep a path planned a moment ago: one failed search (a goal standing on an
    // unwalkable cell for a tick) must not stop the walk.
    if (m_state.hasPath && m_lastSuccessMs != 0 && now - m_lastSuccessMs < static_cast<uint64_t>(m_params.failKeepMs))
        return planned(PlanStatus::KeptPrevious);
    if (LineOfSight(player, goal, 1)) {
        m_state.hasPath = true;
        m_state.path = {player, goal};
        m_state.planGoal = goal;
        m_unreachableStreak = 0;
        return planned(PlanStatus::Direct);
    }
    m_state.hasPath = false;
    m_state.path.clear();
    if (!searched) return planned(PlanStatus::Unreachable);   // judged anew next tick, at no cost
    // The backoff holds every search off, not only one for the same goal: a goal
    // moving about out of reach would otherwise re-run a full search (up to
    // astar.maxIterations) every failRetryMs.
    int backoff = (std::max)(m_params.unreachableBackoffMs, 0);
    for (int i = 0; i < m_unreachableStreak && backoff < m_params.unreachableBackoffMaxMs; ++i) backoff *= 2;
    backoff = (std::max)(m_params.unreachableBackoffMs, (std::min)(backoff, m_params.unreachableBackoffMaxMs));
    if (m_unreachableStreak < 16) ++m_unreachableStreak;
    m_state.retryAfterMs = now + static_cast<uint64_t>(backoff < 0 ? 0 : backoff);
    return planned(PlanStatus::Unreachable);
}

}  // namespace fb
