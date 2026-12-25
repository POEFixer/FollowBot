// Leaves the map through an own portal and comes back: a helper StashTask drives. Pure: no SDK.
//
// - Leave: mem.trip remembers the map. The portal key is pressed on the first TickLeave, inside a tick, where
//   the actuator's checks apply, and once more when no new portal shows up within portalWaitMs. Then
//   FindNewPortal, WorldClick, and the area change into a town / hideout = Arrived. Enemies within
//   tripNoEnemyRadius cancel the trip until the portal is found, not while the bot walks to it.
// - Return: FindReturnPortal around our arrival point, WorldClick, the area change = Arrived, mem.trip
//   cleared. Without an arrival point (the task was interrupted, or nothing was found around it) it looks
//   around where we stand, and farther.
// - A portal gets travel.maxAttempts tries, each with a fresh approach; the area must change within
//   travel.areaChangeTimeoutMs of a click.
// - A failed leave is Failed and clears mem.trip; a failed return is Stranded and keeps it for another try.
// - In the new area an id not read yet, or still the one we left, gets kArrivalSettleMs to say what it is;
//   any other map fails the leave. The arrival point is taken once our character is read there.
// - You changed the area while the run was held: before the portal opened the trip begins anew from there, or
//   ends in a town / hideout; on the way back it is over.
#pragma once

#include "../brain/Task.h"
#include "../travel/WorldClick.h"

#include <vector>

namespace fb {

enum class TripStatus : uint8_t { Running = 0, Arrived, Failed, Stranded };

class PortalTrip {
public:
    void BeginLeave(BotContext& ctx);
    TripStatus TickLeave(BotContext& ctx);
    void BeginReturn(BotContext& ctx);
    TripStatus TickReturn(BotContext& ctx);
    void Abort(BotContext& ctx);
    // A hold of `gap` ms between two ticks is no waiting time.
    void ShiftTimers(uint64_t gap);

    bool CursorCritical() const { return m_click.CursorCritical(); }
    const LocText& FailReason() const { return m_fail; }

    // What the trip does right now: a key ("" when idle).
    const char* PhaseText() const;
    bool Returning() const { return m_returning; }
    // On the way back with the portal not clicked yet. After the click a loading screen may
    // already be coming, and only the trip knows what to do with the new area.
    bool CanCallOff(const World& w) const {
        return m_returning && (m_phase == Phase::FindReturn || m_phase == Phase::Click) && w.gate.areaCounter == m_startArea;
    }
    uint32_t PortalId() const { return m_portalId; }

    // A portal that appeared after the key press: kind Portal, id not in
    // `before`, within `radius` cells of `self`, portalType 1 / 2 / 4 or unknown.
    // Nearest first; nullptr when none.
    static const Interactable* FindNewPortal(const std::vector<Interactable>& list, const std::vector<uint32_t>& before,
                                             const Vec2& self, float radius);
    // The portal back: kind Portal with portalType 1 / 2 / 3 / 4 or unknown, within
    // `radius` cells of `from`; targetable first, then a known type, then the
    // nearest. nullptr when none.
    static const Interactable* FindReturnPortal(const std::vector<Interactable>& list, const Vec2& from, float radius);

private:
    enum class Phase : uint8_t { Idle = 0, Press, WaitPortal, FindReturn, Click, WaitArea, Done, Failed };

    TripStatus Fail(BotContext& ctx, const LocText& why, TripStatus st);
    TripStatus TickClickAndArea(BotContext& ctx);
    // Just after our area changed (m_arrivedMs): its id is not read yet or still the one we left.
    // The counter can move before the id is read: no verdict on the old one.
    bool AreaUnread(const BotContext& ctx) const;
    void StartClick(BotContext& ctx, const Interactable& portal);

    WorldClick  m_click;
    LocText     m_fail;
    uint64_t    m_phaseMs = 0;
    uint32_t    m_startArea = 0;
    Phase       m_phase = Phase::Idle;
    bool        m_returning = false;
    std::vector<uint32_t> m_before;     // portal ids known when the key was pressed
    uint32_t    m_portalId = 0;
    int         m_presses = 0;
    int         m_clicks = 0;
    uint64_t    m_clickMs = 0;
    uint64_t    m_arrivedMs = 0;        // the new area was seen first (0 = not yet)
    Vec2        m_arrival;              // where we stood right after arriving in town / hideout
    bool        m_haveArrival = false;
    uint32_t    m_arrivalArea = 0;      // the area counter m_arrival belongs to
    TripStatus  m_failStatus = TripStatus::Failed;
};

}  // namespace fb
