#include "ElementReactionSystem.h"
#include "../components/ElementICDStatus.h"
#include "../components/TransformativeReactionICDStatus.h"
#include "../components/ElementPayload.h"
#include "../components/Resistance.h"
#include "../components/PlayerStats.h"
#include "../components/IdentityTag.h"
#include "../components/Transform.h"
#include "../components/RenderInfo.h"
#include "../components/singletonComponents/DamageQueue.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/CrystalShardFactory.h"
#include <algorithm>
#include <utility>

namespace SwirlRange {
    constexpr float DAMAGE_RADIUS = 108.0f;  // 范围伤害约 3m（1m ≈ 36px）
    constexpr float SPREAD_RADIUS = 72.0f;  // 元素传播约 2m

    // 函数功能：查询扩散反应的范围伤害半径（水扩散只传播与减抗，不造成范围伤害）。
    // 参数：rt — 扩散反应类型
    // 返回值：范围伤害半径；水扩散返回 0
    constexpr float damage_radius_of(ReactionType rt) {
        return rt == ReactionType::SwirlHydro ? 0.0f : DAMAGE_RADIUS;
    }
}

// 反应结算细节：附着光环读写、消耗判定、伤害入队与减抗（文件内私有）
namespace {
// 函数功能：把扩散反应类型映射为被扩散元素。
// 参数：rt — 反应类型
// 返回值：火/水/雷/冰；非扩散返回 None
ElementType swirl_element(ReactionType rt) {
    switch (rt) {
        case ReactionType::SwirlPyro:    return ElementType::Pyro;
        case ReactionType::SwirlHydro:   return ElementType::Hydro;
        case ReactionType::SwirlElectro: return ElementType::Electro;
        case ReactionType::SwirlCryo:    return ElementType::Cryo;
        default:                         return ElementType::None;
    }
}

// 函数功能：同元素刷新——量取较大者，衰减速率保持首次附着时的值。
// 参数：slot — 已有的同元素附着槽
// 参数：p — 本次附着的元素量参数
// 返回值：无
void refresh_same_element(ElementStatus::AttachedSlot& slot, const ElementStrengthParams& p) {
    if (p.actual_gauge > slot.gauge) {
        slot.gauge         = p.actual_gauge;
        slot.initial_gauge = p.actual_gauge;   // UI 基线同步刷新为新量
    }
    // decay_rate 不变
}

// 函数功能：感电一跳的双方扣量（水、雷各扣 0.4，不足则扣至 0）。
// 参数：elem — 目标光环组件
// 返回值：true = 扣量后水雷仍共存；false = 已有一方耗尽、感电结束
bool consume_electrocharged_pair(ElementStatus& elem) {
    ElementStatus::AttachedSlot* hydro = elem.find_slot(ElementType::Hydro);
    ElementStatus::AttachedSlot* elec  = elem.find_slot(ElementType::Electro);
    if (!hydro || !elec) return false;

    hydro->gauge = std::max(0.0f, hydro->gauge - ElementReactionConst::EC_CONSUME_PER_TICK);
    elec->gauge  = std::max(0.0f, elec->gauge  - ElementReactionConst::EC_CONSUME_PER_TICK);
    if (hydro->gauge <= 0.0f) hydro->clear();
    if (elec->gauge  <= 0.0f) elec->clear();
    return hydro->is_valid() && elec->is_valid();
}

// 函数功能：累加冻元素量并进入冻结态。
// 参数：elem — 目标光环组件
// 参数：amount — 本次要增加的冻元素量
// 返回值：无
void add_frozen_gauge(ElementStatus& elem, float amount) {
    elem.frozen.gauge += amount;
    elem.frozen.initial_gauge = std::max(elem.frozen.initial_gauge, elem.frozen.gauge);
    elem.frozen.is_frozen = true;
}

// 函数功能：冻元素归零时统一收尾（清零基线并解除冻结）。
// 参数：elem — 目标光环组件
// 返回值：无
void clear_frozen_if_empty(ElementStatus& elem) {
    if (elem.frozen.gauge <= 0.0f) elem.frozen.clear();
}

// 函数功能：清理本帧耗尽的附着槽/冻元素，并在水雷共存被打破时复位感电冷却。
// 参数：elem — 目标光环组件
// 返回值：无
void finalize_element_status(ElementStatus& elem) {
    //清理本帧耗尽的附着槽
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& slot = elem.attached_slots[i];
        if (slot.type != ElementType::None && slot.gauge <= 0.0f) slot.clear();
    }

    //清理冻元素
    clear_frozen_if_empty(elem);

    //清理水雷共存时的感电冷却
    if (!elem.find_slot(ElementType::Hydro) || !elem.find_slot(ElementType::Electro)) {
        elem.electrocharged_cooldown = 0.0f;
    }
}

// 函数功能：判断剩余触发元素量是否还够消耗目标元素（双扩散/链式反应的门槛）。
// 参数：remaining — 触发方剩余元素量
// 参数：gauge_cost — 每 1 点触发元素消耗的目标量
// 返回值：true = 还能消耗超过阈值的目标量
bool can_consume(float remaining, float gauge_cost) {
    return gauge_cost > 0.0f && remaining * gauge_cost > ElementReactionConst::MIN_GAUGE_EPS;
}

