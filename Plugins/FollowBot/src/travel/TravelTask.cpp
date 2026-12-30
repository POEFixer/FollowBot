// TravelTask.cpp - see TravelTask.h. Pure decision code over World (no SDK):
// built into tests/ (test_travel.cpp drives it with a fake world).
#include "TravelTask.h"

#include "../common/BotLog.h"
#include "../common/Strings.h"
#include "../input/Actuator.h"
#include "../move/Mover.h"
#include "../move/StuckRecovery.h"
#include "../nav/PathPlanner.h"
#include "TravelLogic.h"

#include <mutex>
#include <string_view>

namespace fb {

namespace {

constexpr int      kMaxResumes = 8;          // restarts after an abort for one vanish
constexpr uint64_t kRetryPauseMs = 350;      // pause between two attempts
constexpr uint64_t kUnreachableRetryPauseMs = 1500;
constexpr float    kGoneNearCells = 40.f;    // a remembered object this close and unseen ...
constexpr uint64_t kGoneAfterMs = 2000;      // ... this long is gone
constexpr uint64_t kUnreachableFailMs = 4000;
constexpr uint64_t kJumpMaxAgeMs = 60000;    // his jump this long ago no longer tells where he is
constexpr int      kLeaderSnapCells = 3;     // walkable ground this close to him counts as where he stands
constexpr float    kSameObjectCells = 3.f;
constexpr uint64_t kClosedLookMs = 250;      // looking again at a transition that cannot be clicked yet
constexpr uint64_t kRouteLookMs = 1000;      // ... at routes
constexpr int      kAgainLooks = 60;         // looks after a revival, then what was not taken again is dropped
constexpr size_t   kMaxCrossings = 8;

std::mutex g_diagMu;
TravelDiag g_diag;

template <class F>
void EditDiag(F&& f) {
    std::lock_guard<std::mutex> lock(g_diagMu);
    f(g_diag);
}

std::string ShortName(const std::string& path) {
    static constexpr std::string_view kObjects = "Metadata/MiscellaneousObjects/";
    static constexpr std::string_view kMeta = "Metadata/";
    std::string_view p = StripAtSuffix(path);
    if (StartsWith(p, kObjects)) p.remove_prefix(kObjects.size());
    else if (StartsWith(p, kMeta)) p.remove_prefix(kMeta.size());
    return std::string(p);
}

// The key of the object's word in the detail and log lines.
const char* ObjectWord(InteractKind k) {
    switch (k) {
        case InteractKind::AreaTransition: return Key("travel_word_transition");
        case InteractKind::BossArena:      return Key("travel_word_arena");
        case InteractKind::Portal:         return Key("travel_word_portal");
        default:                           return Key("travel_word_object");
    }
}

const char* HighlightWord(WorldClick::Highlight h) {
    switch (h) {
        case WorldClick::Highlight::Yes:        return Key("travel_highlight_yes");
        case WorldClick::Highlight::No:         return Key("travel_highlight_no");
        case WorldClick::Highlight::NotChecked: break;
    }
    return Key("travel_highlight_unchecked");
}

// Appends `j`; an earlier entry of the same object goes.
void AddCrossing(std::vector<LeaderJump>& list, const LeaderJump& j) {
    std::erase_if(list, [&](const LeaderJump& o) { return o.interactableId == j.interactableId; });
    if (list.size() >= kMaxCrossings) list.erase(list.begin());
    list.push_back(j);
}

}  // namespace

TravelDiag TravelTask::Diagnostics() {
    std::lock_guard<std::mutex> lock(g_diagMu);
    return g_diag;
}

bool TravelTask::WantsToStart(BotContext& ctx) {
    const World& w = ctx.w;
    const LeaderState& L = w.leader;
    const VanishInfo& v = L.vanish;
    m_jump = LeaderJump{};
    // Interrupted between the click and the crossing: it may have taken us through meanwhile.
    if (m_interrupted && w.self.HasPosition()) {
        m_interrupted = false;
        if (w.gate.areaCounter == m_startArea) CrossedOver(ctx);
    }
    if (m_inSight && m_phase != Phase::Idle) {
        if (w.gate.areaCounter == m_startArea && !w.self.HasPosition()) return false;   // cannot tell yet
        // Following him inside this area was interrupted: go on while he is still cut off from us by it.
        if (w.gate.areaCounter == m_startArea && LeaderCutOff(ctx) && !TookAnotherWay(ctx)) {
            if (m_resumes < kMaxResumes) return true;
            GiveUpInterrupted(ctx, m_kind);
        } else if (w.gate.areaCounter != m_startArea && m_phase == Phase::WaitArea) {
            NoteLedOut();
        }
        m_phase = Phase::Idle;
        m_inSight = false;
    }
    if (L.visible) return WantsToCross(ctx) || WantsToCrossAgain(ctx);
    if (WantsToCrossAgain(ctx)) return true;
    if (!v.active || !IsFollowThroughVanish(v.kind)) return false;
    // He vanished in THIS area (our own area change since then = nothing to follow here).
    if (L.lastSeenArea != w.gate.areaCounter) return false;
    if (v.atMs == ctx.mem.crossedVanishMs) return false;   // we are beyond it already, he ran on
    const TravelSettings& s = ctx.p.travel;
    if (v.atMs == m_finishedVanishAtMs) {
        // Ended already; only a stranded wait (seekOnFailure off) resumes after a hold.
        return m_phase == Phase::Stranded && m_vanishAtMs == v.atMs && !s.seekOnFailure;
    }

    auto notFollowed = [&](const LocText& why) {
        if (m_skipLoggedAtMs == v.atMs) return;
        m_skipLoggedAtMs = v.atMs;
        ctx.log.Add(LogCat::Travel, TrF("log_travel_not_followed", {{"kind", Tr(VanishKindName(v.kind))}, {"why", why}}));
        EditDiag([&](TravelDiag& d) {
            d.haveVanish = true;
            d.vanishAtMs = v.atMs;
            d.kind = v.kind;
            d.state = Key("travel_state_not_followed");
            d.detail = why;
            d.haveObject = false;
            d.attempts = 0;
            d.maxAttempts = s.maxAttempts;
        });
    };

    if (!travel::KindEnabled(v.kind, s)) {
        notFollowed(TrF("travel_why_setting_off", {{"setting", Tr(travel::KindSettingName(v.kind))}}));
        return false;
    }
    if (v.kind == VanishKind::Portal) {
        // Only a portal of a plausible kind: a wrong kind read or an unset portal is not his way out.
        // A usable one next to it can be (Tick picks it within the same reach).
        const Interactable* used = w.FindInteractable(v.interactableId);
        const travel::PortalVerdict pv =
            used ? travel::ClassifyPortalKind(used->portalType, s.followOtherPortalKinds) : travel::PortalVerdict::Follow;
        if (pv != travel::PortalVerdict::Follow &&
            !travel::ResolveTarget(w.interactables, 0, InteractKind::Portal, v.lastGrid, travel::ReachPastRefused(pv, s), s,
                                   std::span(&used->id, 1))) {
            if (pv == travel::PortalVerdict::OtherKindOff) {
                notFollowed(TrF("travel_why_other_portal", {{"kind", Tr(travel::PortalKindName(used->portalType))},
                                                            {"setting", Tr("travel_follow_other_portals")}}));
            } else {
                notFollowed(TrF("travel_why_portal_kind", {{"number", Num("%d", used->portalType)},
                                                           {"kind", Tr(travel::PortalKindName(used->portalType))}}));
            }
            return false;
        }
    }
    const MoverParams& mp = ctx.mover.Params();
    if (mp.moveKey <= 0 && !mp.clickToMove) {
        notFollowed(Tr("travel_why_no_move_key"));
        return false;
    }
    if (v.atMs == m_vanishAtMs && m_resumes >= kMaxResumes) {
        GiveUpInterrupted(ctx, v.kind);
        return false;
    }
    return true;
}

// Interrupted again and again (holds, preemption): stop retrying this one.
void TravelTask::GiveUpInterrupted(BotContext& ctx, VanishKind kind) {
    m_finishedVanishAtMs = m_vanishAtMs;
    m_phase = Phase::Idle;
    const LocText why = Tr("travel_why_interrupted");
    ctx.log.Add(LogCat::Travel, TrF("log_travel_given_up", {{"kind", Tr(VanishKindName(kind))}, {"why", why}}));
    EditDiag([&](TravelDiag& d) {
        d.state = Key("travel_state_failed");
        d.lastFailure = why;
        d.lastFailureMs = ctx.now;
        ++d.failed;
    });
}

// Whether following him inside this area is possible at all right now.
bool TravelTask::CanCross(const BotContext& ctx) const {
    const World& w = ctx.w;
    const MoverParams& mp = ctx.mover.Params();
    if (!w.self.HasPosition() || !ctx.planner.Grid() || (mp.moveKey <= 0 && !mp.clickToMove)) return false;
    // A ladder in town is walking after him, not leaving with him.
    return !(w.gate.isTown || w.gate.isHideout) || ctx.p.follow.followInTownHideout;
}

// He is in sight. Stairs, a lift or an arena entrance of this area he took meanwhile: his position jumped away from
// next to it, no walking route leads to him, and one leads to it. One decision per jump.
bool TravelTask::WantsToCross(BotContext& ctx) {
    using travel::Route;
    const World& w = ctx.w;
    const std::vector<LeaderJump>& jumps = w.leader.jumps;
    const TravelSettings& s = ctx.p.travel;
    if (jumps.empty() || jumps.back().atMs <= m_jumpsDoneMs || ctx.now < m_jumpsLookMs) return false;
    if (!CanCross(ctx)) return false;
    const uint64_t done = m_jumpsDoneMs;
    m_jumpsDoneMs = jumps.back().atMs;
    if (!s.followTransitions) return false;
    bool open = false;
    auto lookAgain = [&](const LeaderJump& j, uint64_t ms) {
        if (!open) m_jumpsDoneMs = j.atMs - 1;
        open = true;
        m_jumpsLookMs = (std::max)(m_jumpsLookMs, ctx.now + ms);
    };
    Route toHim = Route::Unknown;
    bool searched = false;
    for (const LeaderJump& j : jumps) {
        if (j.atMs <= done || ctx.now - j.atMs > kJumpMaxAgeMs) continue;
        const Interactable* it = w.FindInteractable(j.interactableId);
        if (!it || it->kind != j.interactKind || LedOutBefore(w, it->grid)) continue;
        if (!it->targetable) {
            lookAgain(j, kClosedLookMs);   // it may be busy with him, or report late
            continue;
        }
        if (!searched) toHim = RouteToLeader(ctx);
        searched = true;
        if (toHim == Route::Yes) {
            m_jumpsDoneMs = jumps.back().atMs;
            return false;
        }
        const Route toIt = toHim == Route::No ? travel::RouteOnFoot(*ctx.planner.Grid(), w.self.grid, it->grid,
                                                                    static_cast<int>(s.interactRange))
                                              : Route::Unknown;
        if (toIt == Route::Yes) {
            m_jump = j;
            m_jumpsDoneMs = j.atMs;   // the later ones wait until we are through this one
            m_again.clear();
            return true;
        }
        // One of us stands off the walkable grid at this moment, or it lies beyond a transition we take again first.
        if (toIt == Route::Unknown || !m_again.empty()) lookAgain(j, kRouteLookMs);
    }
    return false;
}

// Back to life before a transition of this area we had followed him through: he is still beyond it, so take it once
// more. Of several the last one we took from where we stand leads to him.
bool TravelTask::WantsToCrossAgain(BotContext& ctx) {
    using travel::Route;
    const World& w = ctx.w;
    const LeaderState& L = w.leader;
    if (m_again.empty() || ctx.now < m_againLookMs) return false;
    if (w.gate.areaCounter != m_crossingsArea || !ctx.p.travel.followTransitions || m_againLooks <= 0) {
        m_again.clear();
        return false;
    }
    if (!CanCross(ctx) || (!L.visible && L.lastSeenArea != w.gate.areaCounter)) return false;
    m_againLookMs = ctx.now + kRouteLookMs;
    --m_againLooks;
    // Not seen since we went through after him: his last position is on this side of it.
    const bool unseen = !L.visible && L.vanish.active && L.vanish.atMs == ctx.mem.crossedVanishMs;
    const Route toHim = RouteToLeader(ctx);
    for (size_t i = m_again.size(); i-- > 0;) {
        const LeaderJump c = m_again[i];
        const bool hisLast = unseen && c.atMs == L.vanish.atMs;
        const Interactable* it = w.FindInteractable(c.interactableId);
        if (!it || it->kind != c.interactKind) continue;
        if (!hisLast && toHim != Route::No) continue;
        if (travel::RouteOnFoot(*ctx.planner.Grid(), w.self.grid, it->grid,
                                static_cast<int>(ctx.p.travel.interactRange)) != Route::Yes)
            continue;
        // He is beyond this one, and it is closed: an older one would only lead away from him.
        if (!hisLast && !it->targetable) return false;
        m_again.erase(m_again.begin(), m_again.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        if (hisLast) {
            // The same vanish, followed anew.
            m_finishedVanishAtMs = m_vanishAtMs = 0;
            ctx.mem.crossedVanishMs = 0;
            return false;
        }
        m_jump = c;
        m_jump.atMs = ctx.now;
        m_jump.interactGrid = m_jump.from = it->grid;
        return true;
    }
    // He is with us. Not believed at once: our position may still be the one we died at.
    if (toHim == Route::Yes && !unseen && m_againLooks < kAgainLooks - 2) {
        m_again.clear();
        ForgetCrossingsFromHere(ctx);
    }
    return false;
}

void TravelTask::OnRevived(BotContext& ctx) {
    const uint32_t area = ctx.w.gate.areaCounter;
    m_haveSelf = m_pressed = m_interrupted = false;   // the respawn moved us, no click
    if (area != m_crossingsArea) {
        m_crossings.clear();
        m_again.clear();
    }
    if (m_crossings.empty()) return;
    std::vector<LeaderJump> again = m_crossings;
    for (const LeaderJump& j : m_again) AddCrossing(again, j);   // left from an earlier death: they come after these
    if (m_inSight && m_phase != Phase::Idle && m_startArea == area) {
        // The one we were walking to lies beyond them as well.
        LeaderJump j;
        j.interactableId = m_usedId;
        j.interactKind = m_targetKind;
        AddCrossing(again, j);
        m_phase = Phase::Idle;
        m_inSight = false;
    }
    m_again = std::move(again);
    m_againLookMs = 0;
    m_againLooks = kAgainLooks;
}

uint64_t TravelTask::Restart(BotContext& ctx) {
    // Stopped between the click and the crossing: it may have taken us through meanwhile.
    if (m_interrupted && ctx.w.self.HasPosition() && ctx.w.gate.areaCounter == m_startArea) CrossedOver(ctx);
    TravelTask fresh;
    fresh.m_crossings = std::move(m_crossings);
    fresh.m_crossingsArea = m_crossingsArea;
    fresh.m_ledOutHash = std::move(m_ledOutHash);
    fresh.m_ledOutGrid = m_ledOutGrid;
    fresh.m_again = std::move(m_again);   // after a death: still to be taken again
    fresh.m_againLooks = kAgainLooks;
    *this = std::move(fresh);

    const LeaderState& L = ctx.w.leader;
    const uint64_t crossed = ctx.mem.crossedVanishMs;
    if (crossed == 0 || !L.vanish.active || L.vanish.atMs != crossed || L.lastSeenArea != ctx.w.gate.areaCounter) return 0;
    const NavGrid* grid = ctx.planner.Grid();
    const bool beyond = grid && travel::RouteOnFoot(*grid, ctx.w.self.grid, L.vanish.lastGrid, kLeaderSnapCells) ==
                                    travel::Route::No;
    return beyond ? crossed : 0;
}

// Transitions that start where we stand lead away from here: they are no way to him any more.
void TravelTask::ForgetCrossingsFromHere(const BotContext& ctx) {
    const NavGrid* grid = ctx.planner.Grid();
    if (!grid) return;
    std::erase_if(m_crossings, [&](const LeaderJump& o) {
        const Interactable* it = ctx.w.FindInteractable(o.interactableId);
        return it && travel::RouteOnFoot(*grid, ctx.w.self.grid, it->grid,
                                         static_cast<int>(ctx.p.travel.interactRange)) == travel::Route::Yes;
    });
}

// The click moved us through a transition inside this area.
void TravelTask::NoteCrossing(const BotContext& ctx) {
    const World& w = ctx.w;
    if (w.gate.areaCounter != m_crossingsArea) {
        m_crossings.clear();
        m_again.clear();
        m_crossingsArea = w.gate.areaCounter;
    }
    if (m_targetId == 0) return;
    LeaderJump j;
    j.atMs = m_vanishAtMs;
    j.interactableId = m_targetId;
    j.interactKind = m_targetKind;
    ForgetCrossingsFromHere(ctx);   // with him on this side now
    AddCrossing(m_crossings, j);
    m_againLookMs = 0;
    m_againLooks = kAgainLooks;
}

// Whether a walking route leads from us to where he is (or was last seen).
travel::Route TravelTask::RouteToLeader(const BotContext& ctx) const {
    const NavGrid* grid = ctx.planner.Grid();
    const LeaderState& L = ctx.w.leader;
    return grid ? travel::RouteOnFoot(*grid, ctx.w.self.grid, L.visible ? L.info.grid : L.lastGrid, kLeaderSnapCells)
                : travel::Route::Unknown;
}

// He left our side through another transition after the jump we follow: the old one no longer leads to him. His
// latest way from our side decides; a jump on his side (a dash next to its other end) says nothing.
bool TravelTask::TookAnotherWay(const BotContext& ctx) const {
    const NavGrid* grid = ctx.planner.Grid();
    if (!grid) return false;
    bool other = false;
    for (const LeaderJump& j : ctx.w.leader.jumps)
        if (j.atMs > m_jumpsDoneMs &&
            travel::RouteOnFoot(*grid, ctx.w.self.grid, j.from, kLeaderSnapCells) == travel::Route::Yes)
            other = j.interactableId != m_usedId;
    return other;
}

bool TravelTask::LedOutBefore(const World& w, const Vec2& object) const {
    return !m_ledOutHash.empty() && w.gate.areaHash == m_ledOutHash && Dist(object, m_ledOutGrid) <= kSameObjectCells;
}

void TravelTask::NoteLedOut() {
    m_ledOutHash = m_startHash;
    m_ledOutGrid = m_anchor;
}

// The jump of our own position since the last look, if it made one.
std::optional<TravelTask::SelfJump> TravelTask::SelfJumped(const BotContext& ctx) {
    const World& w = ctx.w;
    if (!w.self.HasPosition()) return std::nullopt;
    const uint64_t gapMs = ctx.now - m_selfMs;
    bool jumped = m_haveSelf && PositionJumped(m_selfGrid, w.self.grid, gapMs);
    // After a longer hold a walk could explain the distance as well: the ground decides. No way leads back to the
    // object we clicked only when it took us through.
    if (m_haveSelf && m_pressed && gapMs > kJumpGapMs && Dist(m_selfGrid, w.self.grid) >= kJumpCells)
        if (const NavGrid* grid = ctx.planner.Grid())
            jumped = travel::RouteOnFoot(*grid, w.self.grid, m_click.Target().grid,
                                         static_cast<int>(ctx.p.travel.interactRange)) == travel::Route::No;
    const SelfJump jump{m_selfGrid, w.self.grid, gapMs};
    m_haveSelf = true;
    m_selfGrid = w.self.grid;
    m_selfMs = ctx.now;
    if (!jumped) return std::nullopt;
    return jump;
}

// Our click has moved us to another part of this area (ends the travel then).
bool TravelTask::CrossedOver(BotContext& ctx) {
    const std::optional<SelfJump> jump = SelfJumped(ctx);
    if (!jump || !m_pressed) return false;
    const auto note = [&](const char* key) {
        ctx.log.Add(LogCat::Travel, TrF(key, {{"cells", Num("%.0f", Dist(jump->from, jump->to))},
                                              {"ms", Num("%llu", static_cast<unsigned long long>(jump->gapMs))},
                                              {"x0", Num("%.0f", jump->from.x)},
                                              {"y0", Num("%.0f", jump->from.y)},
                                              {"x1", Num("%.0f", jump->to.x)},
                                              {"y1", Num("%.0f", jump->to.y)}}));
    };
    if (m_targetKind == InteractKind::Portal) {
        // A portal leads to another area: he ran, or was carried, within this one. WaitArea decides.
        if (!m_jumpLogged) note(Key("log_travel_jump_ignored"));
        m_jumpLogged = true;
        return false;
    }
    note(Key("log_travel_jump"));
    m_crossed = true;
    if (!m_inSight) ctx.mem.crossedVanishMs = m_vanishAtMs;
    NoteCrossing(ctx);
    ctx.planner.Clear();   // the path is on the side we left
    Finish(ctx, TaskStatus::Done, Tr("travel_now_beyond"));
    return true;
}

void TravelTask::Start(BotContext& ctx) {
    const World& w = ctx.w;
    const TravelSettings& s = ctx.p.travel;
    const bool cross = m_jump.atMs != 0;
    VanishInfo v = w.leader.vanish;
    if (cross) {
        v.atMs = m_jump.atMs;
        v.kind = m_jump.interactKind == InteractKind::BossArena ? VanishKind::BossArena : VanishKind::Transition;
        v.interactableId = m_jump.interactableId;
        v.interactGrid = m_jump.interactGrid;
        v.lastGrid = m_jump.from;
        m_jump = LeaderJump{};
    }
    const bool resume = !cross && m_phase != Phase::Idle && (m_inSight || v.atMs == m_vanishAtMs);
    m_startArea = w.gate.areaCounter;
    m_click.Abort(ctx);
    if (resume) {
        ++m_resumes;
        if (m_phase == Phase::WaitArea) {
            // The click happened: keep waiting (a timeout counts as a failed attempt in Tick).
            ctx.log.Add(LogCat::Travel, Tr("log_travel_resumed_waiting"));
        } else if (m_phase != Phase::Stranded) {
            EnterSeek();
            NewAttemptDeadline(ctx);
            ctx.log.Add(LogCat::Travel, TrF("log_travel_resumed", {{"attempt", Num("%d", m_attempts + 1)},
                                                                   {"max", Num("%d", s.maxAttempts)}}));
        }
        return;
    }

    m_inSight = cross;
    m_startHash = w.gate.areaHash;
    m_haveSelf = m_pressed = m_crossed = m_interrupted = false;
    m_vanishAtMs = v.atMs;
    m_kind = v.kind;
    m_targetKind = travel::TargetKindFor(v.kind);
    m_usedId = v.interactableId;
    m_targetId = v.interactableId;
    m_gone.clear();
    m_leaderLast = v.lastGrid;
    m_anchor = v.interactableId != 0 ? v.interactGrid : v.lastGrid;
    m_reach = cross ? -1.f : s.fallbackRadius;
    if (v.kind == VanishKind::Portal) {
        if (const Interactable* used = w.FindInteractable(v.interactableId))
            m_reach = travel::ReachPastRefused(travel::ClassifyPortalKind(used->portalType, s.followOtherPortalKinds), s);
    }
    m_attempts = 0;
    m_resumes = 0;
    m_firstStartMs = ctx.now;
    m_clickMs = 0;
    m_retryAfterMs = 0;
    m_aimOffset = {};
    m_fail.clear();
    EnterSeek();
    NewAttemptDeadline(ctx);

    const float dist = Dist(w.self.grid, m_anchor);
    if (cross)
        ctx.log.Add(LogCat::Travel, TrF("log_travel_crossed", {{"object", Tr(ObjectWord(m_targetKind))},
                                                               {"id", Num("%u", v.interactableId)},
                                                               {"cells", Num("%.0f", dist)}}));
    else
        ctx.log.Add(LogCat::Travel, TrF("log_travel_following", {{"kind", Tr(VanishKindName(v.kind))},
                                                                 {"id", Num("%u", v.interactableId)},
                                                                 {"cells", Num("%.0f", dist)}}));
    EditDiag([&](TravelDiag& d) {
        d.haveVanish = true;
        d.vanishAtMs = v.atMs;
        d.kind = v.kind;
        d.state = Key("travel_state_following");
        d.detail = Tr("travel_diag_walking");
        d.haveObject = false;
        d.attempts = 0;
        d.maxAttempts = s.maxAttempts;
    });
    if (const Interactable* used = w.FindInteractable(v.interactableId)) PublishObject(ctx, *used);
}

void TravelTask::Abort(BotContext& ctx) {
    // Keeps the phase and the attempts: Start resumes the same vanish.
    m_click.Abort(ctx);
    m_interrupted = m_phase != Phase::Idle && m_pressed;
}

bool TravelTask::AllowsCasts(CastClass c) const {
    switch (c) {
        case CastClass::Flask:
            return true;
        case CastClass::Self:
            return m_phase == Phase::Seek || m_phase == Phase::Stranded ||
                   (m_phase == Phase::Click && m_click.CurrentPhase() == WorldClick::Phase::Approach);
        case CastClass::Attack:
            return m_phase == Phase::Stranded;
        case CastClass::Movement:
            return false;
    }
    return false;
}

void TravelTask::SetDetail(BotContext& ctx, LocText text) {
    ctx.report.detail = std::move(text);
}

void TravelTask::PublishObject(const BotContext& ctx, const Interactable& it) {
    const float dist = Dist(ctx.w.self.grid, it.grid);
    const bool fallback = m_usedId != 0 ? it.id != m_usedId : true;
    EditDiag([&](TravelDiag& d) {
        d.haveObject = true;
        d.objectId = it.id;
        d.objectKind = it.kind;
        d.portalType = it.portalType;
        d.objectName = ShortName(it.path);
        d.objectDistance = dist;
        d.fallbackObject = fallback;
    });
}

void TravelTask::EnterSeek() {
    m_phase = Phase::Seek;
    m_arrivedAnchorMs = 0;
    m_unreachableSinceMs = 0;
}

void TravelTask::NewAttemptDeadline(const BotContext& ctx) {
    const float dist = Dist(ctx.w.self.grid, m_anchor);
    m_attemptDeadlineMs = ctx.now + static_cast<uint64_t>(travel::ApproachTimeoutMs(dist)) +
                          static_cast<uint64_t>(ctx.p.travel.findObjectMs);
}

WorldClickTarget TravelTask::MakeTarget(const Interactable& it) const {
    WorldClickTarget t;
    t.id = it.id;
    t.grid = it.grid;
    t.world = Vec3{it.world.x + m_aimOffset.x * kGridToWorld, it.world.y + m_aimOffset.y * kGridToWorld, it.world.z};
    t.modelHeight = it.modelHeight;
    // A remembered object's component address may be stale: no hover check then.
    t.targetableAddr = it.visibleNow ? it.targetableAddr : 0;
    return t;
}

void TravelTask::BeginClick(BotContext& ctx, const Interactable& it) {
    const World& w = ctx.w;
    const TravelSettings& s = ctx.p.travel;
    const travel::AimVariant aim = travel::AimForAttempt(m_attempts, s.tallObjectHeightFactor, it.grid, w.self.grid);
    m_aimOffset = aim.gridOffset;
    WorldClickParams p;
    p.interactRange = s.interactRange;
    p.dwellMs = s.hoverDwellMs;
    p.holdMs = s.pressHoldMs;
    p.reHovers = s.reHovers;
    p.heightFactor = aim.heightFactor;
    p.approachTimeoutMs = travel::ApproachTimeoutMs(Dist(w.self.grid, it.grid));
    p.button = VK_LBUTTON;
    m_click.Start(MakeTarget(it), p, ctx.now);
    m_routeChecked = false;
    m_phase = Phase::Click;
    EditDiag([&](TravelDiag& d) { d.detail = Tr("travel_diag_clicking"); });
}

TravelTask::Walk TravelTask::WalkToward(BotContext& ctx, const Vec2& goal, float arrival, uint64_t pursuit) {
    const World& w = ctx.w;
    ctx.report.hasTarget = true;
    ctx.report.target = goal;
    if (Dist(w.self.grid, goal) <= arrival) {
        ctx.mover.Stop(ctx.act);
        ctx.stuck.NoteIdle(w, ctx.now);
        return Walk::Arrived;
    }
    if (ctx.cursorBusy) {
        ctx.mover.Stop(ctx.act);
        ctx.stuck.NoteIdle(w, ctx.now);
        return Walk::Waiting;
    }
    const PlanStatus ps = ctx.planner.Update(w.self.grid, goal, ctx.now, pursuit);
    if (ps == PlanStatus::Unreachable) {
        ctx.mover.Stop(ctx.act);
        ctx.stuck.NoteIdle(w, ctx.now);
        return Walk::Unreachable;
    }
    m_unreachableSinceMs = 0;
    const RecoveryState rs =
        ctx.stuck.Tick(w, ctx.mover, ctx.planner, ctx.act, ctx.log, goal, arrival, true, ctx.now);
    if (rs == RecoveryState::GaveUp) {
        ctx.stuck.Reset(ctx.now);
        ctx.mover.Stop(ctx.act);
        return Walk::Stuck;
    }
    if (rs == RecoveryState::Recovering) return Walk::Moving;
    const MoveStatus ms = ctx.mover.Steer(w, ctx.planner.Path(), goal, ctx.act, &ctx.planner, ctx.now);
    if (ms == MoveStatus::NoKey) return Walk::NoKey;
    return Walk::Moving;
}

TaskStatus TravelTask::Finish(BotContext& ctx, TaskStatus st, const LocText& why) {
    m_click.Abort(ctx);
    ctx.mover.Stop(ctx.act);
    m_finishedVanishAtMs = m_vanishAtMs;
    const double secs = static_cast<double>(ctx.now - m_firstStartMs) / 1000.0;
    if (st == TaskStatus::Done) {
        m_fail.clear();
        m_phase = Phase::Idle;
        const bool arrived = m_crossed || ctx.w.gate.areaCounter != m_startArea;
        ctx.log.Add(LogCat::Travel, TrF(arrived ? Key("log_travel_arrived") : Key("log_travel_ended"),
                                        {{"why", why}, {"seconds", Num("%.1f", secs)}}));
        EditDiag([&](TravelDiag& d) {
            d.state = arrived ? Key("travel_state_arrived") : Key("travel_state_ended");
            d.detail = why;
            if (arrived) ++d.followed;
        });
        return st;
    }
    m_fail = why;
    ctx.log.Add(LogCat::Travel, TrF("log_travel_failed", {{"seconds", Num("%.1f", secs)}, {"why", why}}));
    const bool strand = !ctx.p.travel.seekOnFailure && !m_inSight;
    EditDiag([&](TravelDiag& d) {
        d.state = strand ? Key("travel_state_failed_staying") : Key("travel_state_failed");
        d.detail = why;
        d.lastFailure = why;
        d.lastFailureMs = ctx.now;
        ++d.failed;
    });
    if (strand) {
        // "Walk to his last position after a failed travel" is off: stay here (Running) until he shows up.
        m_phase = Phase::Stranded;
        ctx.mem.NoteError(TrF("error_travel", {{"why", why}}), ctx.now);
        ctx.log.Add(LogCat::Travel, Tr("log_travel_staying"));
        return TaskStatus::Running;
    }
    m_phase = Phase::Idle;
    return TaskStatus::Failed;
}

TaskStatus TravelTask::AttemptFailed(BotContext& ctx, const LocText& why, uint64_t pauseMs) {
    const TravelSettings& s = ctx.p.travel;
    m_click.Abort(ctx);
    ctx.mover.Stop(ctx.act);
    ++m_attempts;
    EditDiag([&](TravelDiag& d) {
        d.attempts = m_attempts;
        d.lastFailure = why;
        d.lastFailureMs = ctx.now;
    });
    if (m_attempts >= s.maxAttempts)
        return Finish(ctx, TaskStatus::Failed, TrF("travel_why_tries", {{"why", why}, {"tries", Num("%d", m_attempts)}}));
    ctx.log.Add(LogCat::Travel, TrF("log_travel_attempt_failed", {{"attempt", Num("%d", m_attempts)},
                                                                  {"max", Num("%d", s.maxAttempts)},
                                                                  {"why", why}}));
    m_retryAfterMs = ctx.now + pauseMs;
    EnterSeek();
    NewAttemptDeadline(ctx);
    m_attemptDeadlineMs += pauseMs;
    ctx.planner.Clear();
    return TaskStatus::Running;
}

TaskStatus TravelTask::Tick(BotContext& ctx) {
    const World& w = ctx.w;
    const LeaderState& L = w.leader;
    const TravelSettings& s = ctx.p.travel;

    const LocText word = Tr(ObjectWord(m_targetKind));

    // Our area changed (the click worked, or anything else moved us): FollowTask
    // reacquires the leader there.
    if (w.gate.areaCounter != m_startArea) {
        if (m_inSight && m_pressed) {
            // He is still in the area we left: this was not his way.
            NoteLedOut();
            return Finish(ctx, TaskStatus::Failed, Tr("travel_why_led_out"));
        }
        return Finish(ctx, TaskStatus::Done,
                      w.gate.areaId.empty() ? Tr("travel_now_in_new_area")
                                            : TrF("travel_now_in", {{"area", w.gate.areaId}}));
    }
    if (CrossedOver(ctx)) return TaskStatus::Done;
    if (!w.self.HasPosition()) {   // where we stand decides everything below
        ctx.mover.Stop(ctx.act);
        ctx.stuck.NoteIdle(w, ctx.now);
        SetDetail(ctx, Tr("travel_detail_waiting_game"));
        return TaskStatus::Running;
    }
    if (L.visible && !m_inSight) {
        // He is in sight again: nothing to follow (also ends a stranded wait) ...
        if (m_phase == Phase::Stranded || m_targetKind == InteractKind::Portal || LedOutBefore(w, m_anchor) ||
            !LeaderCutOff(ctx))
            return Finish(ctx, TaskStatus::Done, Tr("travel_leader_in_sight"));
        // ... unless on ground we cannot walk to: what he took leads there. Only that very object, then.
        m_inSight = true;
        m_reach = -1.f;
        m_targetId = m_usedId;
        if (!L.jumps.empty()) m_jumpsDoneMs = L.jumps.back().atMs;
    }

    if (m_phase == Phase::Stranded) {
        ctx.stuck.NoteIdle(w, ctx.now);
        SetDetail(ctx, TrF("travel_detail_stranded", {{"why", m_fail}}));
        return TaskStatus::Running;
    }
    if (ctx.now < m_retryAfterMs) {
        ctx.stuck.NoteIdle(w, ctx.now);
        SetDetail(ctx, TrF("travel_detail_retry", {{"attempt", Num("%d", m_attempts + 1)}, {"max", Num("%d", s.maxAttempts)}}));
        return TaskStatus::Running;
    }
    if (m_phase == Phase::Seek) m_pressed = false;   // walking up again: only the next click moves us through

    ctx.report.markers.push_back({m_leaderLast, 0xFF40C0FFu, Key("marker_his_last")});

    if (m_phase == Phase::WaitArea) {
        ctx.stuck.NoteIdle(w, ctx.now);
        const uint64_t waited = ctx.now - m_clickMs;
        if (waited >= static_cast<uint64_t>(s.areaChangeTimeoutMs))
            return AttemptFailed(ctx, Tr("travel_why_no_area_change"));
        SetDetail(ctx, TrF("travel_detail_clicked_waiting", {{"object", word},
                                                             {"seconds", Num("%.1f", static_cast<double>(waited) / 1000.0)}}));
        return TaskStatus::Running;
    }

    // Walking, finding and clicking of one attempt are bounded together (the
    // object may drop in and out of the entity list while we walk).
    if (ctx.now > m_attemptDeadlineMs && !m_click.CursorCritical())
        return AttemptFailed(ctx, TrF("travel_why_not_in_time", {{"object", word}}));

    // The object to click, re-resolved every tick; his own again as soon as it can be used.
    std::erase_if(m_gone, [&](uint32_t id) {
        const Interactable* it = w.FindInteractable(id);
        return it && it->visibleNow;
    });
    const bool usedGone = std::find(m_gone.begin(), m_gone.end(), m_usedId) != m_gone.end();
    const Interactable* t = travel::ResolveTarget(w.interactables, m_targetId != 0 ? m_targetId : usedGone ? 0 : m_usedId,
                                                  m_targetKind, m_leaderLast, m_reach, s, m_gone);
    if (t && t->id != m_targetId) {
        m_targetId = t->id;
        ctx.log.Add(LogCat::Travel, TrF(t->id == m_usedId ? Key("log_travel_using_his") : Key("log_travel_using_other"),
                                        {{"object", word},
                                         {"id", Num("%u", t->id)},
                                         {"cells", Num("%.0f", Dist(t->grid, m_leaderLast))}}));
        PublishObject(ctx, *t);
        if (m_phase == Phase::Click) {
            m_click.Abort(ctx);
            EnterSeek();
        }
    } else if (!t && m_targetId != 0) {
        // The chosen one is no longer usable (closed, implausible) and no other is near.
        ctx.log.Add(LogCat::Travel, TrF("log_travel_unusable", {{"object", word}, {"id", Num("%u", m_targetId)}}));
        m_targetId = 0;
        if (m_phase == Phase::Click) {
            m_click.Abort(ctx);
            EnterSeek();
        }
    }

    if (t) ctx.report.markers.push_back({t->grid, 0xFF00FFFFu, Key("task_travel")});

    // A clickable object in our entity list: approach and click it.
    if (m_phase != Phase::Click && t && t->visibleNow) BeginClick(ctx, *t);
    if (m_phase == Phase::Click && t) {
        if (!t->visibleNow && !m_click.CursorCritical()) {
            // Left our entity list while we walked: walk to where it was.
            m_click.Abort(ctx);
            EnterSeek();
        } else {
            m_click.UpdateTarget(MakeTarget(*t));
            const WorldClickStatus st = m_click.Tick(ctx);
            if (m_click.Pressed()) {
                m_pressed = true;
                m_jumpLogged = false;
            }
            if (m_inSight && !m_routeChecked && m_click.CursorCritical()) {
                // About to click: he may have come back while we walked.
                m_routeChecked = true;
                if (!LeaderCutOff(ctx)) return Finish(ctx, TaskStatus::Done, Tr("travel_leader_on_foot"));
            }
            if (st == WorldClickStatus::Clicked) {
                m_clickMs = ctx.now;
                m_phase = Phase::WaitArea;
                ctx.log.Add(LogCat::Travel, TrF("log_travel_clicked", {{"object", word},
                                                                       {"id", Num("%u", t->id)},
                                                                       {"attempt", Num("%d", m_attempts + 1)},
                                                                       {"max", Num("%d", s.maxAttempts)},
                                                                       {"highlight", Tr(HighlightWord(m_click.Highlighted()))}}));
                EditDiag([&](TravelDiag& d) { d.detail = Tr("travel_diag_clicked"); });
                SetDetail(ctx, TrF("travel_detail_clicked", {{"object", word}}));
                return TaskStatus::Running;
            }
            if (st == WorldClickStatus::Failed) {
                const std::string why = m_click.FailReason();
                if (why == Key("click_fail_no_move_key")) return Finish(ctx, TaskStatus::Failed, Tr("travel_why_no_move_key"));
                if (m_click.CutOff()) {   // no try used up; the deadline of this one goes on
                    EnterSeek();
                    m_retryAfterMs = ctx.now + kRetryPauseMs;
                    return TaskStatus::Running;
                }
                // No way there from where we stand now: look again a little later.
                const bool noPath = why == Key("click_fail_unreachable");
                return AttemptFailed(ctx, why.empty() ? Tr("travel_why_click_failed") : Tr(why.c_str()),
                                     noPath ? kUnreachableRetryPauseMs : kRetryPauseMs);
            }
            if (m_click.CursorCritical()) SetDetail(ctx, TrF("travel_detail_clicking", {{"object", word}}));
            else
                SetDetail(ctx, TrF("travel_detail_walking", {{"object", word},
                                                             {"cells", Num("%.0f", Dist(w.self.grid, t->grid))}}));
            return TaskStatus::Running;
        }
    }
    if (m_phase != Phase::Seek) EnterSeek();

    // Seek: no clickable object in our entity list.
    Vec2 goal = m_anchor;
    float arrival = (std::max)(3.f, s.interactRange);
    if (t) {
        // Remembered from earlier: walk to where it stood until it shows up again.
        if (travel::LooksGone(*t, w.self.grid, ctx.now, kGoneNearCells, kGoneAfterMs)) {
            ctx.log.Add(LogCat::Travel, TrF("log_travel_gone", {{"object", word}, {"id", Num("%u", t->id)}}));
            m_gone.push_back(t->id);
            m_targetId = 0;
            SetDetail(ctx, TrF("travel_detail_gone", {{"object", word}}));
            return TaskStatus::Running;
        }
        goal = t->grid;
        arrival = s.interactRange;
    }
    const Walk wr = WalkToward(ctx, goal, arrival, t ? PursueObject(t->id) : PursuePlace(static_cast<uint32_t>(m_vanishAtMs)));
    switch (wr) {
        case Walk::NoKey:
            return Finish(ctx, TaskStatus::Failed, Tr("travel_why_no_move_key"));
        case Walk::Stuck:
            return AttemptFailed(ctx, Tr("click_fail_stuck"));
        case Walk::Unreachable:
            if (m_unreachableSinceMs == 0) m_unreachableSinceMs = ctx.now;
            if (ctx.now - m_unreachableSinceMs >= kUnreachableFailMs)
                return AttemptFailed(ctx, TrF("travel_why_no_path", {{"object", word}}));
            SetDetail(ctx, TrF("travel_detail_no_path_yet", {{"object", word}}));
            return TaskStatus::Running;
        case Walk::Waiting:
            SetDetail(ctx, Tr("travel_detail_cursor_busy"));
            return TaskStatus::Running;
        case Walk::Arrived:
            if (m_arrivedAnchorMs == 0) m_arrivedAnchorMs = ctx.now;
            if (ctx.now - m_arrivedAnchorMs >= static_cast<uint64_t>(s.findObjectMs))
                return Finish(ctx, TaskStatus::Failed, TrF("travel_why_not_found", {{"object", word}}));
            SetDetail(ctx, TrF("travel_detail_looking", {{"object", word}}));
            return TaskStatus::Running;
        case Walk::Moving:
            break;
    }
    m_arrivedAnchorMs = 0;
    SetDetail(ctx, TrF("travel_detail_walking_his", {{"object", word}, {"cells", Num("%.0f", Dist(w.self.grid, goal))}}));
    return TaskStatus::Running;
}

}  // namespace fb
