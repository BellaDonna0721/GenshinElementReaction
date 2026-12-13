#pragma once
#include "../core/World.h"
#include "../components/ElementStatus.h"
#include "../utils/ElementReactionRules.h"
#include "../importFiles/myUnorderedMap.hpp"
#include <utility>

// 前向声明：头文件只存指针，不引入完整定义
struct DamageQueue;
struct ReactionEventQueue;
struct TransformativeReactionICDStatus;
struct HitEventQueue;
struct ElementICDStatus;

// Hash for std::pair<ElementType, ElementType>
struct ReactionRuleKeyHash {
    size_t operator()(const std::pair<ElementType, ElementType>& k) const noexcept {
        return (static_cast<size_t>(static_cast<uint8_t>(k.first))  << 8)
             |  static_cast<size_t>(static_cast<uint8_t>(k.second));
    }
};

// 元素反应系统
// 流水线职责：读命中输入 → 推进计时/衰减 → 结算反应 → 产出反应事件与伤害事件。
// 不直接改血量、不直接写渲染字段（分别交给 DamageSystem / OutputSystem）。
class ElementReactionSystem : public System {
public:
    ElementReactionSystem();
    void update(World& world, float dt) override;

private:
    // 单帧内某个目标的命中输入（子弹命中或扩散传播共用）
    struct HitInput {
        ElementType            damage_element = ElementType::None; // 本次伤害元素（不受 ICD 限制）
        ElementType            attach_element = ElementType::None; // 本次附着元素（无附着时为 None）
        ElementStrengthParams  trigger_params;                     // 后手元素量与附着参数
        float                  base_damage    = 0.0f;              // 子弹直伤或范围扩散基础伤害
        ReactionType           base_reaction  = ReactionType::None;// 范围扩散的基底反应（子弹为 None）
    };

    // 一次已发生的扩散源：主循环结束后统一对周围敌人结算，避免遍历中修改其他目标
    struct SwirlBurst {
        Entity       center       = INVALID_ENTITY;
        ReactionType reaction     = ReactionType::None;
        float        spread_gauge = 0.0f;
    };

    // 一次命中的结算上下文：把世界引用、队列指针、本次命中的输出（增幅倍率/反应类型）
    // 打包在一起，避免在结算函数间传 10 个参数。生命周期仅限单次命中。
    struct HitContext {
        const ElementReactionSystem*      system         = nullptr;
        World*                            world          = nullptr;
        Entity                            target         = INVALID_ENTITY;
        ElementStatus*                    elem           = nullptr;
        DamageQueue*                      damage_queue   = nullptr;
        ReactionEventQueue*               reaction_queue = nullptr;
        TransformativeReactionICDStatus*  reaction_icd   = nullptr;
        float                             elemental_mastery = 0.0f;
        float                             elem_dmg_mult     = 1.0f;
        float                             damage_mult       = 1.0f;   // 增幅倍率（写回直伤）
        ReactionType                      damage_reaction   = ReactionType::None;

        // 本命中已结算过的非扩散剧变反应（位下标 = ReactionType）：
        // 同一次命中里"藏冰 + 冻元素"两段超导只结算一次伤害
        uint16_t                          transformative_settled = 0;

        // 记录一条反应事件（飘字/统计用）
        void record(ReactionType rt, ElementType damage_element = ElementType::None,
                    float amount = 0.0f, ElementType shard_element = ElementType::None) const;

        // 函数功能：为范围扩散的基底伤害占用一次 ICD 额度并返回是否放行。
        // 参数：rt — 扩散反应类型
        // 返回值：true = 本次基底扩散伤害可结算
        bool allow_swirl_base_damage(ReactionType rt);

        // 函数功能：结算一段剧变伤害，非扩散反应同命中去重后再过目标 ICD。
        // 参数：rt — 反应类型
        // 返回值：无
        void deal_transformative(ReactionType rt);
    };

    // 改良 unordered_map 提升缓存命中率
    myUnorderedMap<
        std::pair<ElementType, ElementType>,
        ReactionRule,
        ReactionRuleKeyHash
    > m_rule_map;

    // 查表：触发元素 + 目标元素 → 规则；无规则返回 nullptr
    const ReactionRule* find_rule(ElementType trigger, ElementType target) const;

    // 阶段 1：每个附着槽独立自然衰减 + 冻元素动态衰减
    void decay_slots(ElementStatus& elem, float dt) const;

    // 阶段 2：感电 1s DoT 节拍（水-0.4、雷-0.4，写反应事件 + 剧变伤害）
    void tick_electrocharged_dot(World& world, ElementStatus& elem, float dt, DamageQueue* dq,
                                 ReactionEventQueue* rq, TransformativeReactionICDStatus* ricd,
                                 Entity target, float em, float elem_mult) const;

    // 构建目标元素槽优先级队列：雷优先、其他按序；n 个槽指针写入 ordered_out
    int build_priority_slots(ElementStatus& elem, ElementStatus::AttachedSlot** ordered_out) const;

    // 阶段 3：读取本帧命中输入（伤害元素/附着元素/强度/基础伤害）
    HitInput read_hit_input(World& world, HitEventQueue* hits, Entity target, ElementICDStatus& icd) const;

    // 阶段 3：结算一次命中（附着/反应），并在末尾推送一次直射/增幅或范围扩散基底伤害
    void apply_hit(World& world, Entity target, ElementStatus& elem, const HitInput& hit,
                   DamageQueue* dq, ReactionEventQueue* rq, TransformativeReactionICDStatus* ricd,
                   float em, float elem_mult, std::vector<SwirlBurst>* swirl_bursts) const;

    // 函数功能：把本帧所有扩散源结算为范围伤害、元素传播与伤害后减抗。
    // 参数：world — ECS 世界
    // 参数：bursts — 本帧收集的扩散源
    // 参数：dq/rq — 伤害与反应事件队列
    // 参数：em/elem_mult — 触发方精通与元素伤害加成
    // 返回值：无
    void settle_swirl_bursts(World& world, const std::vector<SwirlBurst>& bursts,
                             DamageQueue* dq, ReactionEventQueue* rq,
                             float em, float elem_mult) const;

    // 函数功能：按盈额/亏额公式登记一次扩散传播源。
    // 参数：bursts — 本帧扩散源列表，可为空
    // 参数：center — 扩散中心实体
    // 参数：rt — 扩散反应类型
    // 参数：aura_before — 本次消耗前的被扩散元素量
    // 参数：anemo_before — 本次反应前的剩余风元素量
    // 返回值：无
    void queue_swirl_burst(std::vector<SwirlBurst>* bursts, Entity center,
                           ReactionType rt, float aura_before, float anemo_before) const;

    // 冻结目标上的反应结算（藏元素优先，冻元素表现为冰）
    void resolve_frozen_target(HitContext& ctx, ElementType trigger,
                               const ElementStrengthParams& params,
                               std::vector<SwirlBurst>* swirl_bursts) const;

    // 普通附着目标上的反应结算（单元素或水雷共存）
    void resolve_attached_targets(HitContext& ctx, ElementType trigger,
                                  const ElementStrengthParams& params,
                                  std::vector<SwirlBurst>* swirl_bursts) const;
};
