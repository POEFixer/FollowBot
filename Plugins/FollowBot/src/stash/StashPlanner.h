// What to deposit, in which order, into which tab. Pure.
#pragma once

#include "../world/World.h"
#include "StashSettings.h"

#include <string>
#include <vector>

namespace fb {

struct DepositItem {
    size_t       bagIndex = 0;   // index into the backpack item list
    int          x = 0, y = 0, w = 1, h = 1;
    ItemCategory category = ItemCategory::Other;
};

struct DepositGroup {
    std::string tab;              // "" = whatever tab is open
    std::vector<DepositItem> items;
};

struct DepositPlan {
    std::vector<DepositGroup> groups;
    int kept = 0;                 // matched a keep rule
    int protectedSkipped = 0;     // touched a protected cell
};

// Deposits the backpack items that touch no protected cell and match no keep rule (keepCategories, keepNames;
// quest items always stay: the game refuses them in a stash), grouped by target tab (RouteTabFor), largest
// first in a group. `categories[i]` is the category of items[i].
// Group order: the open tab ("" = whatever is selected when the panel opens) first, before a tab switch
// changes what "open" means; then the named tabs in the order of the routes, the default tab last. Tab names
// compare trimmed and case-insensitively.
DepositPlan PlanDeposit(const std::vector<BagItem>& items, const std::vector<ItemCategory>& categories,
                        const StashSettings& s);

// A routed (or default) tab the stash does not have.
struct MissingTab {
    std::string tab;
    int         items = 0;
};
// Before the first tab switch, with the names of the stash's tabs: the items of a tab that is
// not among them (trimmed, any case) join the open tab's group, which comes first
// (`useOpenTab`), or leave the plan: they stay in the backpack. Returns those tabs.
std::vector<MissingTab> ResolveMissingTabs(DepositPlan& plan, const std::vector<std::string>& tabNames, bool useOpenTab);

// Keep names trimmed and case-folded once (empty entries dropped).
std::vector<std::string> FoldKeepNames(const std::vector<std::string>& names);
// The item's base name, unique name (not the random name of a magic or rare item) or path
// contains one of the folded names.
bool MatchesKeepName(const BagItem& item, const std::vector<std::string>& foldedNames);
// The tab items of `c` go to: the first route of that category with a tab name, else defaultTab ("" = the
// open tab).
const std::string& RouteTabFor(ItemCategory c, const StashSettings& s);
inline int PlanItemCount(const DepositPlan& p) {
    int n = 0;
    for (const auto& g : p.groups) n += static_cast<int>(g.items.size());
    return n;
}

}  // namespace fb
