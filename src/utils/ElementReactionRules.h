#pragma once
#include <cstdint>
#include "ElementType.h"

// =====================================================================
//  元素反应规则表 —— 全部元素反应规则的单一真源
//
//  覆盖范围：增幅（蒸发/融化）、剧变（超载/感电/超导/扩散）、冻结、结晶。
//
//  kReactionRules 一张表承担两种查询，不再保留第二份"类型级"表：
//    · 正向：(trigger, target) 元素组合 → 规则（触发元素 + 目标元素 → 反应结果）
//    · 反向：ReactionType → 类型级属性（结算方式、伤害元素、剧变基础伤害）
//
//  注意反向查是 1:N（超载/感电/冻结/超导各 2 条），所以表尾用
//  static_assert 强制"同一 ReactionType 的多条规则，除 trigger/target 外完全一致"，
//  否则按类型反查的结果会静默取决于数组顺序（见 reaction_table_consistent）。
// =====================================================================

// 反应结算方式分类（类型级属性：一个 ReactionType 只有唯一取值）
enum class ReactionKind : uint8_t {
    None            = 0,  // 无反应
    Amplify         = 1,  // 增幅：蒸发/融化，只改写本次直伤倍率
    Transformative  = 2,  // 剧变：额外一段与直伤无关的伤害（感电 DoT 也按剧变结算）
    Freeze          = 3,  // 冻结：生成冻元素
    Crystallize     = 4,  // 结晶：产出护盾晶片
};

// 一条元素反应规则：触发元素(子弹) + 目标元素(目标身上已附着) → 反应结果
struct ReactionRule {
    ElementType  trigger        = ElementType::None;   // 后手触发元素（子弹元素 / 扩散风）
    ElementType  target         = ElementType::None;   // 被消耗的目标附着元素
    ReactionType result         = ReactionType::None;  // 反应类型
    ReactionKind kind           = ReactionKind::None;  // 结算方式
    ElementType  transformative_damage_element = ElementType::None;  // 剧变反应伤害元素（None = 非剧变，无反应伤害）
    float        gauge_cost     = 1.0f;                // 每 1 点触发元素消耗的目标量
    float        amplifier      = 1.0f;                // 增幅倍率（仅 Amplify 有意义）
    float        transformative_base_damage = 0.0f;    // 剧变基础伤害（仅 Transformative 有意义）
};

// 剧变反应基础伤害：以"直伤 10/发、弱敌 50 HP"的手感标定。
// 原神系数比 超载 2.75 : 感电 2.0 : 超导 1.5 : 扩散 0.6 在项目里被整体压缩，
// 并对"本项目缺失的机制"做补偿：超导暂无减物抗，因此基础伤害相对上调。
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

// 感电传导：水雷共存的目标每次 DoT 结算成功后，向半径内的其他水附着敌人广播一次伤害。
// 原作传导半径约 13m；本项目 1m ≈ 36px 且范围整体压缩（扩散传播 72px = 2m），故取 130px。
// 2D 俯视没有垂直轴，原作的圆柱高度（3m）不参与判定，只做平面圆判定。
namespace ElectroChargedConst {
    constexpr float PROPAGATE_RADIUS = 130.0f;  // 传导判定半径（像素），另加目标自身半径
}

inline constexpr int REACTION_TYPE_COUNT = 17;  // None..CrystallizeCryo

// 反应掩码位宽：ReactionType 的枚举值就是渲染命令里的位下标，超出即被静默丢弃
static_assert(REACTION_TYPE_COUNT <= 32,
              "ReactionType 超出 RenderCommand 的 32 位反应掩码，需同步扩宽掩码字段");