// 函数功能：向 DamageQueue 写入一段伤害事件。
// 参数：dq — 伤害队列（可为 nullptr）
// 参数：target — 承受伤害的实体
// 参数：amount — 伤害数值（抗性由 DamageSystem 统一结算）
// 参数：element — 伤害元素
// 参数：reaction — 关联反应（None = 直射/增幅）
// 返回值：无
void push_damage(DamageQueue* dq, Entity target, float amount, ElementType element, ReactionType reaction) {
    if (!dq) return;
    DamageQueue::DamageEvent ev;
    ev.target   = target;
    ev.source   = INVALID_ENTITY;  // 玩家发起，无敌人来源
    ev.amount   = amount;
    ev.element  = element;
    ev.reaction = reaction;
    dq->events.push_back(ev);
}

// 函数功能：对扩散反应的目标施加对应元素的减抗（翠绿之影 4 件套模型）。
// 参数：world — ECS 世界
// 参数：target — 承受扩散的目标
// 参数：rt — 反应类型（仅扩散反应生效，其余直接忽略）
// 返回值：无
void apply_swirl_res_shred(World& world, Entity target, ReactionType rt) {
    ElementType elem = ElementType::None;
    elem = swirl_element(rt);
    if (elem == ElementType::None) return;

    Resistance* res = world.get_component<Resistance>(target);
    if (!res) return;
    resistance_apply_shred(*res,
                           elem,
                           ResistanceConfig::SWIRL_SHRED_AMOUNT,
                           ResistanceConfig::SWIRL_SHRED_DURATION);
}

}  // namespace ElementReactionDetail

// =====================================================================
//  HitContext：单次命中的结算辅助
// =====================================================================
// 函数功能：记录一条反应事件（飘字/统计用），默认值定义在头文件声明处，此处不得重复指定
// 参数：rt — 反应类型
// 参数：damage_element — 本次伤害的元素，省略时取 None
// 参数：amount — 本次伤害数值，省略时取 0
// 参数：shard_element — 结晶晶片元素，省略时取 None
// 返回值：无
void ElementReactionSystem::HitContext::record(ReactionType rt, ElementType damage_element,
                                               float amount, ElementType shard_element) const {
    if (!reaction_queue || rt == ReactionType::None) return;
    ReactionEventQueue::ReactionEvent ev;
    ev.target         = target;
    ev.type           = rt;
    ev.damage_element = damage_element;
    ev.amount         = amount;
    ev.shard_element  = shard_element;
    reaction_queue->events.push_back(ev);
}

bool ElementReactionSystem::HitContext::deal_transformative(ReactionType rt) {
    if (!is_transformative_reaction(rt)) return false;

    // 扩散：中心目标先减抗，再结算本次扩散伤害（原作时序）
    const bool is_swirl = (swirl_element(rt) != ElementType::None);
    if (world && is_swirl) apply_swirl_res_shred(*world, target, rt);

    // 非扩散反应在同一次命中内只结算一次伤害（藏元素 + 冻元素两段合并）。
    // 四种扩散分别走独立 ICD，允许 0.5s 内最多两段。
    if (!is_swirl) {
        int idx = static_cast<int>(rt);
        if (idx > 0 && idx < REACTION_TYPE_COUNT) {
            uint32_t bit = static_cast<uint32_t>(1u << idx);
            if (transformative_settled & bit) return false;
            transformative_settled |= bit;
        }
    }

    // 剧变反应伤害 ICD：被拦截时反应照常发生（附着已扣、事件照记），只是不产生伤害；无 ICD 组件视为放行。
    float amount = 0.0f;
    bool  dealt  = false;
    if (reaction_icd == nullptr || transformative_icd_allow(*reaction_icd, rt)) {
        //剧变反应不吃元素伤害加成，只吃精通与抗性。
        amount = transformative_base_damage(rt, elemental_mastery);
        push_damage(damage_queue, target, amount,
                    transformative_damage_element(rt), rt);
        dealt = true;
    }
    record(rt, transformative_damage_element(rt), amount);
    return dealt;
}

// =====================================================================
//  构造函数：把 kReactionRules 表灌进 (trigger, target) 哈希索引
//  表（ElementReactionRules.h）是唯一真源，map 只是 O(1) 的派生索引。
// =====================================================================
ElementReactionSystem::ElementReactionSystem() {
    for (const ReactionRule& rule : kReactionRules) {
        m_rule_map.insert_or_assign(std::make_pair(rule.trigger, rule.target), rule);
    }
}

// 基于 myUnorderedMap 的 O(1) 查表
const ReactionRule* ElementReactionSystem::find_rule(
    ElementType trigger, ElementType target) const
{
    auto* p = m_rule_map.find(std::make_pair(trigger, target));
    return p ? &p->second : nullptr;
}

