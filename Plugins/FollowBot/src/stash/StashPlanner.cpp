#include "StashPlanner.h"

#include "../common/Strings.h"

#include <algorithm>

namespace fb {

namespace {

bool TouchesProtected(const BagItem& it, const StashSettings& s) {
    if (s.protectedCells == 0) return false;
    const int w = std::clamp(it.w, 1, kBackpackCols), h = std::clamp(it.h, 1, kBackpackRows);
    for (int y = it.y; y < it.y + h; ++y)
        for (int x = it.x; x < it.x + w; ++x)
            if (s.IsProtected(x, y)) return true;
    return false;
}

// Group key of a tab name: trimmed and case-folded ("Dump " and "dump" are one tab).
std::string TabKey(std::string_view tab) { return FoldCase(Trim(tab)); }

// Largest first; ties in the game's column-major order (x, then y).
void SortLargestFirst(std::vector<DepositItem>& items) {
    std::stable_sort(items.begin(), items.end(), [](const DepositItem& a, const DepositItem& b) {
        const int aa = a.w * a.h, bb = b.w * b.h;
        if (aa != bb) return aa > bb;
        if (a.x != b.x) return a.x < b.x;
        return a.y < b.y;
    });
}

}  // namespace

std::vector<std::string> FoldKeepNames(const std::vector<std::string>& names) {
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const auto& n : names) {
        std::string t = Trim(n);
        if (!t.empty()) out.push_back(FoldCase(t));
    }
    return out;
}

bool MatchesKeepName(const BagItem& it, const std::vector<std::string>& foldedNames) {
    if (foldedNames.empty()) return false;
    const std::string base = FoldCase(it.baseName);
    // An identified magic or rare item carries its random name there ("Rune Grip"): not a name
    // you listed. Rarity 0 with a name was not read, so the name counts.
    const bool randomName = it.rarity == 1 || it.rarity == 2;
    const std::string uniq = randomName ? std::string() : FoldCase(it.uniqueName);
    const std::string path = FoldCase(it.path);
    for (const auto& n : foldedNames) {
        if (n.empty()) continue;
        if (base.find(n) != std::string::npos || uniq.find(n) != std::string::npos || path.find(n) != std::string::npos)
            return true;
    }
    return false;
}

const std::string& RouteTabFor(ItemCategory c, const StashSettings& s) {
    for (const auto& r : s.routes)
        if (r.category == c && !Trim(r.tab).empty()) return r.tab;
    return s.defaultTab;
}

DepositPlan PlanDeposit(const std::vector<BagItem>& items, const std::vector<ItemCategory>& categories,
                        const StashSettings& s) {
    DepositPlan plan;
    const std::vector<std::string> keep = FoldKeepNames(s.keepNames);

    // Tab keys in group order (PlanDeposit in the header).
    std::vector<std::string> order;
    order.push_back(std::string());
    auto addOrder = [&order](const std::string& tab) {
        const std::string key = TabKey(tab);
        if (key.empty()) return;
        if (std::find(order.begin(), order.end(), key) == order.end()) order.push_back(key);
    };
    for (const auto& r : s.routes) addOrder(r.tab);
    addOrder(s.defaultTab);

    std::vector<DepositGroup> groups(order.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const BagItem& it = items[i];
        const ItemCategory cat = i < categories.size() ? categories[i] : ItemCategory::Other;
        if (TouchesProtected(it, s)) {
            ++plan.protectedSkipped;
            continue;
        }
        // A refused click on a quest item would also count toward "tab full".
        if (cat == ItemCategory::Quest || s.Keeps(cat) || MatchesKeepName(it, keep)) {
            ++plan.kept;
            continue;
        }
        const std::string& tab = RouteTabFor(cat, s);
        const std::string key = TabKey(tab);
        size_t g = 0;
        for (size_t k = 0; k < order.size(); ++k)
            if (order[k] == key) { g = k; break; }
        if (groups[g].items.empty() && !key.empty()) groups[g].tab = Trim(tab);
        DepositItem d;
        d.bagIndex = i;
        d.x = it.x;
        d.y = it.y;
        d.w = std::max(1, it.w);
        d.h = std::max(1, it.h);
        d.category = cat;
        groups[g].items.push_back(d);
    }

    for (auto& g : groups) {
        if (g.items.empty()) continue;
        SortLargestFirst(g.items);
        plan.groups.push_back(std::move(g));
    }
    return plan;
}

std::vector<MissingTab> ResolveMissingTabs(DepositPlan& plan, const std::vector<std::string>& tabNames, bool useOpenTab) {
    std::vector<std::string> have;
    have.reserve(tabNames.size());
    for (const auto& n : tabNames) have.push_back(TabKey(n));

    std::vector<MissingTab> missing;
    DepositGroup open;
    std::vector<DepositGroup> named;
    for (auto& g : plan.groups) {
        const std::string key = TabKey(g.tab);
        if (!key.empty() && std::find(have.begin(), have.end(), key) != have.end()) {
            named.push_back(std::move(g));
            continue;
        }
        if (!key.empty()) {
            missing.push_back({g.tab, static_cast<int>(g.items.size())});
            if (!useOpenTab) continue;
        }
        open.items.insert(open.items.end(), g.items.begin(), g.items.end());
    }
    plan.groups.clear();
    if (!open.items.empty()) {
        SortLargestFirst(open.items);
        plan.groups.push_back(std::move(open));
    }
    for (auto& g : named) plan.groups.push_back(std::move(g));
    return missing;
}

}  // namespace fb
