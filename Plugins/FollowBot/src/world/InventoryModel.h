// InventoryModel.h - backpack occupancy, free-space search and item-panel
// detection over a plain inventory listing (design §5.1). Pure: no SDK.
//
// The WorldBuilder converts the host's listing (Inventory.GetAll) into InvListingEntry
// values; the backpack's items come from a reading of their own (InventoryScan.h).
#pragma once

#include "World.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fb {

inline constexpr int kBackpackInventoryId = 1;      // MainInventory1, 12 x 5
inline constexpr int kCursorInventoryId = 13;       // Cursor1: the item held on the cursor
inline constexpr int kFirstHostInventoryId = 10000;   // ids from here on: windows the host finds by themselves
inline constexpr int kGuildStashInventoryId = 10002;  // the open guild stash tab (host synthetic id)

struct InvListingEntry {
    int         id = 0;
    std::string name;            // host inventory name ("MainInventory1", "GuildStash1", ...)
    int         cols = 0, rows = 0;
    GridInfo    grid;            // grid.valid = on screen
    std::vector<BagItem> items;  // blank in the WorldBuilder's listing: only their number counts
};

// The game's own inventory panel. The backpack grid is inside it, and the stash,
// a vendor or the map device open it too.
enum class InventoryPanel : uint8_t { Unknown = 0, Closed, Open };

// What the game itself says is open. The host can list a grid of the player's as on
// screen that is not (an interface element that is no grid can hold a leftover pointer
// to that inventory), so such a grid counts only together with a panel that shows it.
struct GamePanels {
    InventoryPanel inventory = InventoryPanel::Unknown;
    bool           skillTree = false;   // the passive tree; shows the jewel sockets without the inventory panel
    std::vector<std::string> windows;   // other open windows of the game (IsPanelWindowName)
};

// The control name of a window of the game that takes the mouse, a child of the game UI
// root: the Atlas / world map, shops, exchanges, editors (read live 2026-12-23).
bool IsPanelWindowName(const std::string& controlName);

struct PanelState {
    bool     anyPanelOpen = false;   // any item grid of >= 40 cells, or a window, on screen
    std::vector<PanelGrid> open;     // which
    bool     backpackOpen = false;
    bool     stashOpen = false;      // a non-player storage grid on screen
    bool     guildOpen = false;
    int      openStashId = 0;
    int      stashItemCount = 0;
    GridInfo backpack;
    GridInfo stash;
};

// Can the inventory be a tab of the own stash? The host names every inventory a character
// always has (equipment, extra slots, skill sockets, benches); a tab gets only its number.
bool IsStorageName(const std::string& name);

PanelState DetectPanels(const std::vector<InvListingEntry>& listing, const GamePanels& panels = {});

using Occupancy = std::array<uint8_t, kBackpackCells>;

// Marks every cell the items cover (clamped into the 12 x 5 grid); returns the
// number of occupied cells.
int ComputeOccupancy(const std::vector<BagItem>& items, Occupancy& occ);

// First free w x h rectangle, column-major like the game fills (x outer, y inner).
bool FindFreeRect(const Occupancy& occ, int w, int h, int& outX, int& outY);
inline bool HasFreeRect(const Occupancy& occ, int w, int h) {
    int x = 0, y = 0;
    return FindFreeRect(occ, w, h, x, y);
}

// True when any cell of the item lies on a set bit of the 12 x 5 mask (y*12+x).
bool TouchesMask(const BagItem& item, uint64_t mask);

}  // namespace fb
