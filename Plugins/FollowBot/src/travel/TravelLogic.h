// TravelLogic.h - the pure decisions behind following the leader through a
// transition or portal (design §5.7): which vanish to follow, which object to
// click (re-resolved by id, else another usable one of the same kind near his
// last position), which portal kinds are plausible, when a remembered object
// is gone, whether a place can be walked to, the aim variation per attempt. No
// SDK: tests/test_travel.cpp.
#pragma once

#include "../nav/NavGrid.h"
#include "../world/World.h"
#include "TravelSettings.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace fb::travel {

// MultiplexPortal shared state "portal" (metadata/miscellaneousobjects/
// multiplexportal.ot, 2026-10-20 unpack): 0 uninitialised, 1 Player, 2 Town,
// 3 Map Device, 4 Map Return, 5 Camp Teleport, 6 Return To Parent Area,
// 7 Return To Child Area. Seen live: 3 on every map device portal, 4 on a
// player's own portal inside a map; 5 is, by its label ("Portal to <area> -
// <owner>"), the town side of a player's portal. The WorldBuilder reads it from
// StateMachine value 0 and publishes -1 when it cannot.
enum PortalKind : int {
    kPortalUnknown = -1,
    kPortalUninitialised = 0,
    kPortalPlayer = 1,
    kPortalTown = 2,
    kPortalMapDevice = 3,
    kPortalMapReturn = 4,
    kPortalCampTeleport = 5,
    kPortalToParentArea = 6,
    kPortalToChildArea = 7,
};

// The kind in StateMachine value 0: its low 32 bits (the high half of the slot holds
// something else). -1 for a value that is no kind (a wrong read).
inline int DecodePortalKind(uint64_t state0) {
    const int32_t kind = static_cast<int32_t>(static_cast<uint32_t>(state0));
    return kind >= 0 && kind < 32 ? kind : kPortalUnknown;
}

// The portal kind's key (lang/en.json).
inline const char* PortalKindName(int v) {
    switch (v) {
        case kPortalUnknown:       return Key("portal_kind_unknown");
        case kPortalUninitialised: return Key("portal_kind_not_set_up");
        case kPortalPlayer:        return Key("portal_kind_player");
        case kPortalTown:          return Key("portal_kind_town");
        case kPortalMapDevice:     return Key("portal_kind_map_device");
        case kPortalMapReturn:     return Key("portal_kind_map_return");
        case kPortalCampTeleport:  return Key("portal_kind_camp");
        case kPortalToParentArea:  return Key("portal_kind_parent");
        case kPortalToChildArea:   return Key("portal_kind_child");
        default:                   return Key("portal_kind_implausible");
    }
}

enum class PortalVerdict : uint8_t {
    Follow = 0,      // player / town / map device / map return / camp, or unknown (unreadable)
    OtherKindOff,    // parent / child area portal while that option is off
    NotSetUp,        // kind 0: the portal is not initialised
    Implausible      // a value outside the known kinds (wrong read)
};

inline PortalVerdict ClassifyPortalKind(int portalType, bool allowOtherKinds) {
    if (portalType == kPortalUnknown) return PortalVerdict::Follow;
    if (portalType >= kPortalPlayer && portalType <= kPortalCampTeleport) return PortalVerdict::Follow;
    if (portalType == kPortalToParentArea || portalType == kPortalToChildArea)
        return allowOtherKinds ? PortalVerdict::Follow : PortalVerdict::OtherKindOff;
    if (portalType == kPortalUninitialised) return PortalVerdict::NotSetUp;
    return PortalVerdict::Implausible;
}

// The object kind a follow-through vanish points at; Count for the others.
inline InteractKind TargetKindFor(VanishKind k) {
    switch (k) {
        case VanishKind::Transition: return InteractKind::AreaTransition;
        case VanishKind::BossArena:  return InteractKind::BossArena;
        case VanishKind::Portal:     return InteractKind::Portal;
        default:                     return InteractKind::Count;
    }
}

// Whether the settings allow following this kind of vanish through. Boss arenas
// share the transitions' switch: most arena entrances are ordinary transition
// objects, nothing the bot reads tells them apart.
inline bool KindEnabled(VanishKind k, const TravelSettings& s) {
    switch (k) {
        case VanishKind::Transition:
        case VanishKind::BossArena:  return s.followTransitions;
        case VanishKind::Portal:     return s.followPortals;
        default:                     return false;
    }
}

// The setting that switches a vanish kind off (for "not followed" reasons): the
// key of its Travel tab checkbox.
inline const char* KindSettingName(VanishKind k) {
    switch (k) {
        case VanishKind::Transition:
        case VanishKind::BossArena:  return Key("travel_follow_transitions");
        case VanishKind::Portal:     return Key("travel_follow_portals");
        default:                     return Key("common_none");
    }
}

// An object the bot may click to follow: a portal must have a plausible kind
// and must not be known closed (targetable == false means "read and closed";
// an unreadable Targetable stays true). Transitions are not gated on
// Targetable (some report it late); clicking a dead one fails the attempt.
inline bool UsableTarget(const Interactable& it, const TravelSettings& s) {
    if (it.kind != InteractKind::Portal) return true;
    if (ClassifyPortalKind(it.portalType, s.followOtherPortalKinds) != PortalVerdict::Follow) return false;
    return it.targetable && it.open;
}

