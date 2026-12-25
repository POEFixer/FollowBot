// BotView.h - the immutable picture the worker publishes after every tick for
// the render thread (shared_ptr<const BotView>): the debug overlay, the status
// window and the settings tabs show it. The decision log (BotLog.h) and the
// diagnostics of the Loot tab (PickupTask) and of the Stash tab (StashDiag.h)
// have a channel of their own.
#pragma once

#include "../world/World.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fb {

struct InteractableView {
    uint32_t     id = 0;
    InteractKind kind = InteractKind::Other;
    int          portalType = -1;
    Vec2         grid;
    Vec3         world;
    bool         targetable = true;
    bool         visibleNow = false;
};

struct MarkerView {
    Vec2        grid;
    uint32_t    color = 0xFFFFFFFFu;
    const char* label = "";          // a key (lang/en.json), "" = none
};

struct BlockView {
    Vec2 center;
    int  radius = 0;
};

struct BotView {
    uint64_t    nowMs = 0;
    bool        running = false;
    bool        paused = false;
    // Texts are keys (lang/en.json) or LocTexts: the render thread translates them.
    std::string gateReason;          // a key; empty = not holding
    std::string mode;                // a key: what the bot does
    std::string taskName;            // the active exclusive task's key ("" = Follow)
    LocText     taskDetail;
    LocText     lastError;
    std::vector<LocText> debugResult;   // the last debug-tool result, one entry per line

    // Game.
    bool        attached = false;
    bool        inGame = false;
    bool        foreground = false;
    std::string areaId;
    uint32_t    areaCounter = 0;
    bool        isTown = false, isHideout = false, isMap = false;
    std::string characterName;
    int         profileIndex = 0;
    std::string profileName;
    bool        profileAuto = false;
    bool        hostHasControlNames = false, hostHasStashTabs = false, hostHasStashObjects = false;

    // Self / leader.
    Vec2        selfGrid;
    float       hpPct = 0.f;
    bool        leaderConfigured = false;
    bool        leaderVisible = false;
    std::string leaderName;
    Vec2        leaderGrid;
    Vec3        leaderWorld;
    Vec2        leaderLastGrid;
    float       leaderDistance = -1.f;
    float       leaderSpeed = 0.f;
    VanishKind  vanish = VanishKind::None;
    std::vector<Vec2> leaderRoute;
    std::vector<std::string> nearbyPlayers;

    // Movement.
    std::vector<Vec2> path;
    std::string planStatus;          // a key
    bool        hasLookahead = false;
    Vec2        lookahead;
    bool        hasCursor = false;
    Vec2        cursorClient;
    bool        moving = false;
    bool        sprinting = false;
    float       followDistance = 0.f, stopDistance = 0.f;
    std::string stuckStep;           // a key
    int         stuckEpisodes = 0;
    std::vector<Vec2> stuckMarks;
    std::vector<BlockView> blocks;

    // World objects.
    std::vector<InteractableView> interactables;
    std::vector<MarkerView> markers;         // task markers (loot targets, blacklisted, ...)
    int         monsters = 0;
    int         groundItems = 0;
    int         usedCells = 0;
    bool        inventoryValid = false;

    // Combat.
    float       combatRadius = 0.f, leashRadius = 0.f;
    std::string currentRule;         // the rule's user label
    std::vector<LocText> ruleWhyNot;

    // Session.
    int         deathsMap = 0, deathsSession = 0;

    // Read on request for the Debug / Skills tabs.
    std::vector<SkillInfo> skills;
    std::vector<BuffInfo>  selfBuffs;
    std::vector<BuffInfo>  leaderBuffs;

    // For the terrain height: the overlay projects with the matrix of its own frame.
    ProjectionData proj;
};

}  // namespace fb
