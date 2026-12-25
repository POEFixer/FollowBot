// SkillEngine.h - the skill / flask rule engine (design §5.10). Evaluated every
// tick by the Brain (step 6), interleaved with whatever task runs.
//
// TryCast walks the rules top-down: the first one whose conditions all hold
// (EvaluateRule in SkillConditions.h) is the one to fire. While the global cast gate
// or the actuator's action gate is closed it waits; no later rule takes its place.
// Returns true when a cast was sent or a hold goes on: while following, the Brain
// then skips steering this tick. Sets the WorldRequests the enabled rules need.
//
//  - The conditions are pure and tested; this class gathers the tick's facts, reads
//    the game's Targetable flag of nearby monsters (cached, a bounded number of reads
//    per tick) and sends the press.
//  - Taps and presses up to kBlockingPressMaxMs go out at once. Longer holds and
//    channels are tracked across ticks (the worker never sleeps through them): the
//    key is held, a channel re-aims at its target every tick and ends early when the
//    target is gone; the key is released when the time is up, the rule changes, a
//    task takes over, or input is released anywhere (gate hold, stop). They start
//    only while the bot follows (`current` is the Follow task) and always stand still.
#pragma once

#include "../brain/Task.h"
#include "SkillConditions.h"
#include "SkillSettings.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fb {

class SkillEngine {
public:
    SkillEngine();

    bool TryCast(BotContext& ctx, const Task* current);
    void Reset();

    // Per rule: the first failing condition, or its state, at the last evaluation.
    const std::vector<LocText>& WhyNot() const { return m_whyNot; }

    static CastClass ClassOf(RuleKind k) {
        switch (k) {
            case RuleKind::Attack:     return CastClass::Attack;
            case RuleKind::Movement:   return CastClass::Movement;
            case RuleKind::Flask:      return CastClass::Flask;
            case RuleKind::Self:
            case RuleKind::LeaderBuff:
            case RuleKind::Count:      break;
        }
        return CastClass::Self;
    }

private:
    // A press held across ticks (hold / channel).
    struct Hold {
        bool        active = false;
        size_t      rule = 0;
        int         key = 0;
        bool        channel = false;
        bool        needsCursor = false;
        AimKind     aim = AimKind::None;
        Vec2        aimScreen;
        Vec2        targetGrid;
        uint64_t    untilMs = 0;
        uint64_t    minUntilMs = 0;   // a channel is not cut short before this
        std::string label;
    };

    // Line of sight per target cell, valid for one tick (the origin is always
    // the character). Fixed open-addressing table: no allocation.
    struct LosCache {
        static constexpr size_t kSize = 512;
        struct Slot {
            uint64_t key = 0;
            uint32_t gen = 0;
            bool     clear = false;
        };
        std::array<Slot, kSize> slots{};
        uint32_t gen = 1;
        void NewTick() {
            if (++gen == 0) {
                slots.fill(Slot{});
                gen = 1;
            }
        }
        bool Find(uint64_t key, bool& clear) const;
        void Put(uint64_t key, bool clear);
    };

    struct TargetableEntry {
        int8_t   state = -1;    // 1 targetable, 0 not, -1 unknown
        uint64_t readMs = 0;
        uint64_t seenMs = 0;
    };

    void SetRequests(WorldRequests& req, const SkillSettings& sk) const;
    void BuildFrame(BotContext& ctx);
    void UpdateTargetable(BotContext& ctx);
    bool ContinueHold(BotContext& ctx, const Task* current, bool followPath);
    void ReleaseHold(BotContext& ctx, const char* why);   // `why`: a key
    bool Fire(BotContext& ctx, size_t index, const RuleTarget& target);
    bool LineOfSight(const Vec2& from, const Vec2& to);
    void SetWhy(size_t index, const LocText& text);

    std::vector<LocText>     m_whyNot;
    std::vector<uint64_t>    m_lastFireMs;   // per rule index
    uint64_t                 m_nextCastMs = 0;   // global cast gate

    // Per-tick frame (storage reused).
    MotionTracker            m_motion;
    CombatFacts              m_facts;
    TargetContext            m_tctx;
    std::vector<MonsterView> m_views;
    std::vector<uint8_t>     m_usable, m_aimable;
    std::vector<int8_t>      m_targetableState;
    LosCache                 m_los;
    const PathPlanner*       m_losPlanner = nullptr;

    // Targetable flags of monsters by entity id (per area).
    std::unordered_map<uint32_t, TargetableEntry> m_targetable;
    uint32_t                 m_targetableArea = 0;
    uint64_t                 m_lastPruneMs = 0;

    Hold                     m_hold;
};

}  // namespace fb
