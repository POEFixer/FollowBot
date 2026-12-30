// WorldClick.cpp - see WorldClick.h.
#include "WorldClick.h"

#include "../common/BotLog.h"
#include "../move/Mover.h"
#include "../move/StuckRecovery.h"
#include "../nav/PathPlanner.h"
#include "../world/Projection.h"

#include <string_view>

namespace fb {

namespace {
constexpr float    kStepCells = 0.3f;      // farther from where he stands = a step
constexpr uint64_t kStandMs = 150;         // longer than a slow game takes between two positions
constexpr uint64_t kSettleMaxMs = 2000;    // still not standing: approach again
constexpr uint64_t kMovingFlagMaxMs = 600; // a patch can give the flag another meaning: it only delays
constexpr uint32_t kMovingFlag = 0x80;     // set in every walking action (Actor action flags)
constexpr uint64_t kHoldGapMs = 400;       // a longer gap between ticks = a hold
}  // namespace

void WorldClick::Start(const WorldClickTarget& target, const WorldClickParams& params, uint64_t now) {
    m_target = target;
    m_params = params;
    m_phase = Phase::Approach;
    m_startMs = m_lastTickMs = now;
    m_settleMs = m_stillMs = 0;
    m_note = WorldClickNote{};
    m_checked = false;
    m_fail = "";
}

void WorldClick::Abort(BotContext& ctx) {
    if (Active()) ctx.mover.Stop(ctx.act);
    m_phase = Phase::Idle;
}

bool WorldClick::CutOff() const {
    return m_phase == Phase::Failed && std::string_view(m_fail) == ActResultName(ActResult::Aborted);
}

WorldClickStatus WorldClick::Fail(BotContext& ctx, const char* why) {
    ctx.mover.Stop(ctx.act);
    m_phase = Phase::Failed;
    m_fail = why ? why : "";
    ctx.log.Add(LogCat::Task, TrF("log_click_failed", {{"id", Num("%u", m_target.id)}, {"why", Tr(m_fail)}}));
    return WorldClickStatus::Failed;
}

WorldClickStatus WorldClick::Tick(BotContext& ctx) {
    const World& w = ctx.w;
    if (Active() && !w.self.HasPosition()) {   // not read this tick: no place to walk or click from
        ctx.mover.Stop(ctx.act);
        ctx.stuck.NoteIdle(w, ctx.now);
        m_stillMs = ctx.now;
        return WorldClickStatus::Running;
    }
    if (m_phase == Phase::Approach || m_phase == Phase::Settle) {
        if (ctx.now > m_lastTickMs + kHoldGapMs) m_startMs += ctx.now - m_lastTickMs;
        m_lastTickMs = ctx.now;
    }
    switch (m_phase) {
        case Phase::Idle:
            return WorldClickStatus::Failed;
        case Phase::Done:
            return WorldClickStatus::Clicked;
        case Phase::Failed:
            return WorldClickStatus::Failed;
        case Phase::Approach: {
            if (ctx.now - m_startMs > static_cast<uint64_t>(m_params.approachTimeoutMs))
                return Fail(ctx, Key("click_fail_timeout"));
            const float dist = Dist(w.self.grid, m_target.grid);
            ctx.report.hasTarget = true;
            ctx.report.target = m_target.grid;
            if (dist <= m_params.interactRange) {
                ctx.mover.Stop(ctx.act);
                ctx.stuck.NoteIdle(w, ctx.now);
                m_phase = Phase::Settle;
                m_settleMs = m_stillMs = ctx.now;
                m_stillPos = w.self.grid;
                return WorldClickStatus::Running;
            }
            if (ctx.cursorBusy) {
                ctx.mover.Stop(ctx.act);
                ctx.stuck.NoteIdle(w, ctx.now);
                return WorldClickStatus::Running;
            }
            const PlanStatus ps = ctx.planner.Update(w.self.grid, m_target.grid, ctx.now, PursueObject(m_target.id));
            if (ps == PlanStatus::Unreachable) return Fail(ctx, Key("click_fail_unreachable"));
            const RecoveryState rs = ctx.stuck.Tick(w, ctx.mover, ctx.planner, ctx.act, ctx.log, m_target.grid,
                                                    m_params.interactRange, true, ctx.now);
            if (rs == RecoveryState::GaveUp) {
                ctx.stuck.Reset(ctx.now);
                return Fail(ctx, Key("click_fail_stuck"));
            }
            if (rs == RecoveryState::Recovering) return WorldClickStatus::Running;
            const MoveStatus ms = ctx.mover.Steer(w, ctx.planner.Path(), m_target.grid, ctx.act, &ctx.planner, ctx.now);
            if (ms == MoveStatus::NoKey) return Fail(ctx, Key("click_fail_no_move_key"));
            return WorldClickStatus::Running;
        }
        case Phase::Settle: {
            if (Dist(w.self.grid, m_stillPos) >= kStepCells) {
                m_stillPos = w.self.grid;
                m_stillMs = ctx.now;
            }
            const uint64_t stands = ctx.now - m_stillMs;
            if (stands < kStandMs) {
                if (ctx.now - m_settleMs >= kSettleMaxMs) m_phase = Phase::Approach;
                return WorldClickStatus::Running;
            }
            if ((w.self.actionFlags & kMovingFlag) != 0 && stands < kMovingFlagMaxMs) return WorldClickStatus::Running;
            if (Dist(w.self.grid, m_target.grid) > m_params.interactRange + 3.f) {
                // Slid away (pushed, or the object moved): approach again.
                m_phase = Phase::Approach;
                return WorldClickStatus::Running;
            }
            m_phase = Phase::Click;
            [[fallthrough]];
        }
        case Phase::Click: {
            if (ctx.cursorBusy) return WorldClickStatus::Running;
            Vec2 screen;
            bool ok = false;
            if (m_target.screenOffsetY > 0.f) {
                ok = ProjectWorld(w.proj, m_target.world, screen);
                screen.y -= m_target.screenOffsetY;
            } else {
                ok = ProjectLifted(w.proj, m_target.world, m_target.modelHeight * m_params.heightFactor, screen);
            }
            if (!ok || !OnScreen(w.proj, screen, 4.f)) return Fail(ctx, Key("click_fail_off_screen"));
            std::function<bool()> verify;
            if (ctx.hooks.isTargeted && m_target.targetableAddr != 0) {
                const uintptr_t addr = m_target.targetableAddr;
                const auto hook = ctx.hooks.isTargeted;
                verify = [hook, addr] { return hook(addr); };
            }
            m_checked = verify != nullptr;
            const ActResult r = ctx.act.WorldClick(screen, m_params.dwellMs, m_params.holdMs, m_params.button, verify,
                                                   m_params.reHovers, &m_note);
            if (r == ActResult::Ok) {
                m_phase = Phase::Done;
                ctx.log.Add(LogCat::Task, TrF("log_clicked_object", {{"id", Num("%u", m_target.id)},
                                                                     {"x", Num("%.0f", m_target.grid.x)},
                                                                     {"y", Num("%.0f", m_target.grid.y)}}));
                return WorldClickStatus::Clicked;
            }
            if (r == ActResult::NotReady || r == ActResult::CursorBusy) return WorldClickStatus::Running;
            return Fail(ctx, ActResultName(r));
        }
    }
    return WorldClickStatus::Failed;
}

}  // namespace fb
