// Which ItemCategory an item is, by its metadata path and rarity: locale-independent, never by displayed
// text. Pure. The one ordered path table is in LootCategories.cpp; a patch that moves items needs an edit
// there (tests/test_loot.cpp pins it on real ids).
#pragma once

#include "../world/World.h"

#include <cstddef>
#include <string_view>

namespace fb {

// Category of an item from its "Metadata/Items/..." path; rarity 0..3 (-1 unknown).
// Matching is ASCII case-insensitive on the path without its "@n" suffix; rarity 3 turns any class that can
// be unique into Uniques.
ItemCategory ClassifyItem(std::string_view path, int rarity);

inline bool IsEquipmentCategory(ItemCategory c) {
    return c == ItemCategory::Weapons || c == ItemCategory::Armour || c == ItemCategory::Accessories;
}

bool IsQuestItemPath(std::string_view path);

// Categories whose items carry a rarity: a minimum rarity applies to them only.
inline bool CategoryUsesRarity(ItemCategory c) {
    return IsEquipmentCategory(c) || c == ItemCategory::Jewels || c == ItemCategory::Flasks ||
           c == ItemCategory::Waystones || c == ItemCategory::Tablets;
}

// Gold piles go to the gold counter, never into the backpack.
inline bool NeedsBackpackSpace(ItemCategory c) { return c != ItemCategory::Gold; }

// Categories the host price service can value by base name (stackable loot);
// equipment, jewels, flasks, waystones and tablets are priced only as uniques
// (the price list files a base name under its most expensive unique).
inline bool PricedByBaseName(ItemCategory c) {
    return c == ItemCategory::Currency || c == ItemCategory::Omens || c == ItemCategory::Runes ||
           c == ItemCategory::Fragments || c == ItemCategory::Gems || c == ItemCategory::Other;
}

// One row of the classification table (exposed for the tests).
struct ItemPathRule {
    const char*  prefix;     // path prefix (ASCII, case-insensitive)
    const char*  contains;   // nullptr, or a text that must follow the prefix
    ItemCategory category;
};

const ItemPathRule* ItemPathRules(size_t& count);

// The order the settings tab lists the categories in (every category once).
const ItemCategory* LootCategoryDisplayOrder(size_t& count);

const char* LootCategoryHint(ItemCategory c);   // tooltip key (lang/en.json): what the category holds

}  // namespace fb
