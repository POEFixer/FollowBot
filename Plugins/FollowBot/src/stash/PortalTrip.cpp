#include "PortalTrip.h"

#include "../common/BotLog.h"
#include "../input/Actuator.h"
#include "../move/Mover.h"
#include "../travel/TravelLogic.h"

#include <algorithm>

namespace fb {

namespace {

constexpr int      kMaxPresses = 2;            // the portal key, when no portal shows up
constexpr float    kReturnRadius = 40.f;       // cells around the arrival point
constexpr float    kReturnRadiusResume = 80.f; // cells around us (no arrival point)
constexpr uint64_t kArrivalSettleMs = 2000;    // after arriving: for the area's id and our character to be read
constexpr int      kPressRetryMs = 3000;       // keep retrying a refused key press this long
constexpr int      kApproachTimeoutMs = 15000;

// Portal kinds, read live (PoE2 1.0): our own portal opened in a map is a Map Return portal;
// behind it, in the hideout, stand only the map device's portals, and each leads back into
// the map. In a map a new Map Device portal is never ours. 0 not set yet, -1 unread.
bool UnknownType(int t) { return t <= travel::kPortalUninitialised; }
bool LeaveType(int t) {
    return UnknownType(t) || t == travel::kPortalPlayer || t == travel::kPortalTown || t == travel::kPortalMapReturn;
}
bool ReturnType(int t) { return LeaveType(t) || t == travel::kPortalMapDevice; }

WorldClickParams ClickParams(const BotContext& ctx) {
    const TravelSettings& t = ctx.p.travel;
    WorldClickParams wp;
    wp.interactRange = t.interactRange;
    wp.dwellMs = t.hoverDwellMs;
    wp.holdMs = t.pressHoldMs;
    wp.reHovers = t.reHovers;
    wp.heightFactor = t.tallObjectHeightFactor;
    wp.approachTimeoutMs = kApproachTimeoutMs;
    return wp;
}

WorldClickTarget TargetOf(const Interactable& it) {
    WorldClickTarget t;
    t.id = it.id;
    t.grid = it.grid;
    t.world = it.world;
    t.modelHeight = it.modelHeight;
    t.targetableAddr = it.targetableAddr;
    return t;
}

}  // namespace

const Interactable* PortalTrip::FindNewPortal(const std::vector<Interactable>& list, const std::vector<uint32_t>& before,
                                              const Vec2& self, float radius) {
    const Interactable* best = nullptr;
    float bestD = radius;
    for (const auto& it : list) {
        if (it.kind != InteractKind::Portal || !LeaveType(it.portalType)) continue;
        if (std::find(before.begin(), before.end(), it.id) != before.end()) continue;
        const float d = Dist(it.grid, self);
        if (d <= bestD) {
            bestD = d;
            best = &it;
        }
    }
    return best;
}

const Interactable* PortalTrip::FindReturnPortal(const std::vector<Interactable>& list, const Vec2& from, float radius) {
    const Interactable* best = nullptr;
    int bestScore = -1;
    float bestD = 0.f;
    for (const auto& it : list) {
        if (it.kind != InteractKind::Portal || !ReturnType(it.portalType)) continue;
        const float d = Dist(it.grid, from);
        if (d > radius) continue;
        const int score = (it.targetable ? 2 : 0) + (UnknownType(it.portalType) ? 0 : 1);
        if (!best || score > bestScore || (score == bestScore && d < bestD)) {
            best = &it;
            bestScore = score;
            bestD = d;
        }
    }
    return best;
}

const char* PortalTrip::PhaseText() const {
    switch (m_phase) {
        case Phase::Idle:       return "";
        case Phase::Press:      return Key("trip_phase_press");
        case Phase::WaitPortal: return Key("trip_phase_wait_portal");
        case Phase::FindReturn: return Key("trip_phase_find_return");
        case Phase::Click:
            return m_click.CurrentPhase() == WorldClick::Phase::Approach ? Key("trip_phase_walking") : Key("trip_phase_clicking");
        case Phase::WaitArea:   return Key("trip_phase_wait_area");
        case Phase::Done:       return m_returning ? Key("trip_phase_back") : Key("trip_phase_arrived");
        case Phase::Failed:     return Key("task_status_failed");
    }
    return "";
}

TripStatus PortalTrip::Fail(BotContext& ctx, const LocText& why, TripStatus st) {
    m_click.Abort(ctx);
    ctx.mover.Stop(ctx.act);
    m_fail = why;
    m_phase = Phase::Failed;
    m_failStatus = st;
    ctx.log.Add(LogCat::Stash, TrF(st == TripStatus::Stranded ? Key("log_trip_stranded") : Key("log_trip_failed"),
                                   {{"why", why}}));
    return st;
}

void PortalTrip::Abort(BotContext& ctx) {
    m_click.Abort(ctx);
    if (m_phase != Phase::Done && m_phase != Phase::Failed) m_phase = Phase::Idle;
}

void PortalTrip::ShiftTimers(uint64_t gap) {
    m_phaseMs += gap;
    if (m_clickMs) m_clickMs += gap;
    if (m_arrivedMs) m_arrivedMs += gap;
}

void PortalTrip::BeginLeave(BotContext& ctx) {
    const World& w = ctx.w;
    m_fail.clear();
    m_phaseMs = ctx.now;
    m_startArea = w.gate.areaCounter;
    m_phase = Phase::Press;
    m_returning = false;
    m_before.clear();
    m_portalId = 0;
    m_presses = 0;
    m_clicks = 0;
    m_clickMs = 0;
    m_arrivedMs = 0;
    m_haveArrival = false;
    m_failStatus = TripStatus::Failed;
    BotMemory::StashTrip& t = ctx.mem.trip;
    t.active = true;
    t.originArea = w.gate.areaCounter;
    t.originAreaId = w.gate.areaId;
    if (w.gate.areaId.empty()) ctx.log.Add(LogCat::Stash, Tr("log_trip_leaving_map"));
    else ctx.log.Add(LogCat::Stash, TrF("log_trip_leaving", {{"area", w.gate.areaId}}));
}

void PortalTrip::BeginReturn(BotContext& ctx) {
    const World& w = ctx.w;
    m_click.Abort(ctx);
    m_fail.clear();
    m_phaseMs = ctx.now;
    m_startArea = w.gate.areaCounter;
    m_phase = Phase::FindReturn;
    m_returning = true;
    m_portalId = 0;
    m_clicks = 0;
    m_clickMs = 0;
    m_arrivedMs = 0;
    m_failStatus = TripStatus::Stranded;
    if (m_haveArrival && m_arrivalArea != w.gate.areaCounter) m_haveArrival = false;   // from another visit
    if (!m_haveArrival) ctx.log.Add(LogCat::Stash, Tr("log_trip_returning_nearest"));
}

void PortalTrip::StartClick(BotContext& ctx, const Interactable& portal) {
    m_portalId = portal.id;
    m_clicks = 0;
    m_phase = Phase::Click;
    m_phaseMs = ctx.now;
    m_click.Start(TargetOf(portal), ClickParams(ctx), ctx.now);
    ctx.log.Add(LogCat::Stash, TrF(m_returning ? Key("log_trip_portal_back") : Key("log_trip_portal"),
                                   {{"id", Num("%u", portal.id)},
                                    {"x", Num("%.0f", portal.grid.x)},
                                    {"y", Num("%.0f", portal.grid.y)},
                                    {"type", Num("%d", portal.portalType)}}));
}

bool PortalTrip::AreaUnread(const BotContext& ctx) const {
    const std::string& id = ctx.w.gate.areaId;
    return ctx.now - m_arrivedMs < kArrivalSettleMs && (id.empty() || id == ctx.mem.trip.originAreaId);
}

TripStatus PortalTrip::TickLeave(BotContext& ctx) {
    const World& w = ctx.w;
    const StashSettings& s = ctx.p.stash;
    ctx.req.interactablesNow = true;
    if ((m_phase == Phase::Press || m_phase == Phase::WaitPortal) && w.gate.areaCounter != m_startArea) {
        // You walked on while the run was held: leave from here, or stash right here.
        if (w.gate.isTown || w.gate.isHideout) {
            ctx.mem.trip = BotMemory::StashTrip{};
            m_phase = Phase::Done;
            return TripStatus::Arrived;
        }
        if (m_arrivedMs == 0) m_arrivedMs = ctx.now;
        if (AreaUnread(ctx)) return TripStatus::Running;   // it may be a town: no portal key yet
        BeginLeave(ctx);
    }
    const bool enemies = s.tripNoEnemyRadius > 0.f && w.CountMonstersNear(w.self.grid, s.tripNoEnemyRadius) > 0;
    switch (m_phase) {
        case Phase::Press: {
            if (s.portalKey == 0) {
                ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, Tr("trip_fail_no_key"), TripStatus::Failed);
            }
            if (enemies) {
                ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, Tr("trip_fail_enemies"), TripStatus::Failed);
            }
            ctx.mover.Stop(ctx.act);
            m_before.clear();
            for (const auto& it : w.interactables)
                if (it.kind == InteractKind::Portal) m_before.push_back(it.id);
            const ActResult r = ctx.act.TapKey(s.portalKey, 40);
            if (r != ActResult::Ok) {
                if (ctx.now - m_phaseMs > static_cast<uint64_t>(kPressRetryMs)) {
                    ctx.mem.trip = BotMemory::StashTrip{};
                    return Fail(ctx, TrF("trip_fail_key_press", {{"why", Tr(ActResultName(r))}}), TripStatus::Failed);
                }
                return TripStatus::Running;
            }
            ++m_presses;
            m_phase = Phase::WaitPortal;
            m_phaseMs = ctx.now;
            ctx.log.Add(LogCat::Stash, TrF("log_trip_key_pressed", {{"press", Num("%d", m_presses)}, {"max", Num("%d", kMaxPresses)}}));
            return TripStatus::Running;
        }
        case Phase::WaitPortal: {
            if (enemies) {
                ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, Tr("trip_fail_enemies"), TripStatus::Failed);
            }
            if (const Interactable* p = FindNewPortal(w.interactables, m_before, w.self.grid, s.portalSearchCells)) {
                StartClick(ctx, *p);
                return TripStatus::Running;
            }
            if (ctx.now - m_phaseMs >= static_cast<uint64_t>(s.portalWaitMs)) {
                if (m_presses < kMaxPresses) {
                    ctx.log.Add(LogCat::Stash, TrF("log_trip_press_again", {{"ms", Num("%d", s.portalWaitMs)}}));
                    m_phase = Phase::Press;
                    m_phaseMs = ctx.now;
                    return TripStatus::Running;
                }
                ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, Tr("trip_fail_no_portal"), TripStatus::Failed);
            }
            return TripStatus::Running;
        }
        case Phase::Click:
        case Phase::WaitArea:
            return TickClickAndArea(ctx);
        case Phase::Done:
            return TripStatus::Arrived;
        case Phase::Failed:
            return m_failStatus;
        case Phase::Idle:
        case Phase::FindReturn:
            break;
    }
    return Fail(ctx, Tr("trip_fail_not_started"), TripStatus::Failed);
}

