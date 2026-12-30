// Actuator.cpp - see Actuator.h.
#include "Actuator.h"

#include "../common/BotLog.h"
#include "../common/Clock.h"
#include "../common/Strings.h"
#include "HumanMouse.h"
#include "Win32Input.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fb {

namespace {
constexpr uint32_t kClaimMs = 1500;        // one claim of the shared cursor (the channel caps it at 2 s) ...
constexpr uint64_t kClaimRenewMs = 500;    // ... renewed this often while a world click is under way
}  // namespace

const char* ActResultName(ActResult r) {
    switch (r) {
        case ActResult::Ok:         return Key("act_ok");
        case ActResult::Aborted:    return Key("act_aborted");
        case ActResult::NotReady:   return Key("act_not_ready");
        case ActResult::CursorBusy: return Key("act_cursor_busy");
        case ActResult::Refused:    return Key("act_refused");
    }
    return Key("common_unknown");
}

Actuator::Actuator() = default;

Actuator::~Actuator() { ReleaseAll(); }

void Actuator::Configure(const ActuatorConfig& c) {
    m_cfg = c;
    m_gate.Configure(c.gateMinMs, c.gateJitterMs);
}

bool Actuator::CanAct() const {
    if (m_abort && m_abort()) return false;
    return win::IsForeground(m_game);
}

ActResult Actuator::Abort(const char* why) {
    if (m_log && AnyHeld()) m_log->Add(LogCat::Input, TrF("log_input_aborted", {{"why", Tr(why)}}));
    ReleaseAll();
    return ActResult::Aborted;
}

POINT Actuator::ToPoint(const Vec2& v) const {
    return POINT{static_cast<LONG>(std::lround(v.x)), static_cast<LONG>(std::lround(v.y))};
}

void Actuator::Track(int vk, bool down) {
    const auto it = std::find(m_held.begin(), m_held.end(), vk);
    if (down) {
        if (it == m_held.end()) m_held.push_back(vk);
    } else if (it != m_held.end()) {
        m_held.erase(it);
    }
}

bool Actuator::IsHeld(int vk) const { return std::find(m_held.begin(), m_held.end(), vk) != m_held.end(); }

ActResult Actuator::KeyDown(int vk) {
    if (vk <= 0 || vk > 0xFE) return ActResult::Refused;
    if (!CanAct()) return Abort(Key("input_key_down"));
    if (IsHeld(vk)) return ActResult::Ok;
    const POINT p = ToPoint(m_cursor);
    if (!Press(vk, win::IsMouseVk(vk) && m_haveCursor ? &p : nullptr)) return ActResult::Refused;
    return ActResult::Ok;
}

void Actuator::KeyUp(int vk) {
    if (IsHeld(vk)) Release(vk);
}

bool Actuator::Press(int vk, const POINT* at) {
    // Its last release never went out: the game would take the new press for the old one.
    if (std::find(m_unreleased.begin(), m_unreleased.end(), vk) != m_unreleased.end()) Release(vk);
    if (!win::VkEvent(vk, true, m_game, at)) return false;
    Track(vk, true);
    return true;
}

void Actuator::Release(int vk, const POINT* at) {
    Track(vk, false);
    std::erase(m_unreleased, vk);
    if (!win::VkEvent(vk, false, m_game, at)) m_unreleased.push_back(vk);
}

void Actuator::ReleaseAll() {
    std::vector<int> down = std::exchange(m_unreleased, {});
    down.insert(down.end(), m_held.begin(), m_held.end());
    for (auto it = down.rbegin(); it != down.rend(); ++it) Release(*it);
    m_busy.MarkIdle();
}

ActResult Actuator::SetMoveKey(int vk, bool down) {
    if (!down) {
        if (m_moveVk != 0) KeyUp(m_moveVk);
        return ActResult::Ok;
    }
    if (vk <= 0) return ActResult::Refused;
    if (m_moveVk != 0 && m_moveVk != vk) KeyUp(m_moveVk);
    m_moveVk = vk;
    if (IsHeld(vk)) return CanAct() ? ActResult::Ok : Abort(Key("input_move_key"));
    return KeyDown(vk);
}