// =====================================================================
//  规则数据：一行 = 一对 (trigger, target) 元素组合
//  配置真源
//  列顺序：trigger, target, result, kind, transformative_damage_element, gauge_cost, amplifier, transformative_base_damage
// =====================================================================
inline constexpr ReactionRule kReactionRules[] = {
    // —— 增幅：蒸发 / 融化（克制方向 ×2.0，被克方向 ×1.5）——
    {ElementType::Hydro, ElementType::Pyro,  ReactionType::Vaporize,        
        ReactionKind::Amplify, ElementType::None, 2.0f, 2.0f, 0.0f},

    {ElementType::Pyro,  ElementType::Hydro, ReactionType::ReverseVaporize, 
        ReactionKind::Amplify, ElementType::None, 0.5f, 1.5f, 0.0f},

    {ElementType::Pyro,  ElementType::Cryo,  ReactionType::Melt,            
        ReactionKind::Amplify, ElementType::None, 2.0f, 2.0f, 0.0f},

    {ElementType::Cryo,  ElementType::Pyro,  ReactionType::ReverseMelt,     
        ReactionKind::Amplify, ElementType::None, 0.5f, 1.5f, 0.0f},


    // —— 剧变：超载（对等 1:1，火伤）——
    {ElementType::Pyro,    ElementType::Electro, ReactionType::Overload, 
        ReactionKind::Transformative, ElementType::Pyro, 1.0f, 1.0f, TransformativeBase::OVERLOAD},

    {ElementType::Electro, ElementType::Pyro,    ReactionType::Overload, 
        ReactionKind::Transformative, ElementType::Pyro, 1.0f, 1.0f, TransformativeBase::OVERLOAD},

    // —— 感电（水↔雷）：进入共存态，不立即扣量；新元素写入第二槽，
    //    实际消耗由每秒一次的 DoT 统一处理（各扣 0.4），伤害按剧变结算 ——
    {ElementType::Electro, ElementType::Hydro,   ReactionType::ElectroCharged, 
        ReactionKind::Transformative, ElementType::Electro, 1.0f, 1.0f, TransformativeBase::ELECTRO_CHARGED},
    {ElementType::Hydro,   ElementType::Electro, ReactionType::ElectroCharged, 
        ReactionKind::Transformative, ElementType::Electro, 1.0f, 1.0f, TransformativeBase::ELECTRO_CHARGED},

    // —— 冻结（1:1 消耗，生成 2 × 消耗量的冻元素）——
    {ElementType::Cryo,  ElementType::Hydro, ReactionType::Frozen, 
        ReactionKind::Freeze, ElementType::None, 1.0f, 1.0f, 0.0f},

    {ElementType::Hydro, ElementType::Cryo,  ReactionType::Frozen, 
        ReactionKind::Freeze, ElementType::None, 1.0f, 1.0f, 0.0f},

    // —— 剧变：超导（对等 1:1，冰伤）——
    {ElementType::Cryo,    ElementType::Electro, ReactionType::Superconduct, 
        ReactionKind::Transformative, ElementType::Cryo, 1.0f, 1.0f, TransformativeBase::SUPERCONDUCT},

    {ElementType::Electro, ElementType::Cryo,    ReactionType::Superconduct, 
        ReactionKind::Transformative, ElementType::Cryo, 1.0f, 1.0f, TransformativeBase::SUPERCONDUCT},

    // —— 扩散（风 × 4）：消耗比 2:1（1 点风消耗 0.5 点目标），风量决定能否链式双扩散 ——
    {ElementType::Anemo, ElementType::Pyro,    ReactionType::SwirlPyro,    
        ReactionKind::Transformative, ElementType::Pyro,    0.5f, 1.0f, TransformativeBase::SWIRL},

    {ElementType::Anemo, ElementType::Hydro,   ReactionType::SwirlHydro,   
        ReactionKind::Transformative, ElementType::Hydro,   0.5f, 1.0f, TransformativeBase::SWIRL},

    {ElementType::Anemo, ElementType::Electro, ReactionType::SwirlElectro, 
        ReactionKind::Transformative, ElementType::Electro, 0.5f, 1.0f, TransformativeBase::SWIRL},

    {ElementType::Anemo, ElementType::Cryo,    ReactionType::SwirlCryo,    
        ReactionKind::Transformative, ElementType::Cryo,    0.5f, 1.0f, TransformativeBase::SWIRL},

    // —— 结晶（岩 × 4）：单向，产出对应元素的护盾晶片（晶片元素取自被消耗的附着槽）——
    {ElementType::Geo, ElementType::Pyro,    ReactionType::CrystallizePyro,    
        ReactionKind::Crystallize, ElementType::None, 0.5f, 1.0f, 0.0f},

    {ElementType::Geo, ElementType::Hydro,   ReactionType::CrystallizeHydro,   
        ReactionKind::Crystallize, ElementType::None, 0.5f, 1.0f, 0.0f},

    {ElementType::Geo, ElementType::Electro, ReactionType::CrystallizeElectro, 
        ReactionKind::Crystallize, ElementType::None, 0.5f, 1.0f, 0.0f},

    {ElementType::Geo, ElementType::Cryo,    ReactionType::CrystallizeCryo,    
        ReactionKind::Crystallize, ElementType::None, 0.5f, 1.0f, 0.0f},
};