// 阶段 3：每个附着槽独立自然衰减 + 冻元素动态衰减
void ElementReactionSystem::decay_slots(ElementStatus& elem, float dt) const {
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& s = elem.attached_slots[i];
        if (!s.is_valid()) continue;
        // 兜底：风/岩绝不能作为附着光环，发现立即清除
        if (!is_attachable_element(s.type)) { 
            s.clear(); 
            continue; 
        }
        s.gauge -= s.decay_rate * dt;
        if (s.gauge <= 0.0f) s.clear();
    }

    // —— 冻元素衰减 ——
    // 冻结中：初始 0.4/s，每秒 +0.1（递增衰减）
    // 解除后：每秒 -0.2 回归 0.4（为下一次冻结的初始速率做准备）
    ElementStatus::FrozenState& fz = elem.frozen;
    if (fz.is_frozen) {
        fz.gauge -= fz.decay_rate * dt;
        fz.decay_timer += dt;
        while (fz.decay_timer >= 1.0f) {
            fz.decay_rate += ElementReactionConst::FROZEN_DECAY_STEP;
            fz.decay_timer -= 1.0f;
        }
        clear_frozen_if_empty(elem);
    } else if (fz.decay_rate > ElementReactionConst::FROZEN_BASE_DECAY) {
        fz.decay_timer += dt;
        while (fz.decay_timer >= 1.0f && fz.decay_rate > ElementReactionConst::FROZEN_BASE_DECAY) {
            fz.decay_rate = std::max(ElementReactionConst::FROZEN_BASE_DECAY,
                                     fz.decay_rate - ElementReactionConst::FROZEN_DECAY_RELAX);
            fz.decay_timer -= 1.0f;
        }
    }
}

// 阶段 4：感电 DoT 1 秒节拍（水-0.4、雷-0.4，写反应事件 + 剧变伤害 + 传导爆点入队）
void ElementReactionSystem::tick_electrocharged_dot(
    World& world, ElementStatus& elem, float dt, DamageQueue* dq, ReactionEventQueue* rq,
    TransformativeReactionICDStatus* ricd, Entity target, float em,
    std::vector<ReactionEventQueue::ElectroChargedBurst>* ec_bursts) const
{
    if (!elem.find_slot(ElementType::Hydro) || !elem.find_slot(ElementType::Electro)) {
        return;  // 未在共存态；冷却清零由 finalize_element_status 统一负责
    }

    elem.electrocharged_cooldown -= dt;

    HitContext ctx(world, target, elem, dq, rq, ricd, em);

    while (elem.electrocharged_cooldown <= 0.0f) {
        // 每一跳都是独立结算：清空"同命中同反应去重"标记（大 dt 时一帧可能连跳多拍）
        ctx.transformative_settled = 0;
        const bool dealt = ctx.deal_transformative(ReactionType::ElectroCharged);
        elem.electrocharged_cooldown += ElementReactionConst::EC_TICK_SECONDS;
        // 被反应伤害 CD 拦截的这一跳不扣元素量、不传导；只有真正造成伤害才双方各扣 0.4 并广播
        if (!dealt) continue;
        queue_electrocharged_burst(ec_bursts, target);
        if (!consume_electrocharged_pair(elem)) break;
    }
}

// 构建反应顺序优先级队列：水雷共存先和雷反应，余量再和水反应；单元素目标只返回该元素
int ElementReactionSystem::build_priority_slots(
    ElementStatus& elem, ElementStatus::AttachedSlot** ordered_out) const
{
    int n = 0;
    if (auto* s = elem.find_slot(ElementType::Electro)) ordered_out[n++] = s;  // 雷优先
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& s = elem.attached_slots[i];
        if (!s.is_valid()) continue;
        if (s.type == ElementType::Electro) continue;  // 已优先加入
        ordered_out[n++] = &s;
    }
    return n;
}

// 阶段 2：读取本帧子弹命中输入（只有 ICD 放行时才记录附着元素）
ElementReactionSystem::BulletHit ElementReactionSystem::read_bullet_hit(
    World& world, HitEventQueue* hits, Entity target, ElementICDStatus& icd) const
{
    BulletHit input;
    if (!hits) return input;
    for (const auto& ev : hits->events) {
        if (ev.type != HitEventQueue::Type::BulletHitEnemy) continue;  // 只处理子弹命中敌人
        if (ev.victim != target) continue;
        ElementPayload* payload = world.get_component<ElementPayload>(ev.aggressor);
        if (!payload) continue;
        input.base_damage = payload->base_damage;
        input.element     = payload->element;  // ICD 只限制附着，不改变本次伤害的元素类型
        if (icd_hit_allowed(icd, payload->element, payload->strength)) {
            input.attaches      = true;
            input.attach_params = get_element_strength_params(payload->strength);
        }
        break;
    }
    return input;
}

