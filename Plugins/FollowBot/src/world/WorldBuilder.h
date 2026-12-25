// WorldBuilder.h - fills the per-tick World from the PluginSDK (design §5.1).
// Worker thread only (Reset: also once the worker is joined).
//
// Cadences:
//   every tick   gate, self, players, monsters; the leader's position live via
//                Components.ReadRender (the host refreshes far entities only
//                every 10th of its ticks)
//   100 ms       the leader's route
//   150 / 500 ms ground items: requested / not
//   200 ms       flasks, while requested
//   250 ms       interactables, and at once after an area change or on request;
//                skills and own buffs, while requested; the poll for a new
//                walkable grid (the host parses it after the area event)
//   200 / 400 ms the item panels, requested / not: a full Inventory.Scan, read
//                >= 80 ms later (InventoryScan.h, also for the backpack)
//   500 ms       leader buffs, while requested
// Monsters, items, inventories and the requested reads only while somebody reads
// them (BuildParams::details).
#pragma once

#include "HiddenMonsters.h"
#include "Interactables.h"
#include "InventoryScan.h"
#include "LeaderTracker.h"
#include "StashSearch.h"
#include "World.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace PluginSDK {
struct Context;
}

namespace fb {

struct WorldRequests;   // brain/Task.h

struct BuildParams {
    LeaderParams leader;
    // The bot runs (or a debug walk): only then, and only while it looks for a
    // stash in town / hideout, the host's wider entity scan and its stash-object
    // list are requested (host 365+, StashSearch.h).
    bool  botActive = false;
    bool  guildStash = false;     // the profile stashes into the guild stash
    // Somebody reads them (the bot, a settings tab, the debug overlay): monsters, ground
    // items, inventories and the requested reads. Without it only the gate, the players,
    // the leader and the world objects are kept up to date.
    bool  details = true;
};

class WorldBuilder {
public:
    explicit WorldBuilder(const PluginSDK::Context* sdk) : m_sdk(sdk) {}

    void Build(World& w, const WorldRequests& req, const BuildParams& p, uint64_t now);
    void Reset();   // forget every cache (the plugin is disabled)
    // Another character's profile is in use from now on: what was seen of the other profile's leader is not his.
    void ForgetLeader();

private:
    void BuildInteractables(World& w, uint64_t now);
    void BuildItems(World& w);
    void BuildInventory(World& w, bool fast, uint64_t now);
    void ReadBackpack(uint32_t area);
    void BuildNav(World& w, uint64_t now);
    void BuildRequested(World& w, const WorldRequests& req, uint64_t now);
    void UpdateScanFlags(const GameGate& g, const BuildParams& p, bool runNeedsStash, uint64_t now);
    void MergeStashObjects(std::vector<Interactable>& visible, uint64_t now);

    const PluginSDK::Context* m_sdk = nullptr;
    LeaderTracker      m_leader;
    InteractableMemory m_interactables;
    uint64_t m_lastInteractMs = 0;
    uint32_t m_area = 0;
    bool     m_haveArea = false;

    HiddenMonsters m_hiddenMonsters;

    std::vector<GroundItem> m_items;
    uint64_t m_lastItemsMs = 0;

    // Host entity scan flags this plugin requests (EntityScan::*), changed only
    // on transitions; m_scanFlagsSent false = unknown (sent on the next Build).
    uint32_t m_scanFlags = 0;
    bool     m_scanFlagsSent = false;
    StashSearch m_stashSearch;
    uint64_t m_stashDiagSig = 0;   // what the Stash tab's diagnostics last got
    uint64_t m_occMask = ~0ull;    // backpack occupancy the diagnostics last got

    std::vector<Vec2> m_route;
    uint64_t m_lastRouteMs = 0;
    uint32_t m_routeLeaderId = 0;

    InventoryScans m_scans;
    InventoryState m_inv;
    bool m_haveDetails = false;    // the last tick read them (BuildParams::details)
    uint64_t m_detailsSinceMs = 0; // since when they are read (or not): no older backpack reading counts

    // Walkable grid.
    const uint8_t* m_gridPtr = nullptr;
    std::shared_ptr<void> m_gridPin;   // the host's buffer behind it: freed, its address could be the next grid's
    int      m_gridW = 0, m_gridH = 0;
    uint64_t m_lastGridPollMs = 0;
    uint64_t m_navGen = 0;
    std::shared_ptr<const NavGrid> m_nav;
    std::shared_ptr<const HeightField> m_height;

    std::string m_selfName;
    uint32_t m_selfNameArea = 0;

    std::vector<SkillInfo> m_skills;   uint64_t m_skillsMs = 0;
    std::vector<BuffInfo>  m_selfBuffs; uint64_t m_selfBuffsMs = 0;
    std::vector<BuffInfo>  m_leaderBuffs; uint64_t m_leaderBuffsMs = 0;
    std::vector<FlaskInfo> m_flasks;   uint64_t m_flasksMs = 0;
};

}  // namespace fb
