// DeathTask.cpp - see DeathTask.h. The decisions live in DeathLogic.h (pure,
// tested); this file reads the death screen through the SDK.
// FB_TESTS_EXCLUDE: adapter (PluginSDK UI reads); not built into tests/.
#include "DeathTask.h"

#include "../../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "../common/BotLog.h"
#include "../common/Strings.h"
#include "../input/Actuator.h"
#include "../move/Mover.h"
#include "../move/StuckRecovery.h"
#include "../nav/PathPlanner.h"

#include <algorithm>
#include <string>

namespace fb {

namespace {

using PluginSDK::UiMatchKind;

bool HostCanFind(const PluginSDK::Context* sdk) { return sdk && sdk->Ui.HasFindElements(); }

// The visible death screen, 0 when none.
uintptr_t FindVisibleDeathScreen(const PluginSDK::Context& sdk) {
    const auto found = sdk.Ui.FindElements(0, death::kDeathScreen, UiMatchKind::ControlName, death::kDeathScreenDepth,
                                           true, 1);
    return found.empty() ? 0 : found.front();
}

// The text an element shows: its own, or that of the first label inside it.
std::string ShownText(const PluginSDK::Context& sdk, uintptr_t addr) {
    std::string t = sdk.Ui.GetText(addr);
    if (!t.empty()) return t;
    for (const uintptr_t child : sdk.Ui.GetChildren(addr)) {
        if (!sdk.Ui.IsVisible(child)) continue;
        t = sdk.Ui.GetText(child);
        if (!t.empty()) return t;
    }
    return {};
}

// A visible button below `parent`, with its rectangle when it can be clicked.
struct ButtonRead {
    uintptr_t   addr = 0;          // 0 = not on screen
    bool        clickable = false; // the rectangle is usable
    bool        enabled = false;
    float       x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    std::string label;