// Re-resolves the target every tick: the object with `id` when it is still
// usable; otherwise the usable object of `kind` nearest to `anchor` (his last
// position) within `maxDist` cells, objects seen this tick first. The `excluded`
// ids are never picked as the fallback (objects that turned out to be gone).
// nullptr when nothing qualifies. Allocation-free.
inline const Interactable* ResolveTarget(const std::vector<Interactable>& list, uint32_t id, InteractKind kind,
                                         const Vec2& anchor, float maxDist, const TravelSettings& s,
                                         std::span<const uint32_t> excluded = {}) {
    if (id != 0) {
        for (const Interactable& it : list)
            if (it.id == id && it.kind == kind && UsableTarget(it, s)) return &it;
    }
    const Interactable* best = nullptr;
    float bestD = 0.f;
    bool bestVisible = false;
    for (const Interactable& it : list) {
        if (it.kind != kind || !UsableTarget(it, s)) continue;
        const float d = Dist(it.grid, anchor);
        if (d > maxDist || std::find(excluded.begin(), excluded.end(), it.id) != excluded.end()) continue;
        const bool better = !best || (it.visibleNow && !bestVisible) || (it.visibleNow == bestVisible && d < bestD);
        if (better) {
            best = &it;
            bestD = d;
            bestVisible = it.visibleNow;
        }
    }
    return best;
}

// How far from his last position another portal may stand when the one he seemed
// to use has a refused kind. One that is not set up let nobody through, so it was
// a portal near it. A parent / child area portal he can have used: only one he can
// have used just as well (within the vanish radius) is taken instead.
inline float ReachPastRefused(PortalVerdict refused, const TravelSettings& s) {
    return refused == PortalVerdict::OtherKindOff ? (std::min)(s.vanishRadius, s.fallbackRadius) : s.fallbackRadius;
}

enum class Route : uint8_t { Unknown = 0, Yes, No };

// Whether the area's own walkable grid (no temporary blocks) joins two places.
// Unknown when an end has no walkable ground within `snapRadius`.
inline Route RouteOnFoot(const NavGrid& grid, const Vec2& from, const Vec2& to, int snapRadius) {
    const auto part = [&](const Vec2& p) {
        int x = 0, y = 0;
        return NearestPassable(grid, nullptr, NavGrid::CellOf(p.x), NavGrid::CellOf(p.y), snapRadius, x, y) ? grid.PartOf(x, y)
                                                                                                            : 0u;
    };
    const uint32_t a = part(from), b = part(to);
    if (a == 0 || b == 0) return Route::Unknown;
    return a == b ? Route::Yes : Route::No;
}

// A remembered object (not in this tick's entity list) that has stayed unseen
// for `goneAfterMs` while we stand within `nearCells` of it - well inside the
// network bubble, where it would be listed if it still existed - is gone
// (a closed portal, a despawned transition).
inline bool LooksGone(const Interactable& it, const Vec2& self, uint64_t now, float nearCells, uint64_t goneAfterMs) {
    if (it.visibleNow) return false;
    if (Dist(it.grid, self) > nearCells) return false;
    return it.lastSeenMs != 0 && now >= it.lastSeenMs && now - it.lastSeenMs >= goneAfterMs;
}

// How each attempt aims: the first uses the setting; later ones vary the
// height on the object and nudge the point a little toward the character, so
// a click that kept landing on a decoration or a label edge moves.
struct AimVariant {
    float heightFactor = 0.5f;
    Vec2  gridOffset;          // added to the object's grid / world position (cells)
};

inline AimVariant AimForAttempt(int attempt, float baseHeightFactor, const Vec2& objectGrid, const Vec2& from) {
    static constexpr float kHeightScale[] = {1.0f, 0.55f, 1.4f, 0.25f, 0.8f, 1.15f};
    static constexpr float kNudge[] = {0.0f, 0.5f, -0.4f, 0.8f, 0.3f, -0.7f};   // cells, toward / across
    const int i = attempt < 0 ? 0 : attempt % 6;
    AimVariant a;
    a.heightFactor = std::clamp(baseHeightFactor * kHeightScale[i], 0.f, 1.f);
    if (i == 0) return a;
    Vec2 toward = Normalize(from - objectGrid);
    if (Length2(toward) < 1e-6f) toward = {0.f, 1.f};
    const Vec2 across = Perp(toward);
    a.gridOffset = toward * kNudge[i] + across * (kNudge[(i + 2) % 6] * 0.5f);
    return a;
}

// Time allowed to walk `cells` to an object (generous: paths bend, doors, stuck recovery).
inline int ApproachTimeoutMs(float cells) {
    const float ms = 8000.f + (cells > 0.f ? cells : 0.f) * 350.f;
    return static_cast<int>(std::clamp(ms, 12000.f, 60000.f));
}

}  // namespace fb::travel