TripStatus PortalTrip::TickReturn(BotContext& ctx) {
    const World& w = ctx.w;
    switch (m_phase) {
        case Phase::FindReturn: {
            if (w.gate.areaCounter != m_startArea) {
                // You took a portal while the run was held: there is no way back to look for here.
                m_phase = Phase::WaitArea;
                return TickClickAndArea(ctx);
            }
            ctx.req.interactablesNow = true;
            const Vec2 from = m_haveArrival ? m_arrival : w.self.grid;
            const float radius = m_haveArrival ? kReturnRadius : kReturnRadiusResume;
            if (const Interactable* p = FindReturnPortal(w.interactables, from, radius)) {
                StartClick(ctx, *p);
                return TripStatus::Running;
            }
            const int waitMs = (std::max)(ctx.p.stash.portalWaitMs, 3000);
            if (ctx.now - m_phaseMs >= static_cast<uint64_t>(waitMs)) {
                m_haveArrival = false;   // nothing there: the next try looks around us, and farther
                return Fail(ctx, Tr("trip_fail_no_way_back"), TripStatus::Stranded);
            }
            return TripStatus::Running;
        }
        case Phase::Click:
        case Phase::WaitArea:
            return TickClickAndArea(ctx);
        case Phase::Done:
            return TripStatus::Arrived;
        case Phase::Failed:
            return m_failStatus;
        case Phase::Idle:
        case Phase::Press:
        case Phase::WaitPortal:
            break;
    }
    return Fail(ctx, Tr("trip_fail_back_not_started"), TripStatus::Stranded);
}