ActResult Actuator::MoveCursor(const Vec2& client) {
    if (!CanAct()) return Abort(Key("input_cursor_move"));
    if (!IsFinite(client)) return ActResult::Refused;
    win::MoveCursorClient(m_game, static_cast<int>(std::lround(client.x)), static_cast<int>(std::lround(client.y)));
    m_cursor = client;
    m_haveCursor = true;
    return ActResult::Ok;
}

ActResult Actuator::MoveCursorHuman(const Vec2& client) {
    if (!CanAct()) return Abort(Key("input_cursor_move"));
    if (!IsFinite(client)) return ActResult::Refused;
    if (!m_cfg.humanMouse) return MoveCursor(client);
    POINT from{};
    if (!win::GetCursorDesktop(from)) return MoveCursor(client);
    const POINT to = win::ClientToDesktop(m_game, static_cast<int>(std::lround(client.x)),
                                          static_cast<int>(std::lround(client.y)));
    const human::Config hc = human::MakeConfig(m_cfg.humanSpeed, m_cfg.humanCurvature, m_cfg.humanTremor);
    const auto traj = human::Generate(from.x, from.y, to.x, to.y, hc, m_rng.Engine()());
    const auto stop = [this] {
        KeepClaim();
        return !CanAct();
    };
    if (!human::Replay(traj, stop)) return Abort(Key("input_cursor_move"));
    m_cursor = client;
    m_haveCursor = true;
    return ActResult::Ok;
}

void Actuator::KeepClaim() {
    if (!m_claiming) return;
    const uint64_t now = NowMs();
    if (now - m_claimedMs < kClaimRenewMs) return;
    m_claimedMs = now;
    MarkCursorBusy(kClaimMs);
}

bool Actuator::GateReady() const { return m_gate.Ready(NowMs()); }

void Actuator::MarkGate() {
    m_gate.Mark(NowMs(), m_rng.UniformInt(0, m_gate.JitterMs()));
}

bool Actuator::SleepCancellable(int ms) {
    if (ms <= 0) return CanAct();
    const uint64_t end = NowMs() + static_cast<uint64_t>(ms);
    for (;;) {
        KeepClaim();
        if (!CanAct()) return false;
        const uint64_t now = NowMs();
        if (now >= end) return true;
        const uint64_t left = end - now;
        ::Sleep(static_cast<DWORD>(left > 5 ? 5 : left));
    }
}

ActResult Actuator::WaitGate(int maxWaitMs) {
    const uint64_t start = NowMs();
    for (;;) {
        KeepClaim();
        if (!CanAct()) return Abort(Key("input_gate_wait"));
        const uint64_t now = NowMs();
        if (m_gate.Ready(now)) return ActResult::Ok;
        if (now - start >= static_cast<uint64_t>(maxWaitMs < 0 ? 0 : maxWaitMs)) return ActResult::NotReady;
        const uint64_t left = m_gate.NextMs() - now;
        ::Sleep(static_cast<DWORD>(left > 5 ? 5 : (left == 0 ? 1 : left)));
    }
}

Vec2 Actuator::ClickJitter() { return m_rng.CenterBiased(static_cast<float>(m_cfg.clickJitterPx)); }

ActResult Actuator::UiClick(const Vec2& client, int vk, bool jitter) {
    if (!win::IsMouseVk(vk)) return ActResult::Refused;
    const ActResult g = WaitGate(400);
    if (g != ActResult::Ok) return g;
    const Vec2 at = jitter ? client + ClickJitter() : client;
    MarkCursorBusy(300);
    if (!win::MouseClick(vk, m_game, static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))))
        return ActResult::Refused;
    m_cursor = at;
    m_haveCursor = true;
    MarkGate();
    return ActResult::Ok;
}