// 函数功能：目标身上已有元素附着时，结算一次新的元素命中（冻结态处理 / 同元素刷新 / 空槽附着 / 按优先级触发反应）。
// 参数：ctx — 本次命中上下文
// 参数：trigger — 后手元素
// 参数：params — 后手元素量与衰减参数
// 参数：swirl_bursts — 扩散爆点收集列表，可为空
// 返回值：无
void ElementReactionSystem::resolve_incoming(HitContext& ctx, ElementType trigger,
                                             const ElementStrengthParams& params,
                                             std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    if (trigger == ElementType::None) return;

    ElementStatus& elem  = *ctx.elem;
    const int      count = elem.attached_count();

    // 后手元素量使用 theoretical_gauge（不 ×0.8）；0.8 附着税仅在成为光环时扣除。
    if (elem.frozen.is_frozen && elem.frozen.gauge > 0.0f) {
        resolve_frozen_target(ctx, trigger, params, swirl_bursts);
    } 
    else if (count == 1 && elem.find_slot(trigger)) {
        // 单元素同属性：刷新；共存时同属性仍需走反应优先级（如传播水进入水雷感电）
        refresh_same_element(*elem.find_slot(trigger), params);
    } 
    else if (count == 0) {
        if (is_attachable_element(trigger)) attach_element_with_params(elem, trigger, params);
    } 
    else {
        resolve_attached_targets(ctx, trigger, params, swirl_bursts);
    }
}

// 函数功能：结算一次子弹命中（附着/反应），并在末尾推送一次直射或增幅伤害。
// 参数：ctx — 本次命中上下文
// 参数：hit — 子弹命中输入
// 参数：elem_mult — 元素伤害加成倍率（直伤恒生效，增幅再乘反应倍率）
// 参数：swirl_bursts — 扩散爆点收集列表，可为空
// 返回值：无
void ElementReactionSystem::apply_bullet_hit(HitContext& ctx, const BulletHit& hit, float elem_mult,
                                             std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    // 既无伤害也无附着（如 ICD 拦截且直伤为 0）：本次命中不产生任何结算
    if (hit.base_damage <= 0.0f && !hit.attaches) return;

    if (hit.attaches) resolve_incoming(ctx, hit.element, hit.attach_params, swirl_bursts);

    // 直射伤害：元素伤害加成恒定生效，增幅反应只是在此基础上再乘反应倍率
    if (ctx.damage_queue && hit.base_damage > 0.0f) {
        const float amount = hit.base_damage * ctx.damage_mult * elem_mult;
        push_damage(ctx.damage_queue, ctx.target, amount, hit.element, ctx.damage_reaction);
    }
}

// 函数功能：结算一次范围扩散对单个目标的作用（先传播被扩散元素，再结算范围扩散伤害）。
// 参数：ctx — 目标的命中上下文
// 参数：spread — 本次扩散作用输入
// 返回值：无
void ElementReactionSystem::apply_swirl_spread(HitContext& ctx, const SwirlSpread& spread) const
{
    if (spread.reaction == ReactionType::None) return;
    const ElementType element = swirl_element(spread.reaction);
    if (element == ElementType::None) return;

    // 1) 元素传播：被扩散元素附着到目标，可能引发新反应（增幅会改写 damage_mult）。
    //    传播不链式扩散：这里不提供爆点列表，避免扩散互相触发形成无限递归。
    if (spread.spreads) resolve_incoming(ctx, element, spread.attach_params, nullptr);

    // 2) 范围扩散伤害：属剧变伤害，不吃元素伤害加成，只吃精通与抗性；增幅倍率可叠加。
    //    剧变二次伤害已由 resolve_* 另行入队；扩散不做同命中去重，由每元素 ICD 限两段。
    float amount = 0.0f;
    if (spread.base_damage > 0.0f && ctx.reaction_icd &&
        transformative_icd_allow(*ctx.reaction_icd, spread.reaction)) {
        amount = spread.base_damage * ctx.damage_mult;
        push_damage(ctx.damage_queue, ctx.target, amount, element, spread.reaction);
    }
    ctx.record(spread.reaction, element, amount);
}

// 函数功能：从一段元素量中按规则扣量并结算反应（增幅/剧变/扩散爆点/结晶），不含归零收尾。
// 参数：ctx — 本次命中上下文
// 参数：gauge — 被消耗的元素量（就地扣减）
// 参数：element — 被消耗的元素（仅结晶取用为晶片元素）
// 参数：rule — 命中的反应规则
// 参数：remaining — 触发方剩余元素量（就地扣减）
// 参数：swirl_bursts — 扩散爆点收集列表，可为空
// 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
float ElementReactionSystem::consume_gauge(
    HitContext& ctx, float& gauge, ElementType element, const ReactionRule& rule,
    float& remaining, std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    if (!can_consume(remaining, rule.gauge_cost)) return 0.0f;

    const float aura_before     = gauge;  // 扩散盈额/亏额的 x 取值基准
    const float trigger_before  = remaining;
    const float consume_target  = std::min(gauge, remaining * rule.gauge_cost);
    const float consume_trigger = consume_target / rule.gauge_cost;
    if (consume_trigger <= 0.0f) return 0.0f;

    if (swirl_element(rule.result) != ElementType::None) {
        queue_swirl_burst(swirl_bursts, ctx.target, rule.result, aura_before, trigger_before);
    }

    gauge     -= consume_target;
    remaining -= consume_trigger;

    if (rule.kind == ReactionKind::Crystallize) {
        ctx.record(rule.result, ElementType::None, 0.0f, element);
        spawn_crystal_shard(*ctx.world, ctx.target, element);
    } 
    else if (rule.kind != ReactionKind::Transformative) {
        // 剧变反应的伤害与事件统一由 deal_transformative 产出，此处不再记录，避免同一反应写两条事件
        ctx.record(rule.result);
    }

    if (rule.kind == ReactionKind::Amplify) {
        ctx.damage_mult     = rule.amplifier;
        ctx.damage_reaction = rule.result;
    }
    ctx.deal_transformative(rule.result);
    return consume_trigger;
}

