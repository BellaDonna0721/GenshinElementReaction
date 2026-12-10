#pragma once
#include <cstdint>
#include "ElementType.h"

// =====================================================================
//  元素反应规则表 —— 全部元素反应规则的单一真源
//
//  覆盖范围：增幅（蒸发/融化）、剧变（超载/感电/超导/扩散）、冻结、结晶，
//
//  这张表同时承载过去分散在 4 处的数据：
//    · 增幅倍率（原 get_amplifying_multiplier）
//    · 剧变反应基础伤害（原 get_transformative_coefficient）
//    · 反应伤害的元素（原 get_transformative_damage_element）
//    · 反应分类（原 DamageSystem 里的 is_transformative switch）
// =====================================================================

// 反应结算方式分类
enum class ReactionKind : uint8_t {
    None            = 0,  // 无反应
    Amplify         = 1,  // 增幅：蒸发/融化，只改写本次直伤倍率
    Transformative  = 2,  // 剧变：额外一段与直伤无关的伤害
    Freeze          = 3,  // 冻结：生成冻元素
    ElectroCharged  = 4,  // 感电：进入水雷共存态
    Crystallize     = 5,  // 结晶：产出护盾晶片
};

// 一条元素反应规则：触发元素(子弹) + 目标元素(目标身上已附着) → 反应结果
struct ReactionRule {
    ReactionType result         = ReactionType::None;   // 反应类型
    ReactionKind kind           = ReactionKind::None;   // 结算方式
    ElementType  damage_element = ElementType::None;    // 反应伤害元素（当前仅剧变反应会据此产生伤害；决定飘字颜色与抗性乘区）
    float        gauge_cost     = 1.0f;                 // 每 1 点触发元素消耗的目标量
    float        amplifier      = 1.0f;                 // 增幅倍率（仅 Amplify 有意义）
    float        base_damage    = 0.0f;                 // 剧变基础伤害（仅 Transformative 有意义）
};

// 剧变反应基础伤害：以"直伤 10/发、弱敌 50 HP"的手感标定。
// 原神系数比 超载 2.75 : 感电 2.0 : 超导 1.5 : 扩散 0.6 在项目里被整体压缩，
// 并对"本项目缺失的机制"做补偿：超导无减物抗、扩散无 AoE/传播 → 两者相对上调。
namespace TransformativeBase {
    constexpr float OVERLOAD        = 8.0f;
    constexpr float ELECTRO_CHARGED = 5.5f;   // 每次结算（1s 一跳）
    constexpr float SUPERCONDUCT    = 5.0f;
    constexpr float SWIRL           = 3.0f;
}

// 精通收益曲线：0~100%，EM=45 时 +50%。
// 用饱和曲线而非线性，避免 EM 从 2 堆到 52 时伤害放大 26 倍。
namespace MasteryCurve {
    constexpr float HALF_POINT = 45.0f;
}

// 元素反应系统的通用常量（过去散落在各处的魔法数字）
namespace ElementReactionConst {
    constexpr float EC_TICK_SECONDS      = 1.0f;    // 感电 DoT 间隔
    constexpr float EC_CONSUME_PER_TICK  = 0.4f;    // 每次 DoT 双方各扣量
    constexpr float FROZEN_BASE_DECAY    = 0.4f;    // 冻元素初始衰减速率
    constexpr float FROZEN_DECAY_STEP    = 0.1f;    // 冻结中每秒加速
    constexpr float FROZEN_DECAY_RELAX   = 0.2f;    // 解冻后每秒回落
    constexpr float FROZEN_GAUGE_SCALE   = 2.0f;    // 冻元素量 = 2 × 消耗量
    constexpr float MIN_GAUGE_EPS        = 0.001f;  // 判定"还能不能消耗"的最小量
}

// 按反应类型反查的静态信息（下标 = ReactionType 枚举值）
struct ReactionTypeInfo {
    ReactionKind kind;
    ElementType  damage_element;
    float        base_damage;
};

inline constexpr int REACTION_TYPE_COUNT = 14;  // None..Crystallize

inline constexpr ReactionTypeInfo kReactionTypeInfo[REACTION_TYPE_COUNT] = {
    /* None             */ {ReactionKind::None,           ElementType::None,    0.0f},
    /* Vaporize         */ {ReactionKind::Amplify,        ElementType::None,    0.0f},
    /* ReverseVaporize  */ {ReactionKind::Amplify,        ElementType::None,    0.0f},
    /* Melt             */ {ReactionKind::Amplify,        ElementType::None,    0.0f},
    /* ReverseMelt      */ {ReactionKind::Amplify,        ElementType::None,    0.0f},
    /* Overload         */ {ReactionKind::Transformative,      ElementType::Pyro,    TransformativeBase::OVERLOAD},
    /* ElectroCharged   */ {ReactionKind::Transformative,      ElementType::Electro, TransformativeBase::ELECTRO_CHARGED},
    /* Frozen           */ {ReactionKind::Freeze,         ElementType::None,    0.0f},
    /* Superconduct     */ {ReactionKind::Transformative,      ElementType::Cryo,    TransformativeBase::SUPERCONDUCT},
    /* SwirlPyro        */ {ReactionKind::Transformative,      ElementType::Pyro,    TransformativeBase::SWIRL},
    /* SwirlHydro       */ {ReactionKind::Transformative,      ElementType::Hydro,   TransformativeBase::SWIRL},
    /* SwirlElectro     */ {ReactionKind::Transformative,      ElementType::Electro, TransformativeBase::SWIRL},
    /* SwirlCryo        */ {ReactionKind::Transformative,      ElementType::Cryo,    TransformativeBase::SWIRL},
    /* Crystallize      */ {ReactionKind::Crystallize,    ElementType::None,    0.0f},
};

// 函数功能：查询反应类型是否为剧变反应（用于伤害飘字分类、剧变 ICD 分组）。
// 参数：rt — 反应类型
// 返回值：true = 剧变反应
inline bool is_transformative_reaction(ReactionType rt) {
    int idx = static_cast<int>(rt);
    if (idx <= 0 || idx >= REACTION_TYPE_COUNT) return false;
    return kReactionTypeInfo[idx].kind == ReactionKind::Transformative;
}

// 函数功能：计算剧变反应基础伤害（未乘抗性与反应增伤）。
// 参数：rt — 反应类型
// 参数：em — 触发方元素精通
// 返回值：基础伤害；非剧变反应返回 0
inline float transformative_base_damage(ReactionType rt, float em) {
    int idx = static_cast<int>(rt);
    if (idx <= 0 || idx >= REACTION_TYPE_COUNT) return 0.0f;
    const ReactionTypeInfo& info = kReactionTypeInfo[idx];
    if (info.kind != ReactionKind::Transformative) return 0.0f;
    float bonus = em / (em + MasteryCurve::HALF_POINT);
    return info.base_damage * (1.0f + bonus);
}

// 函数功能：查询反应伤害的元素（决定飘字颜色与抗性乘区）。
// 参数：rt — 反应类型
// 返回值：对应元素；非伤害反应（增幅/冻结/结晶）返回 ElementType::None
inline ElementType reaction_damage_element(ReactionType rt) {
    int idx = static_cast<int>(rt);
    if (idx <= 0 || idx >= REACTION_TYPE_COUNT) return ElementType::None;
    return kReactionTypeInfo[idx].damage_element;
}
