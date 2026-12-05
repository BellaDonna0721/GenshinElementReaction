#pragma once
#include <cstdint>

// 元素领域共享类型：元素、反应、强度分级及其附着参数。

// 元素类型：None=0 + 六元素（枚举值同时用作 ICD 元素下标）
enum class ElementType : uint8_t {
    None    = 0,  // 无元素
    Pyro,         // 火元素
    Hydro,        // 水元素
    Electro,      // 雷元素
    Cryo,         // 冰元素
    Anemo,        // 风元素
    Geo,          // 岩元素
};

// 元素反应类型；枚举值即 pending_reaction_mask 的位下标，必须 < 16（掩码为 uint16_t）。
enum class ReactionType : uint8_t {
    None             = 0,  // 无反应
    Vaporize,              // 蒸发：水打火，增幅 ×2.0
    ReverseVaporize,       // 蒸发：火打水，增幅 ×1.5
    Melt,                  // 融化：火打冰，增幅 ×2.0
    ReverseMelt,           // 融化：冰打火，增幅 ×1.5
    Overload,              // 超载：火 + 雷，剧变伤害（系数 2.0）
    ElectroCharged,        // 感电：雷 + 水，共存并每 1s 各扣 0.4（系数 1.2）
    Frozen,                // 冻结：冰 + 水，生成冻元素并定身
    Superconduct,          // 超导：冰 + 雷，剧变伤害（系数 1.0）
    SwirlPyro,             // 火扩散：风消耗火附着（系数 1.2）
    SwirlHydro,            // 水扩散：风消耗水附着（系数 1.2）
    SwirlElectro,          // 雷扩散：风消耗雷附着（系数 1.2）
    SwirlCryo,             // 冰扩散：风消耗冰附着（系数 1.2）
    Crystallize,           // 结晶：岩消耗可附着元素，掉落护盾晶片
};

// 元素强度分级（影响附着量 GU 与持续时间）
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

// 函数功能：按强度等级返回附着参数（含 20% 即时折扣后的真实附着量与衰减速率）
// 参数：s — 元素强度等级
// 返回值：对应参数；未知等级返回全 0 结构
inline ElementStrengthParams get_element_strength_params(ElementStrength s) {
    ElementStrengthParams p = {};
    switch (s) {
        case ElementStrength::Weak:
            p.theoretical_gauge = 1.0f;  p.actual_gauge = 0.8f;
            p.duration = 9.5f;   p.decay_rate = p.actual_gauge / p.duration;
            return p;
        case ElementStrength::Medium:
            p.theoretical_gauge = 1.5f;  p.actual_gauge = 1.2f;
            p.duration = 10.75f; p.decay_rate = p.actual_gauge / p.duration;
            return p;
        case ElementStrength::Strong:
            p.theoretical_gauge = 2.0f;  p.actual_gauge = 1.6f;
            p.duration = 12.0f;  p.decay_rate = p.actual_gauge / p.duration;
            return p;
        case ElementStrength::ExtraStrong:
            p.theoretical_gauge = 4.0f;  p.actual_gauge = 3.2f;
            p.duration = 17.0f;  p.decay_rate = p.actual_gauge / p.duration;
            return p;
        default:
            return p;
    }
}