// 函数功能：按规则消耗一个附着槽，并在槽位耗尽时清槽。
// 参数：ctx — 本次命中上下文
// 参数：slot — 被消耗的目标附着槽
// 参数：rule — 命中的反应规则
// 参数：remaining — 触发方剩余元素量（就地扣减）
// 参数：swirl_bursts — 扩散爆点收集列表，可为空
// 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
float ElementReactionSystem::consume_attached(
    HitContext& ctx, ElementStatus::AttachedSlot& slot, const ReactionRule& rule,
    float& remaining, std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    const ElementType element = slot.type;  // 槽清空后仍要用（结晶晶片元素）
    const float consumed =
        consume_gauge(ctx, slot.gauge, element, rule, remaining, swirl_bursts);
    if (consumed > 0.0f && slot.gauge <= 0.0f) slot.clear();
    return consumed;
}

// 函数功能：按规则消耗冻元素，并在冻元素耗尽时统一收尾。
// 参数：ctx — 本次命中上下文
// 参数：rule — 命中的反应规则
// 参数：remaining — 触发方剩余元素量（就地扣减）
// 参数：swirl_bursts — 扩散爆点收集列表，可为空
// 返回值：本次消耗掉的触发元素量；0 表示未发生消耗
float ElementReactionSystem::consume_frozen(
    HitContext& ctx, const ReactionRule& rule, float& remaining,
    std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    ElementStatus::FrozenState& fz = ctx.elem->frozen;
    if (fz.gauge <= 0.0f) return 0.0f;

    // 冻元素表现为冰，结晶晶片元素取 Cryo（岩不与冻元素反应，实际走不到该分支）
    const float consumed =
        consume_gauge(ctx, fz.gauge, ElementType::Cryo, rule, remaining, swirl_bursts);
    if (consumed > 0.0f) clear_frozen_if_empty(*ctx.elem);
    return consumed;
}

// 冻结目标上的反应结算（藏元素优先，冻元素表现为冰）
void ElementReactionSystem::resolve_frozen_target(
    HitContext& ctx, ElementType trigger, const ElementStrengthParams& params,
    std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    ElementStatus& elem = *ctx.elem;
    ElementStatus::AttachedSlot* hidden_hydro = elem.find_slot(ElementType::Hydro);
    ElementStatus::AttachedSlot* hidden_cryo  = elem.find_slot(ElementType::Cryo);
    float remaining = params.theoretical_gauge;

    // —— 水/冰：有对立藏元素 → 1:1 反应生成冻元素（2× 量），后手不残留 ——
    //            无对立藏元素 → 不与冻反应，按藏元素附着/刷新
    if (trigger == ElementType::Hydro || trigger == ElementType::Cryo) {
        ElementStatus::AttachedSlot* opposite =
            (trigger == ElementType::Hydro) ? hidden_cryo : hidden_hydro;
        if (opposite) {
            float react = std::min(opposite->gauge, remaining);
            opposite->gauge -= react;
            if (opposite->gauge <= 0.0f) opposite->clear();
            add_frozen_gauge(
                elem, ElementReactionConst::FROZEN_GAUGE_SCALE * react);
            ctx.record(ReactionType::Frozen);
        } else {
            ElementStatus::AttachedSlot* same =
                (trigger == ElementType::Hydro) ? hidden_hydro : hidden_cryo;
            if (same) refresh_same_element(*same, params);
            else      attach_element_with_params(elem, trigger, params);
        }
        return;
    }

    // —— 火/雷：藏冰优先，余量再与冻元素反应 ——
    if (trigger == ElementType::Pyro || trigger == ElementType::Electro) {
        const ReactionRule* rule = find_rule(trigger, ElementType::Cryo);
        if (!rule) return;
        if (hidden_cryo) consume_attached(ctx, *hidden_cryo, *rule, remaining, swirl_bursts);
        consume_frozen(ctx, *rule, remaining, swirl_bursts);
        return;
    }

    // —— 风：先扩散藏元素，余下风量再扩散冻元素（冻表现为冰） ——
    //   藏水场景：水扩散 + 冰扩散是两种不同反应，各自独立结算两段伤害；
    //   藏冰场景：藏冰与冻元素同为冰扩散，由 deal_transformative 的同反应去重合并为一段。
    if (trigger == ElementType::Anemo) {
        ElementStatus::AttachedSlot* hidden = (hidden_hydro ? hidden_hydro : hidden_cryo);
        if (hidden) {
            if (const ReactionRule* rule = find_rule(ElementType::Anemo, hidden->type)) {
                consume_attached(ctx, *hidden, *rule, remaining, swirl_bursts);
            }
        }
        if (const ReactionRule* frozen_rule = find_rule(ElementType::Anemo, ElementType::Cryo)) {
            consume_frozen(ctx, *frozen_rule, remaining, swirl_bursts);
        }
        return;
    }

    // —— 岩：不与冻元素反应，只有藏元素参与结晶 ——
    //   原神中岩打冻结会触发碎冰（本项目未实现），且冻元素本身不参与结晶。
    if (trigger == ElementType::Geo) {
        ElementStatus::AttachedSlot* hidden = (hidden_hydro ? hidden_hydro : hidden_cryo);
        if (!hidden) return;
        if (const ReactionRule* rule = find_rule(ElementType::Geo, hidden->type)) {
            consume_attached(ctx, *hidden, *rule, remaining, swirl_bursts);
        }
    }
}