ActResult Actuator::WorldClick(const Vec2& client, int dwellMs, int holdMs, int vk,
                               const std::function<bool()>& verifyHover, int reHovers, WorldClickNote* note) {
    if (note) *note = WorldClickNote{};
    if (!win::IsMouseVk(vk)) return ActResult::Refused;
    if (!CanAct()) return Abort(Key("input_world_click"));
    const Vec2 target = client + ClickJitter();
    // The cursor is ours until the click is out.
    struct Claim {
        Actuator& a;
        explicit Claim(Actuator& act) : a(act) {
            a.m_claiming = true;
            a.m_claimedMs = 0;
            a.KeepClaim();
        }
        ~Claim() { a.m_claiming = false; }
    } claim(*this);
    ActResult r = m_cfg.humanMouse ? MoveCursorHuman(target) : MoveCursor(target);
    if (r != ActResult::Ok) return r;
    if (!SleepCancellable(dwellMs)) return Abort(Key("input_hover_dwell"));
    Vec2 at = target;
    bool hovered = verifyHover && verifyHover();
    if (verifyHover && !hovered) {
        static const Vec2 kOffsets[] = {{0.f, -6.f}, {5.f, 3.f}, {-5.f, 3.f}, {0.f, 6.f}};
        for (int i = 0; i < reHovers && i < 4; ++i) {
            at = client + kOffsets[i];
            r = MoveCursor(at);
            if (r != ActResult::Ok) return r;
            if (!SleepCancellable((std::max)(30, dwellMs / 2))) return Abort(Key("input_re_hover"));
            hovered = verifyHover();
            if (hovered) break;
        }
        // Not confirmed after the re-hovers: press anyway (the hover flag is not
        // set for every object kind).
    }
    r = WaitGate(400);
    if (r != ActResult::Ok) return r;
    const POINT p = ToPoint(at);
    if (!Press(vk, &p)) return ActResult::Refused;
    if (note) *note = {true, hovered};
    const bool held = SleepCancellable(holdMs);
    Release(vk, &p);
    MarkGate();
    MarkCursorBusy(300);
    m_cursor = at;
    m_haveCursor = true;
    return held ? ActResult::Ok : Abort(Key("input_click_hold"));
}

ActResult Actuator::TapKey(int vk, int holdMs) {
    if (vk <= 0 || vk > 0xFE) return ActResult::Refused;
    const ActResult g = WaitGate(400);
    if (g != ActResult::Ok) return g;
    const POINT p = ToPoint(m_cursor);
    const POINT* at = (win::IsMouseVk(vk) && m_haveCursor) ? &p : nullptr;
    if (!Press(vk, at)) return ActResult::Refused;
    const bool ok = SleepCancellable(holdMs);
    Release(vk, at);
    MarkGate();
    return ok ? ActResult::Ok : Abort(Key("input_key_tap"));
}

ActResult Actuator::PressAt(int vk, const Vec2& client, int holdMs) {
    const ActResult m = MoveCursor(client);
    if (m != ActResult::Ok) return m;
    if (win::IsMouseVk(vk)) MarkCursorBusy(static_cast<uint32_t>(holdMs + 300));
    return TapKey(vk, holdMs > 0 ? holdMs : 30);
}

ActResult Actuator::TypeChatCommand(const std::string& utf8) {
    if (m_uiTask || utf8.empty()) return ActResult::Refused;
    const ActResult g = WaitGate(600);
    if (g != ActResult::Ok) return g;
    if (!CanAct()) return Abort(Key("input_chat"));
    // From the first Enter on the line is finished whatever the user does: a chat line left open would take his
    // keys, and the command with his next Enter. Only another window in front ends it (the keys would go there).
    auto wait = [this](DWORD ms) {
        ::Sleep(ms);
        return win::IsForeground(m_game);
    };
    win::ReleaseHeldModifiers();
    win::KeyEvent(VK_RETURN, true);
    win::KeyEvent(VK_RETURN, false);
    if (!wait(80)) return Abort(Key("input_chat"));
    win::SendUnicodeText(Utf8ToWide(utf8));
    if (!wait(50)) return Abort(Key("input_chat"));
    win::KeyEvent(VK_RETURN, true);
    win::KeyEvent(VK_RETURN, false);
    MarkGate();
    if (m_log) m_log->Add(LogCat::Input, TrF("log_input_chat", {{"command", utf8}}));
    return ActResult::Ok;
}

}  // namespace fb