    Vec2 Centre() const { return {x + w * 0.5f, y + h * 0.5f}; }
};

ButtonRead ReadButton(const PluginSDK::Context& sdk, uintptr_t parent, const char* name, int screenW, int screenH) {
    ButtonRead b;
    const auto found = sdk.Ui.FindElements(parent, name, UiMatchKind::ControlName, death::kButtonDepth, true, 1);
    if (found.empty()) return b;
    b.addr = found.front();
    b.clickable = sdk.Ui.ComputeScreenRect(b.addr, b.x, b.y, b.w, b.h) &&
                  death::RectClickable(b.x, b.y, b.w, b.h, screenW, screenH);
    b.enabled = (sdk.Ui.Read(b.addr).Flags & death::kButtonEnabledFlag) != 0;
    b.label = ShownText(sdk, b.addr);
    return b;
}

// The game's window over the death screen (a question or a notice), 0 when none.
uintptr_t FindGameWindow(const PluginSDK::Context& sdk) {
    const auto found =
        sdk.Ui.FindElements(0, death::kConfirmWindow, UiMatchKind::ControlName, death::kDeathScreenDepth, true, 1);
    return found.empty() ? 0 : found.front();
}

std::string WindowMessage(const PluginSDK::Context& sdk, uintptr_t window) {
    const auto found =
        sdk.Ui.FindElements(window, death::kConfirmMessage, UiMatchKind::ControlName, death::kButtonDepth, true, 1);
    return found.empty() ? std::string() : ShownText(sdk, found.front());
}

constexpr int kHoverMs = 120;   // on the button before the press: an instant press can go to what was hovered before
constexpr int kPressMs = 40;
constexpr uint64_t kClickEffectMs = 10000;   // alive this soon after a click: the click did it
constexpr uint64_t kWindowAfterMs = 1000;     // the game's question shows up within this after a click
constexpr uint64_t kWindowEveryMs = 2000;     // then looked for, and answered again, this often
constexpr int kMaxConfirms = 5;               // answers to one click on the respawn button

}  // namespace

// ---------------------------------------------------------------------------
// Death tracking
// ---------------------------------------------------------------------------

void DeathTask::BeginDeath(BotContext& ctx) {
    const World& w = ctx.w;
    m_active = true;
    m_session = ctx.mem.startedMs;
    m_inMap = w.gate.isMap;
    m_areaId = w.gate.areaId;
    m_nextTryMs = 0;
    m_tries = 0;
    m_clicks = 0;
    m_label.clear();
    m_enabled = false;
    m_confirms = 0;
    m_nextWindowMs = 0;
    m_greyedSinceMs = 0;
    m_waitLogged = false;
    m_manualLogged = false;
    const LocText area = m_areaId.empty() ? Tr("death_this_area") : TrF("text_verbatim", {{"text", m_areaId}});
    ctx.log.Add(LogCat::Death, TrF(m_inMap ? Key("log_death_died_map") : Key("log_death_died"), {{"area", area}}));
}

void DeathTask::OnRevived(BotContext& ctx, bool byTask) {
    if (!m_active) return;
    m_active = false;
    const double secs =
        m_tracker.ConfirmedMs() != 0 && ctx.now >= m_tracker.ConfirmedMs()
            ? static_cast<double>(ctx.now - m_tracker.ConfirmedMs()) / 1000.0
            : 0.0;
    BotMemory& mem = ctx.mem;
    if (mem.startedMs == 0 || m_session != mem.startedMs) {
        ctx.log.Add(LogCat::Death, Tr("log_death_not_counted"));
        return;
    }
    ++mem.deathsSession;
    if (m_inMap) ++mem.deathsMap;
    mem.lastDeathMs = ctx.now;
    // Items given up as unreachable from where we were, stuck history and the
    // path all depend on the old position.
    mem.lootBlacklist.clear();
    ctx.stuck.Reset(ctx.now);
    ctx.planner.Clear();
    const bool byBot = byTask && m_clicks > 0 && (!m_manualLogged || ctx.now - m_lastClickMs < kClickEffectMs);
    const char* how = !byTask          ? Key("death_how_without_bot")
                      : byBot          ? Key("death_how_bot")
                      : m_manualLogged ? Key("death_how_manual")
                                       : Key("death_how_revived");
    if (byBot)
        ctx.log.Add(LogCat::Death, TrF("log_death_alive_button", {{"seconds", Num("%.1f", secs)},
                                                                  {"how", Tr(how)},
                                                                  {"button", ButtonText()},
                                                                  {"map", Num("%d", mem.deathsMap)},
                                                                  {"session", Num("%d", mem.deathsSession)}}));
    else
        ctx.log.Add(LogCat::Death, TrF("log_death_alive", {{"seconds", Num("%.1f", secs)},
                                                           {"how", Tr(how)},
                                                           {"map", Num("%d", mem.deathsMap)},
                                                           {"session", Num("%d", mem.deathsSession)}}));
    const death::LimitVerdict lv = death::CheckDeathLimits(mem.deathsMap, mem.deathsSession, m_inMap, ctx.p.death);
    if (lv.stop) {
        ctx.log.Add(LogCat::Death, TrF("log_death_limit", {{"why", lv.reason}}));
        mem.RequestStop(lv.reason);
    }
}

bool DeathTask::WantsToStart(BotContext& ctx) {
    const World& w = ctx.w;
    const auto ev = m_tracker.Observe(w.self.valid, w.self.dead, ctx.now, ctx.p.death.deadConfirmMs);
    if (ev == death::DeathTracker::Event::Revived) {
        OnRevived(ctx, false);
        return false;
    }
    if (ev == death::DeathTracker::Event::Confirmed) BeginDeath(ctx);
    return w.self.dead && m_tracker.Confirmed();
}

void DeathTask::Start(BotContext& ctx) {
    const DeathSettings& s = ctx.p.death;
    ctx.mover.Stop(ctx.act);
    ctx.act.ReleaseAll();
    ctx.planner.Clear();
    if (!m_active) BeginDeath(ctx);
    if (m_tries == 0) {
        const int jitter = s.respawnJitterMs > 0 ? ctx.act.Random().UniformInt(0, s.respawnJitterMs) : 0;
        m_nextTryMs = ctx.now + static_cast<uint64_t>(s.respawnDelayMs + jitter);
        if (s.autoRespawn)
            ctx.log.Add(LogCat::Death, TrF("log_death_respawning_in",
                                           {{"seconds", Num("%.1f", static_cast<double>(s.respawnDelayMs + jitter) / 1000.0)}}));
    } else {
        // Resumed after a hold: next try after the retry interval.
        m_nextTryMs = ctx.now + static_cast<uint64_t>(s.retryIntervalMs);
    }
}

void DeathTask::Abort(BotContext& ctx) {
    // Keeps the death (tracker, tries): Start resumes it. The Brain releases input.
    (void)ctx;
}

TaskStatus DeathTask::HoldManual(BotContext& ctx, const LocText& why, bool dumpHint) {
    ctx.report.detail = TrF("detail_death_manual", {{"why", why}});
    if (!m_manualLogged || !(m_manualWhy == why)) {
        m_manualLogged = true;
        m_manualWhy = why;
        ctx.log.Add(LogCat::Death, TrF(dumpHint ? Key("log_death_manual_hint") : Key("log_death_manual"), {{"why", why}}));
        if (ctx.p.death.autoRespawn) ctx.mem.NoteError(TrF("error_death_manual", {{"why", why}}), ctx.now);
    }
    return TaskStatus::Running;
}

LocText DeathTask::ButtonText() const {
    return m_label.empty() ? Tr("death_button_respawn") : TrF("text_verbatim", {{"text", m_label}});
}

// The game asks or tells something over the death screen: answer only what is safe.
TaskStatus DeathTask::AnswerWindow(BotContext& ctx, const PluginSDK::Context& sdk, uintptr_t window) {
    const World& w = ctx.w;
    m_nextWindowMs = ctx.now + kWindowEveryMs;
    const std::string message = WindowMessage(sdk, window);
    const ButtonRead yes = ReadButton(sdk, window, death::kConfirmAction, w.gate.screenW, w.gate.screenH);
    if (!yes.clickable || m_confirms >= kMaxConfirms ||
        !death::MayConfirm(message, m_clicks > 0, ctx.p.death.respawnElsewhere))
        return HoldManual(ctx, Tr("death_why_question"), false);
    if (ctx.act.WorldClick(yes.Centre(), kHoverMs, kPressMs, VK_LBUTTON, nullptr, 0) == ActResult::Ok) {
        ++m_confirms;
        // The respawn is under way: leave it the normal time before the button is clicked again.
        m_nextTryMs = (std::max)(m_nextTryMs, ctx.now + static_cast<uint64_t>(ctx.p.death.retryIntervalMs));
        ctx.log.Add(LogCat::Death, death::IsOneOf(message, death::kBossNotice) ? Tr("log_death_notice_closed")
                                                                               : Tr("log_death_leave_confirmed"));
    } else {
        m_nextWindowMs = ctx.now;
    }
    ctx.report.detail = Tr("detail_death_waiting_click");
    return TaskStatus::Running;
}

TaskStatus DeathTask::Tick(BotContext& ctx) {
    const World& w = ctx.w;
    const DeathSettings& s = ctx.p.death;
    const auto ev = m_tracker.Observe(w.self.valid, w.self.dead, ctx.now, s.deadConfirmMs);
    if (ev == death::DeathTracker::Event::Revived) {
        OnRevived(ctx, true);
        return TaskStatus::Done;
    }
    ctx.stuck.NoteIdle(w, ctx.now);
    if (!w.self.valid) {
        ctx.report.detail = Tr("detail_death_waiting_game");
        return TaskStatus::Running;
    }
    if (!w.self.dead) return TaskStatus::Done;   // alive without a confirmed death (a short life-0 read)

    if (!s.autoRespawn) return HoldManual(ctx, Tr("death_why_auto_off"), false);
    const PluginSDK::Context* sdk = ctx.sdk;
    if (!HostCanFind(sdk)) return HoldManual(ctx, Tr("death_why_old_host"), false);

    const std::string maxTries = Num("%d", s.maxRetries);
    // A click can bring up a question: looked for on its own clock, the next try may be far off.
    if (m_clicks > 0 && ctx.now >= m_nextWindowMs && !ctx.cursorBusy) {
        m_nextWindowMs = ctx.now + kWindowEveryMs;
        if (const uintptr_t window = FindGameWindow(*sdk)) return AnswerWindow(ctx, *sdk, window);
    }
    if (ctx.now < m_nextTryMs) {
        const double in = static_cast<double>(m_nextTryMs - ctx.now) / 1000.0;
        if (m_waitLogged) ctx.report.detail = Tr("detail_death_wait_party");
        else if (m_manualLogged) ctx.report.detail = TrF("detail_death_manual", {{"why", m_manualWhy}});
        else if (m_clicks == 0) ctx.report.detail = TrF("detail_death_respawning_in", {{"seconds", Num("%.1f", in)}});
        else
            ctx.report.detail = TrF("detail_death_clicked_waiting", {{"button", ButtonText()},
                                                                     {"try", Num("%d", m_tries)},
                                                                     {"max", maxTries}});
        return TaskStatus::Running;
    }
    if (ctx.cursorBusy) {
        ctx.report.detail = Tr("detail_death_cursor_busy");
        return TaskStatus::Running;
    }

    // One try: find the button, judge it, click it. The tries never end: after maxRetries
    // they only get slower, for what blocks the respawn may pass (a boss fight, the party).
    ++m_tries;
    m_nextTryMs = ctx.now + death::RetryDelayMs(m_tries, s);
    const std::string tryNow = Num("%d", m_tries);
    const uintptr_t screen = FindVisibleDeathScreen(*sdk);
    if (screen == 0) {
        if (m_tries <= s.maxRetries)
            ctx.log.Add(LogCat::Death, TrF("log_death_no_screen", {{"try", tryNow}, {"max", maxTries}, {"name", death::kDeathScreen}}));
        if (m_tries >= s.maxRetries) return HoldManual(ctx, Tr("death_why_no_screen"), true);
        ctx.report.detail = TrF("detail_death_looking", {{"try", tryNow}, {"max", maxTries}});
        return TaskStatus::Running;
    }

    if (const uintptr_t window = FindGameWindow(*sdk)) return AnswerWindow(ctx, *sdk, window);

    const ButtonRead b = ReadButton(*sdk, screen, death::kRespawn, w.gate.screenW, w.gate.screenH);
    if (!b.clickable) {
        if (m_tries <= s.maxRetries)
            ctx.log.Add(LogCat::Death, TrF("log_death_no_button", {{"try", tryNow}, {"max", maxTries}}));
        if (m_tries >= s.maxRetries) return HoldManual(ctx, Tr("death_why_no_button"), true);
        ctx.report.detail = TrF("detail_death_no_button", {{"try", tryNow}, {"max", maxTries}});
        return TaskStatus::Running;
    }
    // Another offer than at the last try (the party died, the boss fight ended): the fast tries start again.
    if (b.enabled != m_enabled || b.label != m_label) {
        m_enabled = b.enabled;
        m_label = b.label;
        m_tries = 1;
        m_nextTryMs = ctx.now + death::RetryDelayMs(m_tries, s);
        m_waitLogged = false;
        m_manualLogged = false;
    }
    if (b.enabled) m_greyedSinceMs = 0;
    else if (m_greyedSinceMs == 0) m_greyedSinceMs = ctx.now;
    const uint64_t greyedMs = b.enabled ? 0 : ctx.now - m_greyedSinceMs;
    switch (death::DecideButton(b.enabled, death::JudgeButtonText(b.label), s.respawnElsewhere, greyedMs)) {
        case death::ButtonStep::WaitForParty:
            // Greyed: nothing to click until it changes. Looked at again at the normal rate.
            m_tries = 0;
            m_nextTryMs = ctx.now + static_cast<uint64_t>(s.retryIntervalMs);
            ctx.report.detail = Tr("detail_death_wait_party");
            if (!m_waitLogged) ctx.log.Add(LogCat::Death, Tr("detail_death_wait_party"));
            m_waitLogged = true;
            return TaskStatus::Running;
        case death::ButtonStep::KeepOut:
            return HoldManual(ctx, Tr("death_why_elsewhere"), false);
        case death::ButtonStep::CannotTell:
            return HoldManual(ctx, Tr("death_why_no_text"), false);
        case death::ButtonStep::Click:
            break;
    }
    if (m_clicks > 0 && m_tries > s.maxRetries) HoldManual(ctx, TrF("death_why_tries", {{"tries", maxTries}}), true);
    const std::string tryText = Num("%d", m_tries);
    const Vec2 at = b.Centre();
    const ActResult r = ctx.act.WorldClick(at, kHoverMs, kPressMs, VK_LBUTTON, nullptr, 0);
    if (r == ActResult::Ok) {
        ++m_clicks;
        m_lastClickMs = ctx.now;
        m_greyedSinceMs = 0;   // greyed: the next click after another wait
        m_confirms = 0;
        m_nextWindowMs = ctx.now + kWindowAfterMs;
        ctx.log.Add(LogCat::Death, TrF("log_death_clicked", {{"try", tryText},
                                                             {"max", maxTries},
                                                             {"button", ButtonText()},
                                                             {"x", Num("%.0f", at.x)},
                                                             {"y", Num("%.0f", at.y)}}));
        ctx.report.detail = TrF("detail_death_clicked", {{"button", ButtonText()}, {"try", tryText}, {"max", maxTries}});
    } else if (r == ActResult::NotReady || r == ActResult::CursorBusy) {
        // Not sent: the same try again on the next tick.
        --m_tries;
        m_nextTryMs = ctx.now;
        ctx.report.detail = Tr("detail_death_waiting_click");
    } else {
        ctx.log.Add(LogCat::Death, TrF("log_death_click_not_sent", {{"try", tryText}, {"max", maxTries}, {"why", Tr(ActResultName(r))}}));
        ctx.report.detail = Tr("detail_death_click_not_sent");
    }
    return TaskStatus::Running;
}

// ---------------------------------------------------------------------------
// Debug probe
// ---------------------------------------------------------------------------

std::vector<LocText> DeathTask::ProbeDeathScreen(BotContext& ctx) {
    std::vector<LocText> out;
    out.push_back(Tr("probe_heading"));
    const PluginSDK::Context* sdk = ctx.sdk;
    if (!sdk) {
        out.push_back(Tr("probe_no_host"));
        return out;
    }
    const bool names = sdk->Ui.HasControlNames();
    const bool find = sdk->Ui.HasFindElements();
    out.push_back(TrF("probe_host", {{"names", names ? Tr("common_yes") : Tr("common_no")},
                                     {"search", find ? Tr("common_yes") : Tr("common_no")}}));
    if (!find) {
        out.push_back(Tr("probe_needs_365"));
        return out;
    }
    const World& w = ctx.w;
    out.push_back(w.self.dead ? Tr("probe_dead") : Tr("probe_alive"));

    auto rectText = [&](uintptr_t addr) {
        float x = 0.f, y = 0.f, rw = 0.f, rh = 0.f;
        if (!sdk->Ui.ComputeScreenRect(addr, x, y, rw, rh)) return Tr("probe_no_rect");
        const std::string rect = Num("%.0f,%.0f %.0fx%.0f", x, y, rw, rh);
        if (death::RectClickable(x, y, rw, rh, w.gate.screenW, w.gate.screenH))
            return TrF("text_verbatim", {{"text", rect}});
        return TrF("probe_rect_not_clickable", {{"rect", rect}});
    };

    const auto all = sdk->Ui.FindElements(0, death::kDeathScreen, UiMatchKind::ControlName, death::kDeathScreenDepth,
                                          false, 4);
    if (all.empty()) {
        out.push_back(TrF("probe_screen_not_found", {{"levels", Num("%d", death::kDeathScreenDepth)}}));
        return out;
    }
    const auto vis = sdk->Ui.FindElements(0, death::kDeathScreen, UiMatchKind::ControlName, death::kDeathScreenDepth,
                                          true, 1);
    const uintptr_t screen = vis.empty() ? all.front() : vis.front();
    out.push_back(vis.empty() ? Tr("probe_screen_hidden") : TrF("probe_screen_visible", {{"rect", rectText(screen)}}));
    if (all.size() > 1) out.push_back(TrF("probe_found_count", {{"count", Num("%d", static_cast<int>(all.size()))}}));

    const ButtonRead b = ReadButton(*sdk, screen, death::kRespawn, w.gate.screenW, w.gate.screenH);
    if (b.addr == 0) {
        const auto any = sdk->Ui.FindElements(screen, death::kRespawn, UiMatchKind::ControlName, death::kButtonDepth, false, 1);
        out.push_back(TrF(any.empty() ? Key("probe_button_not_found") : Key("probe_button_hidden"), {{"name", death::kRespawn}}));
    } else {
        out.push_back(TrF("probe_button_visible", {{"name", death::kRespawn}, {"rect", rectText(b.addr)}}));
        out.push_back(TrF("probe_button_text", {{"text", b.label}, {"enabled", b.enabled ? Tr("common_yes") : Tr("common_no")}}));
    }
    const uintptr_t window = FindGameWindow(*sdk);
    if (window != 0) out.push_back(TrF("probe_game_window", {{"text", WindowMessage(*sdk, window)}}));

    const DeathSettings& s = ctx.p.death;
    const death::RespawnPlace place = death::JudgeButtonText(b.label);
    if (b.addr != 0 && place == death::RespawnPlace::Unknown) out.push_back(Tr("probe_no_game_texts"));
    const death::ButtonStep step = death::DecideButton(b.enabled, place, s.respawnElsewhere);
    if (!s.autoRespawn) out.push_back(Tr("death_why_auto_off"));
    else if (window != 0) out.push_back(Tr("probe_would_answer_window"));
    else if (b.addr == 0 || !b.clickable) out.push_back(Tr("probe_would_click_nothing"));
    else if (step == death::ButtonStep::WaitForParty) out.push_back(Tr("detail_death_wait_party"));
    else if (step == death::ButtonStep::KeepOut) out.push_back(Tr("death_why_elsewhere"));
    else if (step == death::ButtonStep::CannotTell) out.push_back(Tr("death_why_no_text"));
    else out.push_back(TrF("probe_would_click", {{"button", b.label.empty() ? Tr("death_button_respawn")
                                                                            : TrF("text_verbatim", {{"text", b.label}})}}));
    if (!names) out.push_back(Tr("probe_no_names"));
    return out;
}

}  // namespace fb