// 普通附着目标上的反应结算（单元素或水雷共存）
void ElementReactionSystem::resolve_attached_targets(
    HitContext& ctx, ElementType trigger, const ElementStrengthParams& params,
    std::vector<ReactionEventQueue::SwirlBurstFx>* swirl_bursts) const
{
    ElementStatus& elem = *ctx.elem;
    ElementStatus::AttachedSlot* ordered[2] = {nullptr, nullptr};
    int   n         = build_priority_slots(elem, ordered);
    float remaining = params.theoretical_gauge;

    for (int k = 0; k < n; ++k) {
        ElementStatus::AttachedSlot* slot = ordered[k];
        if (!slot || !slot->is_valid()) continue;
        const ReactionRule* rule = find_rule(trigger, slot->type);
        if (!rule) continue;

        // 感电：水雷进入共存态 — 触发时后手元素照常附着，双方扣量交给首跳/每秒 DoT；
        // 用 result 而非 kind 判定：感电的 kind 是 Transformative（DoT 按剧变结算），
        // "进入共存"是配对级行为，只由反应类型决定。
        if (rule->result == ReactionType::ElectroCharged) {
            // 已在共存态内再次附着水/雷：只刷新自身元素槽并把“触发者”换成这次附着，
            // 不产生伤害、不扣量、不重置 1s 节拍（视为再次触发感电，但结算冷却不变）
            const bool coexist_before = elem.find_slot(ElementType::Hydro) &&
                                        elem.find_slot(ElementType::Electro);
            // 触发元素槽已存在（共存态两槽已满）→ 刷新自身槽，避免传播来的元素量被丢弃；
            // 只有一方在场 → 写入空槽。
            if (ElementStatus::AttachedSlot* same = elem.find_slot(trigger)) {
                refresh_same_element(*same, params);
            } 
            else if (elem.find_empty_slot()) {
                attach_element_with_params(elem, trigger, params);
            }
            // 只有“形成感电”的那一次立即结算首跳：双方各扣 0.4（不足扣至 0 即结束）+ 一段剧变伤害。
            // 首跳不传导：传导从第二次结算（DoT 节拍）开始。
            if (!coexist_before) {
                consume_electrocharged_pair(elem);
                // 触发瞬间立即产生一段剧变伤害，后续 DoT 每秒再触发
                ctx.deal_transformative(rule->result);
                if (elem.electrocharged_cooldown <= 0.0f) {
                    elem.electrocharged_cooldown = ElementReactionConst::EC_TICK_SECONDS;
                }
            }
            return;
        }

        // 冻结：水冰 1:1 消耗，冻元素量 = 2 × 消耗量，后手不残留
        if (rule->kind == ReactionKind::Freeze) {
            if (!elem.frozen.can_freeze) {
                // 不可冻结：按 1:1 消耗但不生成冻元素
                float consume_target = std::min(slot->gauge, remaining);
                slot->gauge -= consume_target;
                if (slot->gauge <= 0.0f) slot->clear();
                remaining -= consume_target;
                return;
            }
            float frozen_gain = std::min(slot->gauge, remaining);
            slot->gauge -= frozen_gain;
            add_frozen_gauge(
                elem, ElementReactionConst::FROZEN_GAUGE_SCALE * frozen_gain);
            ctx.record(ReactionType::Frozen);
            if (slot->gauge <= 0.0f) slot->clear();
            return;
        }

        // 普通反应：按规则比例消耗目标，并按反应类别统一结算
        consume_attached(ctx, *slot, *rule, remaining, swirl_bursts);
    }
    // 无规则匹配 / 余量用尽：后手元素不残留，直接丢弃
}

void ElementReactionSystem::queue_swirl_burst(
    std::vector<ReactionEventQueue::SwirlBurstFx>* bursts, Entity center, ReactionType rt,
    float aura_before, float anemo_before) const
{
    if (!bursts) return;

    // 盈额：附着量足够承受风的最大消耗，x 取风元素量；
    // 亏额：附着量不足，x 取反应前剩余附着量（即本次实际消耗量）。
    const ReactionRule* rule =
        find_rule(ElementType::Anemo, swirl_element(rt));
    const float gauge_cost = rule ? rule->gauge_cost : 0.5f;
    float x = (aura_before >= gauge_cost * anemo_before) ? anemo_before : aura_before;
    float spread_gauge = 1.25f * x + 0.95f;

    // 半径与 element 只依赖 reaction，收集阶段一并算好写入：本条记录同时成为 fx 输出，
    // settle 只消费 reaction / spread_gauge，不再回写 swirl_fx（避免遍历中修改 vector）。
    ReactionEventQueue::SwirlBurstFx burst;
    burst.center        = center;
    burst.reaction      = rt;
    burst.spread_gauge  = spread_gauge;
    burst.element       = swirl_element(rt);
    burst.damage_radius = SwirlRange::damage_radius_of(rt);
    burst.spread_radius = SwirlRange::SPREAD_RADIUS;
    bursts->push_back(burst);
}