inline constexpr int REACTION_RULE_COUNT =
    static_cast<int>(sizeof(kReactionRules) / sizeof(kReactionRules[0]));

// =====================================================================
//  表结构约束（编译期兜底，避免"一条数据改错 → 运行期静默取错值"）
// =====================================================================

// 函数功能：校验同一 ReactionType 的多条规则除 trigger/target 外完全一致（反查 1:N 的前提）。
// 返回值：true = 表满足反查唯一性
constexpr bool reaction_table_consistent() {
    for (int i = 0; i < REACTION_RULE_COUNT; ++i) {
        for (int j = 0; j < i; ++j) {
            const ReactionRule& a = kReactionRules[i];
            const ReactionRule& b = kReactionRules[j];
            if (a.result != b.result) continue;
            if (a.kind != b.kind || a.transformative_damage_element != b.transformative_damage_element ||
                a.transformative_base_damage != b.transformative_base_damage || a.gauge_cost != b.gauge_cost ||
                a.amplifier != b.amplifier) {
                return false;
            }
        }
    }
    return true;
}
static_assert(reaction_table_consistent(),
              "同一 ReactionType 的多条规则必须共享 kind/transformative_damage_element/transformative_base_damage/"
              "gauge_cost/amplifier，否则按 ReactionType 反查有歧义");

// 函数功能：按反应类型反查规则（类型级属性）。
// 参数：rt — 反应类型
// 返回值：该类型的代表规则；None 或未出现在表中的类型返回 nullptr
inline const ReactionRule* reaction_rule_of(ReactionType rt) {
    if (rt == ReactionType::None) return nullptr;
    // 同一类型可能有多条规则（对称反应双向），任取一条即可：
    // 类型级字段的一致性由 reaction_table_consistent 在编译期保证。
    for (const ReactionRule& rule : kReactionRules) {
        if (rule.result == rt) return &rule;
    }
    return nullptr;
}

// 函数功能：查询反应类型是否为剧变反应（用于伤害飘字分类、剧变 ICD 分组）。
// 参数：rt — 反应类型
// 返回值：true = 剧变反应
inline bool is_transformative_reaction(ReactionType rt) {
    const ReactionRule* rule = reaction_rule_of(rt);
    return rule && rule->kind == ReactionKind::Transformative;
}

// 函数功能：计算剧变反应基础伤害（未乘抗性）。
// 参数：rt — 反应类型
// 参数：em — 触发方元素精通
// 返回值：基础伤害；非剧变反应返回 0
inline float transformative_base_damage(ReactionType rt, float em) {
    const ReactionRule* rule = reaction_rule_of(rt);
    if (!rule || rule->kind != ReactionKind::Transformative) return 0.0f;
    const float bonus = em / (em + MasteryCurve::HALF_POINT);
    return rule->transformative_base_damage * (1.0f + bonus);
}

// 函数功能：查询剧变反应伤害的元素（决定飘字颜色与抗性乘区）。
// 参数：rt — 反应类型
// 返回值：对应元素；非剧变反应（增幅/冻结/结晶）返回 ElementType::None
inline ElementType transformative_damage_element(ReactionType rt) {
    const ReactionRule* rule = reaction_rule_of(rt);
    return rule ? rule->transformative_damage_element : ElementType::None;
}
