// LeaderTracker.h - finds the leader among the other players, keeps his
// last-known position, velocity, route and action destination, and classifies
// how he vanished (design §5.1). Pure: no SDK (the WorldBuilder feeds it).
//
// Identity = the configured character name vs Entity.PlayerName (exact UTF-8,
// optionally case-insensitive), or "auto" = the only other player when exactly
// one is present, and from then on that player: another one who comes into range
// does not make him unknown, and when he leaves, the one who stays is not taken
// for him at once (pickHoldMs), so his way out can be followed.
//
// Vanish = missing for >= 2 consecutive ticks and >= 120 ms while our own area
// counter is unchanged. Classification at the vanish moment, in this order:
//   Died        his last HP was 0;
//   OutOfRange  he was within outOfRangeCells of us and his last position no
//               longer is: we were moved away (a respawn), he did not leave;
//   Transition / BossArena / Portal
//               the nearest object of those kinds within vanishRadius of his
//               last position, or within 3 cells of his action destination /
//               route end (portals only when open / targetable); when he was
//               already >= outOfRangeCells from us (he may simply have left our
//               entity range), his last position must be within
//               farVanishRadius of the object (or the destination test hold);
//   Checkpoint / Waypoint
//               the same test for those kinds, when no travel object qualified
//               (a transition is large and clicked from several cells away: it
//               wins over a nearer waypoint), or a nearer one than a portal he
//               neither stood at (portalNearCells) nor was heading to;
//   OutOfRange  his last distance from us was >= outOfRangeCells;
//   Unknown     otherwise.
// Reappearance clears the vanish.
//
// Stairs, lifts and arena entrances lead to another place of the same area, often
// still in sight: a position that jumps from next to a transition - between two
// sightings, or from where he vanished - is noted in LeaderState.jumps with that
// transition. Not when he was dead, and not between two checkpoints / waypoints.
#pragma once

#include "World.h"

#include <string>
#include <string_view>
#include <vector>

namespace fb {

struct LeaderParams {
    std::string name;                // UTF-8 character name, already cleaned (CharacterName); "" = not set
    bool  caseInsensitive = true;
    bool  autoPick = false;          // the only other player, when exactly one is present
    int   pickHoldMs = 8000;         // auto: the picked one stays the leader this long after he was last seen
    float vanishRadius = 10.f;
    float outOfRangeCells = 125.f;
    float farVanishRadius = 3.f;     // beyond outOfRangeCells: his last position this close to the object
    float destNearObjectCells = 3.f;
    float portalNearCells = 4.f;     // a portal is clicked from right next to it
    float teleportCells = 40.f;      // a jump this large in one tick resets the velocity
    float maxSpeed = 200.f;          // cells/s, beyond any walker: a jump of kJumpCells faster than this is no step
    float emaAlpha = 0.3f;
    int   vanishMinTicks = 2;
    int   vanishMinMs = 120;
    size_t maxRoute = 64;
};

// What the WorldBuilder read about the leader this tick.
struct LeaderObservation {
    bool       found = false;
    PlayerInfo info;                 // grid/world are the LIVE position (ReadRender)
    bool       hasActionDest = false;
    Vec2       actionDest;
    bool       routeUpdated = false; // `route` is a fresh read (route cadence)
    std::vector<Vec2> route;
};

// Index into `others` of the leader, -1 when none. `picked`: whom the automatic pick follows already
// (LeaderTracker::Picked, "" = nobody).
int FindLeader(const std::vector<PlayerInfo>& others, const LeaderParams& p, std::string_view picked = {});

// Vanish classification (pure function of the moment).
struct VanishInputs {
    Vec2  lastGrid;
    float lastDistance = 0.f;
    bool  lastDead = false;
    bool  weLeft = false;            // our own position moved out of his range since
    bool  hasActionDest = false;
    Vec2  actionDest;
    bool  hasRouteEnd = false;
    Vec2  routeEnd;
};
VanishInfo ClassifyVanish(const VanishInputs& in, const std::vector<Interactable>& interactables,
                          const LeaderParams& p, uint64_t nowMs);

class LeaderTracker {
public:
    void Reset();
    // `interactables` = this tick's visible + remembered ones (World.interactables).
    void Update(uint64_t nowMs, uint32_t areaCounter, const Vec2& selfGrid, const LeaderObservation& obs,
                const std::vector<Interactable>& interactables, const LeaderParams& p);
    const LeaderState& State() const { return m_state; }
    // For FindLeader: the player followed in this area until now, "" when nobody is or he has been missing for
    // pickHoldMs. Valid until the next Update.
    std::string_view Picked(uint64_t nowMs, uint32_t areaCounter, const LeaderParams& p) const;

private:
    void NoteJump(uint64_t nowMs, const PlayerInfo& info, const std::vector<Interactable>& interactables,
                  const LeaderParams& p);

    LeaderState m_state;
    int         m_missingTicks = 0;
    uint64_t    m_missingSinceMs = 0;
    bool        m_havePrev = false;
    Vec2        m_prevGrid;
    uint64_t    m_prevMs = 0;
    uint32_t    m_area = 0;
    bool        m_haveArea = false;
};

}  // namespace fb