TripStatus PortalTrip::TickClickAndArea(BotContext& ctx) {
    const World& w = ctx.w;
    const TravelSettings& t = ctx.p.travel;
    const TripStatus failAs = m_returning ? TripStatus::Stranded : TripStatus::Failed;

    if (m_phase == Phase::Click && w.gate.areaCounter == m_startArea) {
        const Interactable* p = w.FindInteractable(m_portalId);
        if (!p) {
            if (!m_returning) ctx.mem.trip = BotMemory::StashTrip{};
            return Fail(ctx, Tr("trip_fail_portal_gone"), failAs);
        }
        m_click.UpdateTarget(TargetOf(*p));
        const WorldClickStatus st = m_click.Tick(ctx);
        if (st == WorldClickStatus::Running) return TripStatus::Running;
        if (!m_click.CutOff()) ++m_clicks;
        if (st == WorldClickStatus::Failed) {
            if (m_clicks >= t.maxAttempts) {
                if (!m_returning) ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, TrF("trip_fail_click", {{"why", Tr(m_click.FailReason())}}), failAs);
            }
            m_click.Start(TargetOf(*p), ClickParams(ctx), ctx.now);   // a fresh approach
            return TripStatus::Running;
        }
        m_clickMs = ctx.now;
        m_phase = Phase::WaitArea;
        return TripStatus::Running;
    }
    if (m_phase == Phase::Click) m_phase = Phase::WaitArea;   // a late click landed: the area already changed

    // Wait for our area to change (the loading screen holds the bot; the
    // counter is checked before any timeout when ticks resume).
    if (w.gate.areaCounter != m_startArea) {
        if (!m_returning) {
            // From the first tick here, not from the click: no tick ran on the loading screen.
            if (m_arrivedMs == 0) m_arrivedMs = ctx.now;
            if (!w.gate.isTown && !w.gate.isHideout) {
                if (AreaUnread(ctx)) return TripStatus::Running;
                ctx.mem.trip = BotMemory::StashTrip{};
                return Fail(ctx, w.gate.areaId.empty() ? Tr("trip_fail_wrong_area_unknown")
                                                       : TrF("trip_fail_wrong_area", {{"area", w.gate.areaId}}),
                            TripStatus::Failed);
            }
            // self.valid can come from the vitals alone, with the position still unread.
            const bool placed = w.self.id != 0 && !(w.self.grid == Vec2{});
            if (!placed && ctx.now - m_arrivedMs < kArrivalSettleMs) return TripStatus::Running;
            m_arrival = w.self.grid;
            m_haveArrival = placed;
            m_arrivalArea = w.gate.areaCounter;
            m_phase = Phase::Done;
            ctx.log.Add(LogCat::Stash, TrF("log_trip_arrived", {{"area", w.gate.areaId}}));
            return TripStatus::Arrived;
        }
        const BotMemory::StashTrip& trip = ctx.mem.trip;
        if (!trip.originAreaId.empty() && trip.originAreaId != w.gate.areaId)
            ctx.log.Add(LogCat::Stash, TrF("log_trip_returned_other", {{"area", w.gate.areaId}, {"origin", trip.originAreaId}}));
        else
            ctx.log.Add(LogCat::Stash, TrF("log_trip_back", {{"area", w.gate.areaId}}));
        ctx.mem.trip = BotMemory::StashTrip{};
        m_phase = Phase::Done;
        return TripStatus::Arrived;
    }
    if (ctx.now - m_clickMs >= static_cast<uint64_t>(t.areaChangeTimeoutMs)) {
        const Interactable* p = w.FindInteractable(m_portalId);
        if (m_clicks >= t.maxAttempts || !p) {
            if (!m_returning) ctx.mem.trip = BotMemory::StashTrip{};
            return Fail(ctx, TrF("trip_fail_no_area_change", {{"clicks", Num("%d", m_clicks)}}), failAs);
        }
        ctx.log.Add(LogCat::Stash, Tr("log_trip_click_again"));
        m_click.Start(TargetOf(*p), ClickParams(ctx), ctx.now);
        m_phase = Phase::Click;
    }
    return TripStatus::Running;
}

}  // namespace fb
