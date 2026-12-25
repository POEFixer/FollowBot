// DeathTask.h - detect death and respawn through the death screen
// (design §5.8). Exclusive task; preempts everything (Brain step 2).
//
// The Brain relies on:
//  - WantsToStart: w.self.dead (HP 0 with max HP > 0) for >= deadConfirmMs.
//    Every call also feeds the death tracker: a confirmed death that ends
//    while the task is not running (you or a party member respawned it, or a
//    hold aborted the task) is still counted, once.
//  - Start: release input; schedule the first try after respawnDelayMs +
//    0..respawnJitterMs. A death whose screen was already looked at goes on after
//    retryIntervalMs instead.
//  - Tick: find the visible "death_screen" (host 365+: Ui.FindElements by control
//    name) and its one "respawn_button". The button's text says where it leads:
//    in town / the hideout only with respawnElsewhere; greyed (party members can
//    still revive you) = wait. A click hovers first. maxRetries tries every
//    retryIntervalMs, then one every kSlowRetryMs; another text or state of the
//    button starts the fast tries again. A "confirmation_window" over the death
//    screen is answered only when it is the notice about the map boss, or the
//    question that follows leaving the area; any other one is yours.
//    Alive again -> count the death (mem.deathsSession; deaths in a map also
//    mem.deathsMap), clear position-dependent blacklists, Done. maxDeathsPerMap /
//    maxDeathsPerSession reached -> mem.RequestStop(reason). Without the host
//    functions or with autoRespawn off: stay Running with "respawn manually" and
//    log the reason once.
//  - KeepThroughHold: Loading and PanelUnknown (a respawn in town / hideout
//    loads a new area and restarts the inventory listing) and ForeignPanel (it
//    holds only a living character: the death is counted once the hold ends).
#pragma once

#include "../brain/Task.h"
#include "DeathLogic.h"

#include <string>
#include <vector>

namespace fb {

class DeathTask : public Task {
public:
    const char* Name() const override { return Key("task_death"); }

    bool WantsToStart(BotContext& ctx);
    void Start(BotContext& ctx);
    TaskStatus Tick(BotContext& ctx) override;
    void Abort(BotContext& ctx) override;
    bool AllowsCasts(CastClass) const override { return false; }
    bool KeepThroughHold(GateReason r) const override {
        return r == GateReason::Loading || r == GateReason::PanelUnknown || r == GateReason::ForeignPanel;
    }

    // A death is being handled (confirmed, not alive again yet).
    bool Pending() const { return m_tracker.Confirmed(); }

    // Debug tool ("Test death screen lookup"): what the lookup finds right now,
    // one entry per line for the Debug tab. Runs on the worker.
    static std::vector<LocText> ProbeDeathScreen(BotContext& ctx);

private:
    void BeginDeath(BotContext& ctx);
    void OnRevived(BotContext& ctx, bool byTask);
    TaskStatus HoldManual(BotContext& ctx, const LocText& why, bool dumpHint);
    TaskStatus AnswerWindow(BotContext& ctx, const PluginSDK::Context& sdk, uintptr_t window);
    LocText ButtonText() const;   // what the button says, in the game's language

    death::DeathTracker m_tracker;
    // The death being handled (from confirmed to alive again).
    bool        m_active = false;
    uint64_t    m_session = 0;          // mem.startedMs when it was confirmed (a death before Start is not counted)
    bool        m_inMap = false;
    std::string m_areaId;
    uint64_t    m_nextTryMs = 0;
    bool        m_looked = false;       // the respawn delay of this death is over: looked at the death screen
    int         m_tries = 0;            // tries in a row, one per look at the screen; a click put off or cut off gives its try back
    int         m_clicks = 0;
    uint64_t    m_lastClickMs = 0;
    int         m_confirms = 0;         // answers to a window of the game since the last click
    uint64_t    m_nextWindowMs = 0;     // when to look for such a window (after a click)
    std::string m_label;                // the button's text and state at the last try
    bool        m_enabled = false;
    uint64_t    m_greyedSinceMs = 0;    // the button looks greyed since then (0 = it does not)
    bool        m_waitLogged = false;   // waiting for the party
    bool        m_manualLogged = false;
    LocText     m_manualWhy;
};

}  // namespace fb
