#pragma once
#include <cstdint>

// =====================================================================
//  元素领域的共享类型定义
// =====================================================================

// 元素类型（六元素 + 空）
enum class ElementType : uint8_t {
    None    = 0,  // 无元素
    Pyro,         // 火元素
    Hydro,        // 水元素
    Electro,      // 雷元素
    Cryo,         // 冰元素
    Anemo,        // 风元素
    Geo,          // 岩元素
};

// 元素反应类型
// 注意：枚举值 = 位掩码 index，取值范围 0~31（放进 RenderCommand 的 32 位反应掩码）
//   将来扩反应继续 17、18… 超过 uint32 时，需同步把
//   ReactionEventQueue 的折叠掩码与 RenderCommand 的 reaction_mask 字段继续扩宽，
//   并同步 web/types.ts 的掩码拼装。
enum class ReactionType : uint8_t {
    None             = 0,  // 无反应
    Vaporize,              // 蒸发：水 + 火  → 水打火，倍率 ×1.5
    ReverseVaporize,       // 蒸发：火 + 水  → 火打水，倍率 ×2.0
    Melt,                  // 融化：火 + 冰  → 火打冰，倍率 ×2.0
    ReverseMelt,           // 融化：冰 + 火  → 冰打火，倍率 ×1.5
    Overload,              // 超载：火 + 雷  → 范围爆炸伤害 + 击飞
    ElectroCharged,        // 感电：雷 + 水  → 共存态 + 每 1s 各扣 0.4 DoT
    Frozen,                // 冻结：冰 + 水  → 控制静止
    Superconduct,          // 超导：冰 + 雷  → 减物抗 + 范围冰伤
    SwirlPyro,             // 火扩散：风 + 火 → 扩散火范围伤害
    SwirlHydro,            // 水扩散：风 + 水 → 扩散水范围伤害
    SwirlElectro,          // 雷扩散：风 + 雷 → 扩散雷范围伤害
    SwirlCryo,             // 冰扩散：风 + 冰 → 扩散冰范围伤害
    CrystallizePyro,       // 火结晶：岩 + 火 → 生成火元素护盾晶片
    CrystallizeHydro,      // 水结晶：岩 + 水 → 生成水元素护盾晶片
    CrystallizeElectro,    // 雷结晶：岩 + 雷 → 生成雷元素护盾晶片
    CrystallizeCryo,       // 冰结晶：岩 + 冰 → 生成冰元素护盾晶片
};

// ==================== 元素强度分级 ====================
enum class ElementStrength : uint8_t {
    Weak          = 0,   // 1   理论 GU → 0.8 实际 → 9.5s
    Medium        = 1,   // 1.5 理论 GU → 1.2 实际 → 10.75s
    Strong        = 2,   // 2   理论 GU → 1.6 实际 → 12s
    ExtraStrong   = 3,   // 4   理论 GU → 3.2 实际 → 17s
};

// 元素强度参数（包含 20% 附着瞬间折扣）
struct ElementStrengthParams {
    float theoretical_gauge;   // 理论 GU
    float actual_gauge;        // 真实初始附着量 = theoretical × 0.8
    float duration;            // 持续时间（秒，按原神非线性拟合值）
    float decay_rate;          // 每秒衰减速率 = actual_gauge / duration
};

// 函数功能：按任意理论元素量生成常规附着参数（含 20% 附着税与时长模型）。
// 参数：theoretical_gauge — 未扣附着税的理论元素量（GU）
// 返回值：实际初始量、持续时间与衰减速率；非正数返回空参数
inline ElementStrengthParams get_params_by_gauge(float theoretical_gauge) {
    ElementStrengthParams p = {};
    if (theoretical_gauge <= 0.0f) return p;
    p.theoretical_gauge = theoretical_gauge;
    p.actual_gauge      = theoretical_gauge * 0.8f;
    p.duration          = 7.0f + 2.5f * theoretical_gauge;
    p.decay_rate        = p.actual_gauge / p.duration;
    return p;
}

// 函数功能：根据强度等级查参数。
// 参数：s — 元素强度档位
// 返回值：对应的附着参数；非法档位返回空参数
inline ElementStrengthParams get_element_strength_params(ElementStrength s) {
    switch (s) {
        case ElementStrength::Weak:        return get_params_by_gauge(1.0f);
        case ElementStrength::Medium:      return get_params_by_gauge(1.5f);
        case ElementStrength::Strong:      return get_params_by_gauge(2.0f);
        case ElementStrength::ExtraStrong: return get_params_by_gauge(4.0f);
        default:                           return {};
    }
}