// 函数功能：登记一个感电传导爆点（DoT 每成功一跳调用一次）。
// 参数：bursts — 本帧传导源列表，可为空
// 参数：center — 传导中心实体
// 返回值：无
void ElementReactionSystem::queue_electrocharged_burst(
    std::vector<ReactionEventQueue::ElectroChargedBurst>* bursts_queue, Entity center) const
{
    if (!bursts_queue) return;
    ReactionEventQueue::ElectroChargedBurst burst;
    burst.center = center;
    burst.radius = ElectroChargedConst::PROPAGATE_RADIUS;
    bursts_queue->push_back(burst);
}

// 函数功能：把本帧所有扩散源结算为范围伤害、元素传播与伤害后减抗。
// 参数：world — ECS 世界
// 参数：bursts — 本帧收集的扩散源
// 参数：enemies — 本帧敌人快照
// 参数：dq/rq — 伤害与反应事件队列
// 参数：em — 触发方元素精通
// 返回值：无
void ElementReactionSystem::settle_swirl_bursts(
    World& world, const std::vector<ReactionEventQueue::SwirlBurstFx>& bursts,
    const std::vector<Entity>& enemies, DamageQueue* dq, ReactionEventQueue* rq, float em) const
{
    if (bursts.empty()) return;

    // 快照：apply_swirl_spread 只修改元素组件与队列，不创建/销毁实体。
    for (const auto& burst : bursts) {
        Transform* center_t = world.get_component<Transform>(burst.center);
        if (!center_t) continue;

        const ElementType element = swirl_element(burst.reaction);
        if (element == ElementType::None) continue;

        // fx 字段已在收集阶段（queue_swirl_burst）填好，这里只做结算，不再回写 swirl_fx。
        // 半径与"是否造成范围伤害"同源：damage_radius 为 0 表示该反应只有传播（水扩散）。
        const bool  deals_damage = burst.damage_radius > 0.0f;
        const float base_damage  = deals_damage ? transformative_base_damage(burst.reaction, em) : 0.0f;

        for (Entity target : enemies) {
            if (target == burst.center || !world.is_alive(target)) continue;
            IdentityTag* id = world.get_component<IdentityTag>(target);
            if (!id || id->identity_type != Identity::Enemy) continue;

            Transform* target_t = world.get_component<Transform>(target);
            if (!target_t) continue;
            float dx = target_t->x - center_t->x;
            float dy = target_t->y - center_t->y;
            float dist_sq = dx * dx + dy * dy;
            RenderInfo* render = world.get_component<RenderInfo>(target);
            float radius = render ? render->radius : 0.0f;
            float damage_limit = burst.damage_radius + radius;
            float spread_limit = burst.spread_radius + radius;
            bool in_damage = deals_damage && dist_sq <= damage_limit * damage_limit;
            bool in_spread = dist_sq <= spread_limit * spread_limit;
            if (!in_damage && !in_spread) continue;

            ElementStatus* elem = world.get_component<ElementStatus>(target);
            if (!elem) continue;
            auto* ricd = world.get_component<TransformativeReactionICDStatus>(target);

            if (rq) {
                ReactionEventQueue::PendingShred pending;
                pending.target  = target;
                pending.element = element;
                rq->post_damage_shreds.push_back(pending);
            }

            SwirlSpread spread;
            spread.reaction      = burst.reaction;
            spread.base_damage   = base_damage;
            spread.spreads       = in_spread;
            spread.attach_params = get_params_by_gauge(burst.spread_gauge);

            HitContext ctx(world, target, *elem, dq, rq, ricd, em);
            apply_swirl_spread(ctx, spread);
        }
    }
}

