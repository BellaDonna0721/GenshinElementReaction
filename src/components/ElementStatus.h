#pragma once
#include <cstdint>
#include <algorithm>
#include "../utils/ElementType.h"
#include "../utils/ElementReactionRules.h"

// =====================================================================
//  ElementStatus —— "元素附着光环"组件（只关心目标身上挂了什么元素）
//
//  单一职责：
//    · 双槽附着元素（水雷共存用）的 gauge / 衰减速率数据
//    · 冻元素状态（FrozenState）
//    · 感电共存的 DoT 计时
//
//  不再承载的职责：
//    · ICD 命中冷却 → ElementICDStatus.h
//    · 剧变反应伤害冷却 → TransformativeReactionICDStatus.h
//    · 本帧命中输入 → 系统直接读 HitEventQueue，用局部变量承载
//    · 反应脉冲 → ReactionEventQueue（单例组件）
//
//  嵌套子结构：AttachedSlot / FrozenState 是 ElementStatus 的成员类型，
//  不是独立组件，统一通过 ElementStatus::AttachedSlot 作用域访问。
// =====================================================================

struct ElementStatus {
    // =================================================================
    //  子结构：单个附着元素槽
    //
    //  gauge 是唯一权威值：剩余时长由 gauge / decay_rate 派生，不再单独存
    //  duration（过去两份状态同时递减，容易漂移）。
    // =================================================================
    struct AttachedSlot {
        ElementType type          = ElementType::None;
        float       gauge         = 0.0f;   // 当前量（随时间衰减）
        float       initial_gauge = 0.0f;   // 附着瞬间的初始量（仅渲染用：量条比例 = gauge/initial_gauge）
        float       decay_rate    = 0.0842f;// 每秒衰减速率（首次附着时定下，同元素刷新不改变）

        bool is_valid() const { return type != ElementType::None && gauge > 0.0f; }

        void clear() {
            type          = ElementType::None;
            gauge         = 0.0f;
            initial_gauge = 0.0f;
        }
    };

    // =================================================================
    //  子结构：冻结状态（冻元素）
    //
    //  水冰 1:1 反应生成冻元素，冻元素表现为冰附着但有独立的动态衰减规则：
    //    · 冻结中：初始 0.4/s，每秒 +0.1（递增衰减）
    //    · 解除后：每秒 -0.2 回归 0.4（为下一次冻结的初始速率做准备）
    //  冻元素可被扩散/融化/超导消耗，归零后解除冻结。
    //  藏元素：冻结时未消耗完的水/冰放入 attached_slots 共存。
    // =================================================================
    struct FrozenState {
        float gauge         = 0.0f;   // 冻元素量
        float initial_gauge = 0.0f;   // 本次冻结周期的最大冻元素量（仅渲染用：量条基线）
        float decay_rate    = ElementReactionConst::FROZEN_BASE_DECAY;  // 当前衰减速率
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

    // =============== 查询工具 ===============
    // 至少一个槽位有元素 → 视为 active（敌人身上有 aura 环）
    bool is_active() const { return attached_slots[0].is_valid() || attached_slots[1].is_valid(); }

    int attached_count() const {
        return (attached_slots[0].is_valid() ? 1 : 0) + (attached_slots[1].is_valid() ? 1 : 0);
    }

    // 返回指向对应元素槽的指针，找不到返回 nullptr。
    // const/non-const 双版本：实现放在 const 版，non-const 版通过 const_cast 复用，
    // 从类型系统上保证只读查询路径不会意外修改成员数据（Effective C++ 惯用法）。
    const AttachedSlot* find_slot(ElementType t) const {
        if (attached_slots[0].type == t && attached_slots[0].is_valid()) return &attached_slots[0];
        if (attached_slots[1].type == t && attached_slots[1].is_valid()) return &attached_slots[1];
        return nullptr;
    }
    AttachedSlot* find_slot(ElementType t) {
        return const_cast<AttachedSlot*>(static_cast<const ElementStatus*>(this)->find_slot(t));
    }

    // 返回第一个空槽（或 nullptr 表示两槽都满）
    AttachedSlot* find_empty_slot() {
        if (!attached_slots[0].is_valid()) return &attached_slots[0];
        if (!attached_slots[1].is_valid()) return &attached_slots[1];
        return nullptr;
    }
};

// 函数功能：按给定元素量参数附着到第一个空槽（两槽都满时覆盖第一槽）。
// 参数：s — 目标的光环组件
// 参数：type — 要附着的元素
// 参数：p — 本次附着的初始量与衰减参数
// 返回值：无
inline void attach_element_with_params(ElementStatus& s, ElementType type,
                                       const ElementStrengthParams& p) {
    ElementStatus::AttachedSlot* target = s.find_empty_slot();
    if (!target) target = &s.attached_slots[0];  // 兜底：共存最多 Hydro+Electro=2 种，理论上到不了
    target->type          = type;
    target->gauge         = p.actual_gauge;
    target->initial_gauge = p.actual_gauge;   // 初始基准：量条比例 = gauge/initial_gauge
    target->decay_rate    = p.decay_rate;
}

// 函数功能：按强度档位附着元素。
// 参数：s — 目标的光环组件
// 参数：type — 要附着的元素
// 参数：strength — 附着强度档位
// 返回值：无
inline void attach_element(ElementStatus& s, ElementType type, ElementStrength strength) {
    attach_element_with_params(s, type, get_element_strength_params(strength));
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
