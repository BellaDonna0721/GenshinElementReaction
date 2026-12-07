#pragma once
#include "../utils/ElementType.h"
#include "../utils/ResistanceFormula.h"

// Resistance —— 敌人元素抗性组件（纯数据）：基础抗性 + 扩散减抗状态。
// 仅敌人挂载；玩家不挂（无组件时抗性乘区按 1.0 处理）。
// 数组下标统一使用 ElementType 枚举值（None=0 不使用）。
// 行为逻辑以自由函数提供（与 ElementICDStatus 的 icd_* 风格一致），组件本身不含方法。

// 抗性数值与扩散减抗参数（翠绿之影 4 件套：被扩散元素 -40%，持续 10s，不叠层只刷新）。
namespace ResistanceConfig {
    constexpr float DEFAULT_ELEMENT_RES  = 0.10f;  // 非自身元素默认抗性
    constexpr float OWN_ELEMENT_RES      = 0.70f;  // 自身元素抗性（本项目怪物统一按史莱姆模型）
    constexpr float SWIRL_SHRED_AMOUNT   = 0.40f;  // 扩散减抗量
    constexpr float SWIRL_SHRED_DURATION = 10.0f;  // 扩散减抗持续时间（秒）
}

struct Resistance {
    static constexpr int ELEMENT_COUNT = 7;  // ElementType 枚举项数（None + 六元素）

    float base[ELEMENT_COUNT]        = {};   // 基础抗性
    float shred[ELEMENT_COUNT]       = {};   // 当前减抗量（正数 = 降低抗性）
    float shred_timer[ELEMENT_COUNT] = {};   // 减抗剩余时间（秒）
};

// 抗性组件 API：只读写本组件自身数据，不触碰其他组件（每帧调度由 ElementReactionSystem 负责）。

// 函数功能：按敌人自身元素构造抗性组件（自身元素 70%，其余元素 10%）
// 参数：own — 敌人本体元素
// 返回值：初始化后的抗性组件
inline Resistance make_resistance_for_enemy(ElementType own) {
    Resistance r;
    for (int i = 0; i < Resistance::ELEMENT_COUNT; ++i) {
        r.base[i] = ResistanceConfig::DEFAULT_ELEMENT_RES;
    }
    int idx = static_cast<int>(own);
    if (idx > 0 && idx < Resistance::ELEMENT_COUNT) {
        r.base[idx] = ResistanceConfig::OWN_ELEMENT_RES;
    }
    return r;
}

// 函数功能：取某元素的实际抗性（基础抗性 - 当前减抗）
// 参数：r — 抗性组件
// 参数：e — 元素类型
// 返回值：实际抗性（可为负）
inline float resistance_effective(const Resistance& r, ElementType e) {
    int i = static_cast<int>(e);
    if (i <= 0 || i >= Resistance::ELEMENT_COUNT) return 0.0f;
    return r.base[i] - r.shred[i];
}

// 函数功能：挂上/刷新某元素的减抗（同元素不叠层，只刷新数值与时长）
// 参数：r — 抗性组件
// 参数：e — 元素类型
// 参数：amount — 减抗量（0.4 = 40%）
// 参数：duration — 持续时间（秒）
// 返回值：无
inline void resistance_apply_shred(Resistance& r, ElementType e, float amount, float duration) {
    int i = static_cast<int>(e);
    if (i <= 0 || i >= Resistance::ELEMENT_COUNT) return;
    r.shred[i]       = amount;
    r.shred_timer[i] = duration;
}

// 函数功能：推进所有减抗计时，到点清除减抗
// 参数：r — 抗性组件
// 参数：dt — 帧时间（秒）
// 返回值：无
inline void resistance_tick(Resistance& r, float dt) {
    for (int i = 1; i < Resistance::ELEMENT_COUNT; ++i) {
        if (r.shred_timer[i] <= 0.0f) continue;
        r.shred_timer[i] -= dt;
        if (r.shred_timer[i] <= 0.0f) {
            r.shred_timer[i] = 0.0f;
            r.shred[i]       = 0.0f;
        }
    }
}

// 函数功能：计算目标对某元素的抗性伤害乘区
// 参数：r — 目标抗性组件（可为 nullptr，表示无抗性）
// 参数：e — 伤害元素
// 返回值：抗性乘区倍率（无组件或 None 元素返回 1.0）
inline float compute_resistance_multiplier(const Resistance* r, ElementType e) {
    if (!r || e == ElementType::None) return 1.0f;
    return resistance_multiplier(resistance_effective(*r, e));
}
