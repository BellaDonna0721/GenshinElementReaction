#pragma once
#include <cstdint>
#include <algorithm>
#include "../utils/ElementType.h"

// ElementStatus —— 元素附着状态：双槽附着元素、冻元素、待处理命中与反应脉冲掩码。
// 只关心"身上挂了什么"；命中冷却（ICD）在 ElementICDStatus，两者正交。

struct ElementStatus {
    // 单个附着元素槽（双槽共存时各占一槽）
    struct AttachedSlot {
        ElementType type          = ElementType::None;
        float       gauge         = 0.0f;   // 当前量（随时间衰减）
        float       initial_gauge = 0.0f;   // 附着瞬间的初始量（用于量条比例：gauge/initial_gauge = 0~100%）
        float       duration      = 0.0f;
        float       decay_rate    = 0.2f;

        bool is_valid() const { return type != ElementType::None && gauge > 0.0f && duration > 0.0f; }

        void clear() {
            type          = ElementType::None;
            gauge         = 0.0f;
            initial_gauge = 0.0f;
            duration      = 0.0f;
        }
    };

    // 冻结状态：水冰 1:1 生成冻元素（表现为冰附着，但有独立动态衰减）。
    // 冻结中初始 0.4/s 且每秒 +0.1；解冻后每秒 -0.2 回归 0.4。
    // 冻元素可被扩散/融化/超导/结晶消耗，归零即解冻；藏元素放入 attached_slots 共存。
    struct FrozenState {
        float gauge         = 0.0f;   // 冻元素量
        float initial_gauge = 0.0f;   // 本次冻结周期的最大冻元素量（量条基线：gauge/initial_gauge）
        float decay_rate    = 0.4f;   // 当前衰减速率（冻结中递增，解除后递减回 0.4）
        float decay_timer   = 0.0f;   // 衰减速率调整计时（每满 1s 调整一次）
        bool  is_frozen     = false;  // 是否正处于冻结状态
        bool  can_freeze    = true;   // 是否可被冻结（来自 EnemyPreset.can_be_frozen）

        void clear() {
            gauge         = 0.0f;
            initial_gauge = 0.0f;
            is_frozen     = false;
            // decay_rate 不重置：解除后按 -0.2/s 逐步回归 0.4
        }
    };

    // —— 附着元素（双槽，最多两种共存；水雷相遇即进入该态）——
    AttachedSlot attached_slots[2];

    // —— 冻结状态（冻元素 + 动态衰减；藏元素复用 attached_slots）——
    FrozenState frozen;

    // 水雷共存专用：距离下一次感电 DoT 扣 0.4/0.4 的剩余秒数
    // 只有同时存在 Hydro + Electro 时才 >0；其他情况自动为 0
    float electrocharged_cooldown = 0.0f;

    // —— 待处理命中元素（ElementReactionSystem 写，本帧统一处理）——
    ElementType     pending_element  = ElementType::None;
    ElementStrength pending_strength = ElementStrength::Weak;
    float           pending_base_damage = 0.0f;  // 触发攻击的基础伤害（增幅反应倍率计算用，ElementReactionSystem 写入）

    // 反应脉冲位掩码（OutputSystem 每帧消费一次）：位下标 = ReactionType 枚举值，
    // 同帧多反应 OR 叠加；当前最大 bit 13（Crystallize），故 uint16 足够。
    uint16_t pending_reaction_mask = 0;

    // 查询工具
    // 至少一个槽位有元素 → 视为 active（敌人身上有 aura 环）
    bool is_active() const { return attached_slots[0].is_valid() || attached_slots[1].is_valid(); }

    bool has_pending() const { return pending_element != ElementType::None; }

    int attached_count() const {
        return (attached_slots[0].is_valid() ? 1 : 0) + (attached_slots[1].is_valid() ? 1 : 0);
    }

    // 返回指向 slot 的指针（方便外部读写），找不到返回 nullptr
    AttachedSlot* find_slot(ElementType t) {
        if (attached_slots[0].type == t && attached_slots[0].is_valid()) return &attached_slots[0];
        if (attached_slots[1].type == t && attached_slots[1].is_valid()) return &attached_slots[1];
        return nullptr;
    }
    const AttachedSlot* find_slot(ElementType t) const {
        return const_cast<ElementStatus*>(this)->find_slot(t);
    }

    // 返回第一个空槽（或 nullptr 表示两槽都满）
    AttachedSlot* find_empty_slot() {
        if (!attached_slots[0].is_valid()) return &attached_slots[0];
        if (!attached_slots[1].is_valid()) return &attached_slots[1];
        return nullptr;
    }

    // 写工具
    void clear_pending() {
        pending_element       = ElementType::None;
        pending_strength      = ElementStrength::Weak;
        pending_base_damage   = 0.0f;
    }

    // 标记一个反应发生过（OR 进位掩码；同反应重复标记不叠加）
    void mark_reaction(ReactionType rt) {
        int idx = static_cast<int>(rt);
        if (idx > 0 && idx < 16) pending_reaction_mask |= static_cast<uint16_t>(1u << idx);
    }

    // 消费所有本帧标记过的反应脉冲（返回位掩码 + 清零），供 OutputSystem 渲染飘字
    uint16_t consume_reactions() {
        uint16_t m = pending_reaction_mask;
        pending_reaction_mask = 0;
        return m;
    }
};

// 函数功能：把元素写入空槽（无空槽时覆盖 attached_slots[0]）
// 参数：s — 目标组件
// 参数：type — 附着元素
// 参数：strength — 强度档
// 返回值：无
inline void attach_element(ElementStatus& s, ElementType type, ElementStrength strength) {
    ElementStrengthParams p = get_element_strength_params(strength);
    ElementStatus::AttachedSlot* target = s.find_empty_slot();
    if (!target) target = &s.attached_slots[0];  // 兜底：没有空槽就覆盖第一个（一般不会发生，共存最多 Hydro+Electro=2 种）
    target->type          = type;
    target->gauge         = p.actual_gauge;
    target->initial_gauge = p.actual_gauge;   // 初始基准：量条比例 = gauge/initial_gauge
    target->duration      = p.duration;
    target->decay_rate    = p.decay_rate;
}

// 判断元素是否可以作为"附着状态"留在目标身上
//   可附着：Pyro / Hydro / Electro / Cryo
//   不可附着（只能做后手触发元素）：Anemo / Geo
inline bool is_attachable_element(ElementType type) {
    return type == ElementType::Pyro    ||
           type == ElementType::Hydro   ||
           type == ElementType::Electro ||
           type == ElementType::Cryo;
}