// 函数功能：把本帧所有感电传导源结算为对半径内其他水附着敌人的一次剧变伤害（不附着、不扣量）。
// 参数：world — ECS 世界
// 参数：bursts — 本帧收集的感电传导源
// 参数：enemies — 本帧敌人快照
// 参数：dq — 伤害队列，可为空
// 参数：rq — 反应事件队列，可为空
// 参数：em — 触发方元素精通
// 返回值：无
void ElementReactionSystem::settle_electrocharged_bursts(
    World& world, const std::vector<ReactionEventQueue::ElectroChargedBurst>& bursts_queue,
    const std::vector<Entity>& enemies, DamageQueue* dq, ReactionEventQueue* rq,
    float em) const
{
    // 传导只写伤害/反应事件队列，不创建/销毁实体，也不改任何元素组件；快照安全。
    for (const auto& burst : bursts_queue) {
        Transform* center_t = world.get_component<Transform>(burst.center);
        if (!center_t) continue;

        for (Entity target : enemies) {
            if (target == burst.center || !world.is_alive(target)) continue;
            IdentityTag* id = world.get_component<IdentityTag>(target);
            if (!id || id->identity_type != Identity::Enemy) continue;

            // 水附着是传导的唯一前提（不看雷）；冻结目标不参与传导
            ElementStatus* elem = world.get_component<ElementStatus>(target);
            if (!elem || !elem->find_slot(ElementType::Hydro)) continue;
            if (elem->frozen.is_frozen) continue;

            Transform* target_t = world.get_component<Transform>(target);
            if (!target_t) continue;
            const float dx = target_t->x - center_t->x;
            const float dy = target_t->y - center_t->y;
            RenderInfo* render = world.get_component<RenderInfo>(target);
            const float radius = render ? render->radius : 0.0f;
            const float limit  = burst.radius + radius;
            if (dx * dx + dy * dy > limit * limit) continue;

            // 只伤害不附着：不调用 resolve_incoming / attach_element，新目标元素状态零变化，
            // 因此不会递归传导（链长恒为 1 跳）；0.5s 同目标限流由目标自身的剧变 ICD 完成。
            auto* ricd = world.get_component<TransformativeReactionICDStatus>(target);
            HitContext ctx(world, target, *elem, dq, rq, ricd, em);
            ctx.deal_transformative(ReactionType::ElectroCharged);
        }
    }
}

// =====================================================================
//  update()：主流水线
// =====================================================================
void ElementReactionSystem::update(World& world, float dt) {
    DamageQueue*         damage_queue   = world.get_component<DamageQueue>(0);
    ReactionEventQueue*  reaction_queue = world.get_component<ReactionEventQueue>(0);
    HitEventQueue*       hit_queue      = world.get_component<HitEventQueue>(0);

    // 玩家元素伤害加成 / 元素精通：直接读玩家 PlayerStats（buff 已就地写入）
    PlayerStats* player_ps         = player_stats(world);
    float        elem_dmg_mult     = player_ps ? player_ps->elem_dmg_mult     : 1.0f;
    float        elemental_mastery = player_ps ? player_ps->elemental_mastery : 2.0f;

    for (auto e : world.query<ElementStatus, ElementICDStatus, TransformativeReactionICDStatus>()) {
        auto* elem = world.get_component<ElementStatus>(e);
        auto* icd  = world.get_component<ElementICDStatus>(e);
        auto* reaction_icd = world.get_component<TransformativeReactionICDStatus>(e);
        
        if (!elem || !icd || !reaction_icd) continue;
        // 阶段 1：各冷却计时推进（先让时间流逝，边界帧的到期重置在本次判定前生效）
        icd_decay_tick(*icd, dt);
        transformative_icd_tick(*reaction_icd, dt);
        if (Resistance* resist = world.get_component<Resistance>(e)) resistance_tick(*resist, dt);

        // 阶段 2：读取本帧命中输入
        BulletHit hit = read_bullet_hit(world, hit_queue, e, *icd);

        // 阶段 3：每个附着槽独立自然衰减，以及冻元素结算
        decay_slots(*elem, dt);

        // 阶段 4：感电 1 秒共存 DoT 节拍（每跳成功后广播一次传导）
        tick_electrocharged_dot(world, *elem, dt, damage_queue, reaction_queue, reaction_icd,
                                e, elemental_mastery,
                                reaction_queue ? &reaction_queue->ec_fx : nullptr);

        // 阶段 5：解析本帧命中 + 直射/增幅伤害
        HitContext hit_ctx(world, e, *elem, damage_queue, reaction_queue, reaction_icd,
                           elemental_mastery);
        apply_bullet_hit(hit_ctx, hit, elem_dmg_mult,
                         reaction_queue ? &reaction_queue->swirl_fx : nullptr);

        // 末尾：清理归零的槽位与冻元素，并同步感电冷却
        finalize_element_status(*elem);
    }

    // 两种范围结算共用同一份敌人快照：只在真有爆点时才 query，避免每帧空跑。
    // 本系统内不创建/销毁敌人，快照在整个结算过程中有效。
    if (reaction_queue && (!reaction_queue->ec_fx.empty() || !reaction_queue->swirl_fx.empty())) {
        const std::vector<Entity> enemies =
            world.query<Transform, IdentityTag, ElementStatus>();

        // 感电传导先于扩散统一结算：两者各自独立（传导不附着），顺序只为结果可复现。
        // ec_fx / swirl_fx 由 OutputSystem 帧末清空，这里只消费不 clear。
        settle_electrocharged_bursts(world, reaction_queue->ec_fx, enemies, damage_queue,
                                     reaction_queue, elemental_mastery);
                                     
        settle_swirl_bursts(world, reaction_queue->swirl_fx, enemies, damage_queue,
                            reaction_queue, elemental_mastery);
    }

    // 传播可能在主循环之后消耗/清空其他目标的槽位，这里统一收尾。
    for (auto e : world.query<ElementStatus>()) {
        ElementStatus* elem = world.get_component<ElementStatus>(e);
        if (elem) finalize_element_status(*elem);
    }
}
