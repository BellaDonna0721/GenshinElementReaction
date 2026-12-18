#pragma once
#include "../core/World.h"
#include "../components/ElementStatus.h"
#include "../utils/ElementReactionRules.h"
#include "../importFiles/myUnorderedMap.hpp"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include <utility>
#include <vector>

// 前向声明：头文件只存指针，不引入完整定义
// （ReactionEventQueue 已完整 include：因其嵌套类型 SwirlBurstFx 被用作函数参数）
struct DamageQueue;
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
    // 命中输入 A：子弹直伤命中（本帧命中该目标的第一发子弹）
    struct BulletHit {
        ElementType           element     = ElementType::None; // 本次伤害元素（不受 ICD 限制）
        float                 base_damage = 0.0f;              // 子弹直伤
        bool                  attaches   = false;              // ICD 判定：是否附着元素（false = 只结算伤害）
        ElementStrengthParams attach_params;                   // 本次附着的元素量与衰减参数（attaches 为 true 时有效）
    };

    // 命中输入 B：范围扩散对单个目标的作用（传播与伤害是两个独立开关）
    struct SwirlSpread {
        ReactionType          reaction      = ReactionType::None; // 扩散反应类型（决定伤害元素与 ICD 分组）
        float                 base_damage   = 0.0f;              // 范围伤害基数（0 = 该反应无范围伤害，如扩散水）
        bool                  spreads       = false;             // 是否把被扩散元素传播到目标
        ElementStrengthParams attach_params;                     // 传播元素量（spreads 为 true 时有效）
    };

    // 一次命中的结算上下文
    // 打包在一起，避免在结算函数间传 10 个参数。生命周期仅限单次命中。
    // world — ECS 世界
    // target — 本次命中的目标
    // elem — 目标的元素光环组件
    // damage_queue — 伤害队列，可为空
    // reaction_queue — 反应事件队列，可为空
    // reaction_icd   — 剧变反应 ICD 组件，可为空
    // elemental_mastery — 触发方元素精通
    // damage_mult       — 伤害增幅倍率
    // damage_reaction   — 本次伤害的反应类型
    struct HitContext {
        World*                            world          = nullptr;
        Entity                            target         = INVALID_ENTITY;
        ElementStatus*                    elem           = nullptr;
        DamageQueue*                      damage_queue   = nullptr;
        ReactionEventQueue*               reaction_queue = nullptr;
        TransformativeReactionICDStatus*  reaction_icd   = nullptr;
        float                             elemental_mastery = 0.0f;
        float                             damage_mult       = 1.0f;   // 增幅倍率（写回直伤）
        ReactionType                      damage_reaction   = ReactionType::None;

        // 本命中已结算过的非扩散剧变反应（位下标 = ReactionType）：
        // 同一次命中里"藏冰 + 冻元素"两段超导只结算一次伤害
        uint32_t                          transformative_settled = 0;

        // 函数功能：打包一次命中所需的全部上下文（参数顺序与字段顺序一致）。
        HitContext(World& w, Entity t, ElementStatus& e, DamageQueue* dq, ReactionEventQueue* rq,
                   TransformativeReactionICDStatus* ricd, float em)
            : world(&w), target(t), elem(&e), damage_queue(dq), reaction_queue(rq),
              reaction_icd(ricd), elemental_mastery(em) {}

        // 函数功能：记录一条反应事件（飘字/统计用），默认参数均写在头文件，调用方可只传 rt
        // 参数：rt — 反应类型
        // 参数：damage_element — 本次伤害的元素，默认 ElementType::None
        // 参数：amount — 本次伤害数值，默认 0.0f
        // 参数：shard_element — 结晶晶片元素，默认 ElementType::None
        // 返回值：无
        void record(ReactionType rt, ElementType damage_element = ElementType::None,
                    float amount = 0.0f, ElementType shard_element = ElementType::None) const;

        // 函数功能：结算一段剧变伤害，非扩散反应同命中去重后再过目标 ICD。
        // 参数：rt — 反应类型
        // 返回值：true = 本次真正造成了伤害；false = 同命中去重或 ICD 拦截（反应事件照记）
        bool deal_transformative(ReactionType rt);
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

    // 函数功能：推进感电 1s DoT 节拍（水-0.4、雷-0.4），每成功一跳把传导爆点入队。
    // 参数：world — ECS 世界
    // 参数：elem — 目标的元素光环组件
    // 参数：dt — 本帧时间步长
    // 参数：dq — 伤害队列，可为空
    // 参数：rq — 反应事件队列，可为空
    // 参数：ricd — 目标的剧变反应 ICD 组件，可为空
    // 参数：target — 目标实体
    // 参数：em — 触发方元素精通
    // 参数：ec_bursts — 本帧传导爆点收集列表，可为空
    // 返回值：无
    void tick_electrocharged_dot(World& world, ElementStatus& elem, float dt, DamageQueue* dq,
                                 ReactionEventQueue* rq, TransformativeReactionICDStatus* ricd,
                                 Entity target, float em,
                                 std::vector<ReactionEventQueue::ElectroChargedBurst>* ec_bursts) const;

    // 构建目标元素槽优先级队列：雷优先、其他按序；n 个槽指针写入 ordered_out
    int build_priority_slots(ElementStatus& elem, ElementStatus::AttachedSlot** ordered_out) const;

    // 阶段 2：读取本帧子弹命中输入（只有 ICD 放行时才记录附着元素）
    BulletHit read_bullet_hit(World& world, HitEventQueue* hits, Entity target, ElementICDStatus& icd) const;

    // 函数功能：结算"后手元素到达目标"的公共路径（冻结态 / 同元素刷新 / 空槽附着 / 反应优先级）。
    // 参数：ctx — 本次命中上下文
    // 参数：trigger — 后手元素
    // 参数：params — 后手元素量与衰减参数
    // 参数：swirl_bursts — 扩散爆点收集列表，可为空
    // 返回值：无
    void resolve_incoming(HitContext& ctx, ElementType trigger, const ElementStrengthParams& params,
                          std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 函数功能：结算一次子弹命中（附着/反应），并在末尾推送一次直射或增幅伤害。
    // 参数：ctx — 本次命中上下文
    // 参数：hit — 子弹命中输入
    // 参数：elem_mult — 元素伤害加成倍率（直伤恒生效，增幅再乘反应倍率）
    // 参数：swirl_bursts — 扩散爆点收集列表，可为空
    // 返回值：无
    void apply_bullet_hit(HitContext& ctx, const BulletHit& hit, float elem_mult,
                          std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 函数功能：结算一次范围扩散对单个目标的作用（先传播被扩散元素，再结算范围扩散伤害）。
    // 参数：ctx — 目标的命中上下文
    // 参数：spread — 本次扩散作用输入
    // 返回值：无
    void apply_swirl_spread(HitContext& ctx, const SwirlSpread& spread) const;

    // 函数功能：把本帧所有扩散源结算为范围伤害、元素传播与伤害后减抗。
    // 参数：world — ECS 世界
    // 参数：bursts — 本帧收集的扩散源
    // 参数：enemies — 本帧敌人快照（与感电传导共用，避免重复 query）
    // 参数：dq/rq — 伤害与反应事件队列
    // 参数：em — 触发方元素精通
    // 返回值：无
    void settle_swirl_bursts(World& world, const std::vector<ReactionEventQueue::SwirlBurstFx>& bursts,
                             const std::vector<Entity>& enemies,
                             DamageQueue* dq, ReactionEventQueue* rq, float em) const;

    // 函数功能：按盈额/亏额公式登记一次扩散传播源。
    // 参数：bursts — 本帧扩散源列表，可为空
    // 参数：center — 扩散中心实体
    // 参数：rt — 扩散反应类型
    // 参数：aura_before — 本次消耗前的被扩散元素量
    // 参数：anemo_before — 本次反应前的剩余风元素量
    // 返回值：无
    void queue_swirl_burst(std::vector<ReactionEventQueue::SwirlBurstFx>* bursts, Entity center,
                           ReactionType rt, float aura_before, float anemo_before) const;

    // 函数功能：把本帧所有感电传导源结算为对半径内其他水附着敌人的一次剧变伤害（不附着、不扣量）。
    // 参数：world — ECS 世界
    // 参数：bursts — 本帧收集的感电传导源
    // 参数：enemies — 本帧敌人快照（与扩散结算共用，避免重复 query）
    // 参数：dq — 伤害队列，可为空
    // 参数：rq — 反应事件队列，可为空
    // 参数：em — 触发方元素精通
    // 返回值：无
    void settle_electrocharged_bursts(
        World& world, const std::vector<ReactionEventQueue::ElectroChargedBurst>& bursts,
        const std::vector<Entity>& enemies, DamageQueue* dq, ReactionEventQueue* rq,
        float em) const;

    // 函数功能：登记一个感电传导爆点（DoT 每成功一跳调用一次）。
    // 参数：bursts — 本帧传导源列表，可为空
    // 参数：center — 传导中心实体
    // 返回值：无
    void queue_electrocharged_burst(
        std::vector<ReactionEventQueue::ElectroChargedBurst>* bursts, Entity center) const;

    // 冻结目标上的反应结算（藏元素优先，冻元素表现为冰）
    void resolve_frozen_target(HitContext& ctx, ElementType trigger,
                               const ElementStrengthParams& params,
                               std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 普通附着目标上的反应结算（单元素或水雷共存）
    void resolve_attached_targets(HitContext& ctx, ElementType trigger,
                                  const ElementStrengthParams& params,
                                  std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 函数功能：从一段元素量中按规则扣量并结算反应（增幅/剧变/扩散爆点/结晶），不含归零收尾。
    // 参数：ctx — 本次命中上下文
    // 参数：gauge — 被消耗的元素量（就地扣减）
    // 参数：element — 被消耗的元素（仅结晶取用为晶片元素）
    // 参数：rule — 命中的反应规则
    // 参数：remaining — 触发方剩余元素量（就地扣减）
    // 参数：swirl_bursts — 扩散爆点收集列表，可为空
    // 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
    float consume_gauge(HitContext& ctx, float& gauge, ElementType element,
                        const ReactionRule& rule, float& remaining,
                        std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 函数功能：按规则消耗一个附着槽，并在槽位耗尽时清槽。
    // 参数：ctx — 本次命中上下文
    // 参数：slot — 被消耗的目标附着槽
    // 参数：rule — 命中的反应规则
    // 参数：remaining — 触发方剩余元素量（就地扣减）
    // 参数：swirl_bursts — 扩散爆点收集列表，可为空
    // 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
    float consume_attached(HitContext& ctx, ElementStatus::AttachedSlot& slot,
                           const ReactionRule& rule, float& remaining,
                           std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;

    // 函数功能：按规则消耗冻元素，并按反应类别统一结算（冻元素无固定槽）。
    // 参数：ctx — 本次命中上下文
    // 参数：rule — 命中的反应规则
    // 参数：remaining — 触发方剩余元素量（就地扣减）
    // 参数：swirl_bursts — 扩散爆点收集列表，可为空
    // 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
    float consume_frozen(HitContext& ctx, const ReactionRule& rule, float& remaining,
                         std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const;
};
