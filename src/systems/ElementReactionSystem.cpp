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
#include "../gameplay/CrystalShardFactory.h"
#include <algorithm>
#include <utility>

namespace {

namespace SwirlRange {
    constexpr float DAMAGE_RADIUS = 108.0f;  // 范围伤害约 3m（1m ≈ 36px）
    constexpr float SPREAD_RADIUS = 72.0f;  // 元素传播约 2m
}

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

// 函数功能：累加冻元素量并进入冻结态（量 = 2 × 本次消耗量）。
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
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& slot = elem.attached_slots[i];
        if (slot.type != ElementType::None && slot.gauge <= 0.0f) slot.clear();
    }
    clear_frozen_if_empty(elem);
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
    switch (rt) {
        case ReactionType::SwirlPyro:    elem = ElementType::Pyro;    break;
        case ReactionType::SwirlHydro:   elem = ElementType::Hydro;   break;
        case ReactionType::SwirlElectro: elem = ElementType::Electro; break;
        case ReactionType::SwirlCryo:    elem = ElementType::Cryo;    break;
        default: return;  // 非扩散反应不减抗
    }
    Resistance* res = world.get_component<Resistance>(target);
    if (!res) return;
    resistance_apply_shred(*res,
                           elem,
                           ResistanceConfig::SWIRL_SHRED_AMOUNT,
                           ResistanceConfig::SWIRL_SHRED_DURATION);
}

}  // namespace

// =====================================================================
//  HitContext：单次命中的结算辅助
// =====================================================================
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

bool ElementReactionSystem::HitContext::allow_swirl_base_damage(ReactionType rt) {
    // 藏元素与冻元素可能形成两个扩散源；扩散不做同命中去重，由每元素 ICD 限两段。
    return reaction_icd == nullptr || transformative_icd_allow(*reaction_icd, rt);
}

void ElementReactionSystem::HitContext::deal_transformative(ReactionType rt) {
    if (!is_transformative_reaction(rt)) return;

    // 扩散：中心目标先减抗，再结算本次扩散伤害（原作时序）
    const bool is_swirl = swirl_element(rt) != ElementType::None;
    if (world && is_swirl) apply_swirl_res_shred(*world, target, rt);

    // 非扩散反应在同一次命中内只结算一次伤害（藏元素 + 冻元素两段合并）。
    // 四种扩散分别走独立 ICD，允许 0.5s 内最多两段。
    if (!is_swirl) {
        int idx = static_cast<int>(rt);
        if (idx > 0 && idx < 16) {
            uint16_t bit = static_cast<uint16_t>(1u << idx);
            if (transformative_settled & bit) return;
            transformative_settled |= bit;
        }
    }

    // 剧变反应伤害 ICD：被拦截时反应照常发生（附着已扣、事件照记），只是不产生伤害。
    bool allowed = (reaction_icd == nullptr) || transformative_icd_allow(*reaction_icd, rt);
    float amount = 0.0f;
    if (allowed) {
        amount = transformative_base_damage(rt, elemental_mastery) * elem_dmg_mult;
        push_damage(damage_queue, target, amount, reaction_damage_element(rt), rt);
    }
    record(rt, reaction_damage_element(rt), amount);
}

// =====================================================================
//  构造函数：注册所有元素反应规则（规则内容见 ElementReactionRules.h）
// =====================================================================
ElementReactionSystem::ElementReactionSystem() {
    auto add_rule = [this](ElementType trigger, ElementType target, ReactionType result,
                           ReactionKind kind, ElementType damage_element,
                           float gauge_cost, float amplifier, float base_damage) {
        ReactionRule rule;
        rule.result         = result;
        rule.kind           = kind;
        rule.damage_element = damage_element;
        rule.gauge_cost     = gauge_cost;
        rule.amplifier      = amplifier;
        rule.base_damage    = base_damage;
        m_rule_map.insert_or_assign(std::make_pair(trigger, target), rule);
    };
    auto amplify = [&](ElementType trigger, ElementType target, ReactionType result,
                       float gauge_cost, float mult) {
        add_rule(trigger, target, result, ReactionKind::Amplify, ElementType::None,
                 gauge_cost, mult, 0.0f);
    };
    auto transformative = [&](ElementType trigger, ElementType target, ReactionType result,
                              ElementType damage_element, float gauge_cost, float base_damage) {
        add_rule(trigger, target, result, ReactionKind::Transformative, damage_element,
                 gauge_cost, 1.0f, base_damage);
    };
    auto simple = [&](ElementType trigger, ElementType target, ReactionType result,
                      ReactionKind kind, float gauge_cost) {
        add_rule(trigger, target, result, kind, ElementType::None, gauge_cost, 1.0f, 0.0f);
    };

    // 增幅：蒸发 / 融化（克制方向 ×2.0，被克方向 ×1.5）
    amplify(ElementType::Hydro, ElementType::Pyro,  ReactionType::Vaporize,        2.0f, 2.0f);
    amplify(ElementType::Pyro,  ElementType::Hydro, ReactionType::ReverseVaporize, 0.5f, 1.5f);
    amplify(ElementType::Pyro,  ElementType::Cryo,  ReactionType::Melt,            2.0f, 2.0f);
    amplify(ElementType::Cryo,  ElementType::Pyro,  ReactionType::ReverseMelt,     0.5f, 1.5f);

    // 超载（对等 1:1，剧变火伤）
    transformative(ElementType::Pyro,    ElementType::Electro, ReactionType::Overload,
              ElementType::Pyro, 1.0f, TransformativeBase::OVERLOAD);
    transformative(ElementType::Electro, ElementType::Pyro,    ReactionType::Overload,
              ElementType::Pyro, 1.0f, TransformativeBase::OVERLOAD);

    // 感电（水↔雷）→ 进入共存态：不立即扣量，新元素写入第二槽，
    // 实际消耗由每秒一次的 DoT 统一处理（各扣 0.4）
    simple(ElementType::Electro, ElementType::Hydro,   ReactionType::ElectroCharged,
           ReactionKind::ElectroCharged, 1.0f);
    simple(ElementType::Hydro,   ElementType::Electro, ReactionType::ElectroCharged,
           ReactionKind::ElectroCharged, 1.0f);

    // 冻结（1:1 消耗，生成 2 × 消耗量的冻元素）
    simple(ElementType::Cryo,  ElementType::Hydro, ReactionType::Frozen,
           ReactionKind::Freeze, 1.0f);
    simple(ElementType::Hydro, ElementType::Cryo,  ReactionType::Frozen,
           ReactionKind::Freeze, 1.0f);

    // 超导（对等 1:1，剧变冰伤）
    transformative(ElementType::Cryo,    ElementType::Electro, ReactionType::Superconduct,
              ElementType::Cryo, 1.0f, TransformativeBase::SUPERCONDUCT);
    transformative(ElementType::Electro, ElementType::Cryo,    ReactionType::Superconduct,
              ElementType::Cryo, 1.0f, TransformativeBase::SUPERCONDUCT);

    // 扩散（风 × 4）：消耗比 2:1（1 点风消耗 0.5 点目标），风量决定能否链式双扩散
    transformative(ElementType::Anemo, ElementType::Pyro,    ReactionType::SwirlPyro,
              ElementType::Pyro, 0.5f, TransformativeBase::SWIRL);
    transformative(ElementType::Anemo, ElementType::Hydro,   ReactionType::SwirlHydro,
              ElementType::Hydro, 0.5f, TransformativeBase::SWIRL);
    transformative(ElementType::Anemo, ElementType::Electro, ReactionType::SwirlElectro,
              ElementType::Electro, 0.5f, TransformativeBase::SWIRL);
    transformative(ElementType::Anemo, ElementType::Cryo,    ReactionType::SwirlCryo,
              ElementType::Cryo, 0.5f, TransformativeBase::SWIRL);

    // 结晶（岩 × 4）：单向，产出对应元素晶片
    simple(ElementType::Geo, ElementType::Pyro,    ReactionType::Crystallize,
           ReactionKind::Crystallize, 0.5f);
    simple(ElementType::Geo, ElementType::Hydro,   ReactionType::Crystallize,
           ReactionKind::Crystallize, 0.5f);
    simple(ElementType::Geo, ElementType::Electro, ReactionType::Crystallize,
           ReactionKind::Crystallize, 0.5f);
    simple(ElementType::Geo, ElementType::Cryo,    ReactionType::Crystallize,
           ReactionKind::Crystallize, 0.5f);
}

// 基于 myUnorderedMap 的 O(1) 查表
const ReactionRule* ElementReactionSystem::find_rule(
    ElementType trigger, ElementType target) const
{
    auto* p = m_rule_map.find(std::make_pair(trigger, target));
    return p ? &p->second : nullptr;
}

// 阶段 1：每个附着槽独立自然衰减 + 冻元素动态衰减
void ElementReactionSystem::decay_slots(ElementStatus& elem, float dt) const {
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& s = elem.attached_slots[i];
        if (!s.is_valid()) continue;
        // 兜底：风/岩绝不能作为附着光环，发现立即清除
        if (!is_attachable_element(s.type)) { s.clear(); continue; }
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

// 阶段 2：感电 DoT 1 秒节拍（水-0.4、雷-0.4，写反应事件 + 剧变伤害）
void ElementReactionSystem::tick_electrocharged_dot(
    World& world, ElementStatus& elem, float dt, DamageQueue* dq, ReactionEventQueue* rq,
    TransformativeReactionICDStatus* ricd, Entity target, float em, float elem_mult) const
{
    ElementStatus::AttachedSlot* hydro = elem.find_slot(ElementType::Hydro);
    ElementStatus::AttachedSlot* elec  = elem.find_slot(ElementType::Electro);
    if (!hydro || !elec) {
        elem.electrocharged_cooldown = 0.0f;  // 未在共存态
        return;
    }
    if (elem.electrocharged_cooldown <= 0.0f) {
        elem.electrocharged_cooldown = ElementReactionConst::EC_TICK_SECONDS;  // 刚进入共存
    }
    elem.electrocharged_cooldown -= dt;

    HitContext ctx;
    ctx.system            = this;
    ctx.world             = &world;
    ctx.target            = target;
    ctx.elem              = &elem;
    ctx.damage_queue      = dq;
    ctx.reaction_queue    = rq;
    ctx.reaction_icd      = ricd;
    ctx.elemental_mastery = em;
    ctx.elem_dmg_mult     = elem_mult;

    while (elem.electrocharged_cooldown <= 0.0f && hydro->is_valid() && elec->is_valid()) {
        // 一次 DoT 结算：双方各扣 0.4
        hydro->gauge = std::max(0.0f, hydro->gauge - ElementReactionConst::EC_CONSUME_PER_TICK);
        elec->gauge  = std::max(0.0f, elec->gauge  - ElementReactionConst::EC_CONSUME_PER_TICK);
        // 每一跳都是独立结算：清空"同命中同反应去重"标记（大 dt 时一帧可能连跳多拍）
        ctx.transformative_settled = 0;
        ctx.deal_transformative(ReactionType::ElectroCharged);
        elem.electrocharged_cooldown += ElementReactionConst::EC_TICK_SECONDS;
        if (hydro->gauge <= 0.0f) hydro->clear();
        if (elec->gauge  <= 0.0f) elec->clear();
    }
    if (!elem.find_slot(ElementType::Hydro) || !elem.find_slot(ElementType::Electro)) {
        elem.electrocharged_cooldown = 0.0f;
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

// 阶段 3：读取本帧命中输入（只有 ICD 放行时才记录附着元素）
ElementReactionSystem::HitInput ElementReactionSystem::read_hit_input(
    World& world, HitEventQueue* hits, Entity target, ElementICDStatus& icd) const
{
    HitInput input;
    if (!hits) return input;
    for (const auto& ev : hits->events) {
        if (ev.type != HitEventQueue::Type::BulletHitEnemy) continue;  // 只处理子弹命中敌人
        if (ev.victim != target) continue;
        ElementPayload* payload = world.get_component<ElementPayload>(ev.aggressor);
        if (!payload) continue;
        input.base_damage    = payload->base_damage;
        input.damage_element = payload->element;  // ICD 只限制附着，不改变本次伤害的元素类型
        if (icd_hit_allowed(icd, payload->element, payload->strength)) {
            input.attach_element = payload->element;
            input.trigger_params = get_element_strength_params(payload->strength);
        }
    }
    return input;
}

// 阶段 3：结算一次命中（附着/反应），末尾统一推送一次直射或增幅伤害
void ElementReactionSystem::apply_hit(
    World& world, Entity target, ElementStatus& elem, const HitInput& hit,
    DamageQueue* dq, ReactionEventQueue* rq, TransformativeReactionICDStatus* ricd,
    float em, float elem_mult, std::vector<SwirlBurst>* swirl_bursts) const
{
    const bool is_swirl_base = hit.base_reaction != ReactionType::None;
    if (hit.base_damage <= 0.0f && hit.attach_element == ElementType::None && !is_swirl_base) return;

    HitContext ctx;
    ctx.system            = this;
    ctx.world             = &world;
    ctx.target            = target;
    ctx.elem              = &elem;
    ctx.damage_queue      = dq;
    ctx.reaction_queue    = rq;
    ctx.reaction_icd      = ricd;
    ctx.elemental_mastery = em;
    ctx.elem_dmg_mult     = elem_mult;

    const ElementType trigger = hit.attach_element;
    // 后手元素量使用 theoretical_gauge（不 ×0.8）；0.8 附着税仅在成为光环时扣除。
    if (trigger != ElementType::None) {
        if (elem.frozen.is_frozen && elem.frozen.gauge > 0.0f) {
            resolve_frozen_target(ctx, trigger, hit.trigger_params, swirl_bursts);
        } else if (elem.attached_count() == 1 && elem.find_slot(trigger)) {
            // 单元素同属性：刷新；共存时同属性仍需走反应优先级（如传播水进入水雷感电）
            refresh_same_element(*elem.find_slot(trigger), hit.trigger_params);
        } else if (elem.attached_count() == 0) {
            if (is_attachable_element(trigger)) {
                attach_element_with_params(elem, trigger, hit.trigger_params);
            }
        } else {
            resolve_attached_targets(ctx, trigger, hit.trigger_params, swirl_bursts);
        }
    }

    if (is_swirl_base) {
        // 范围扩散基底：增幅直接乘到这段伤害上；剧变二次伤害已由 resolve_* 另行入队。
        bool allowed = hit.base_damage > 0.0f && ctx.allow_swirl_base_damage(hit.base_reaction);
        float amount = 0.0f;
        if (allowed && hit.base_damage > 0.0f) {
            amount = hit.base_damage * ctx.damage_mult * elem_mult;
            push_damage(dq, target, amount, hit.damage_element, hit.base_reaction);
        }
        ctx.record(hit.base_reaction, hit.damage_element, amount);
        return;
    }

    // 普通命中：无反应 amount=base_damage；增幅反应 amount=base_damage×倍率×元素增伤。
    if (dq && hit.base_damage > 0.0f) {
        float amount = hit.base_damage * ctx.damage_mult;
        if (ctx.damage_reaction != ReactionType::None) amount *= elem_mult;
        push_damage(dq, target, amount, hit.damage_element, ctx.damage_reaction);
    }
}

// 冻结目标上的反应结算（藏元素优先，冻元素表现为冰）
void ElementReactionSystem::resolve_frozen_target(
    HitContext& ctx, ElementType trigger, const ElementStrengthParams& params,
    std::vector<SwirlBurst>* swirl_bursts) const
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
            add_frozen_gauge(elem, ElementReactionConst::FROZEN_GAUGE_SCALE * react);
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

        if (hidden_cryo && can_consume(remaining, rule->gauge_cost)) {
            float consume_target  = std::min(hidden_cryo->gauge, remaining * rule->gauge_cost);
            float consume_trigger = consume_target / rule->gauge_cost;
            hidden_cryo->gauge -= consume_target;
            if (hidden_cryo->gauge <= 0.0f) hidden_cryo->clear();
            remaining -= consume_trigger;
            ctx.record(rule->result);
            if (rule->kind == ReactionKind::Amplify) {
                ctx.damage_mult     = rule->amplifier;
                ctx.damage_reaction = rule->result;
            }
            ctx.deal_transformative(rule->result);
        }
        if (elem.frozen.gauge > 0.0f && can_consume(remaining, rule->gauge_cost)) {
            float consume_target = std::min(elem.frozen.gauge, remaining * rule->gauge_cost);
            if (consume_target > 0.0f) {
                elem.frozen.gauge -= consume_target;
                ctx.record(rule->result);
                if (rule->kind == ReactionKind::Amplify) {
                    ctx.damage_mult     = rule->amplifier;
                    ctx.damage_reaction = rule->result;
                }
                ctx.deal_transformative(rule->result);
                clear_frozen_if_empty(elem);
            }
        }
        return;
    }

    // —— 风：先扩散藏元素，余下风量再扩散冻元素（冻表现为冰） ——
    //   藏水场景：水扩散 + 冰扩散是两种不同反应，各自独立结算两段伤害；
    //   藏冰场景：藏冰与冻元素同为冰扩散，由 deal_transformative 的同反应去重合并为一段。
    if (trigger == ElementType::Anemo) {
        ElementStatus::AttachedSlot* hidden = hidden_hydro ? hidden_hydro : hidden_cryo;
        if (hidden) {
            const ReactionRule* rule = find_rule(ElementType::Anemo, hidden->type);
            if (rule && can_consume(remaining, rule->gauge_cost)) {
                const float aura_before = hidden->gauge;
                const float anemo_before = remaining;
                float consume_target  = std::min(hidden->gauge, remaining * rule->gauge_cost);
                float consume_trigger = consume_target / rule->gauge_cost;
                queue_swirl_burst(swirl_bursts, ctx.target, rule->result,
                                  aura_before, anemo_before);
                hidden->gauge -= consume_target;
                if (hidden->gauge <= 0.0f) hidden->clear();
                remaining -= consume_trigger;
                ctx.record(rule->result);
                ctx.deal_transformative(rule->result);
            }
        }
        const ReactionRule* frozen_rule = find_rule(ElementType::Anemo, ElementType::Cryo);
        if (frozen_rule && elem.frozen.gauge > 0.0f && can_consume(remaining, frozen_rule->gauge_cost)) {
            float consume_target = std::min(elem.frozen.gauge, remaining * frozen_rule->gauge_cost);
            if (consume_target > 0.0f) {
                queue_swirl_burst(swirl_bursts, ctx.target, ReactionType::SwirlCryo,
                                  elem.frozen.gauge, remaining);
                elem.frozen.gauge -= consume_target;
                ctx.record(ReactionType::SwirlCryo);
                ctx.deal_transformative(ReactionType::SwirlCryo);
                clear_frozen_if_empty(elem);
            }
        }
        return;
    }

    // —— 岩：简化口径 A ——
    //   原神中岩打冻结会触发碎冰（本项目未实现），且冻元素本身不参与结晶。
    //   这里取最接近的简化：岩不与冻元素反应，只有藏元素参与结晶。
    if (trigger == ElementType::Geo) {
        ElementStatus::AttachedSlot* hidden = hidden_hydro ? hidden_hydro : hidden_cryo;
        if (!hidden) return;
        const ReactionRule* rule = find_rule(ElementType::Geo, hidden->type);
        if (!rule || !can_consume(remaining, rule->gauge_cost)) return;

        ElementType shard_element = hidden->type;
        float consume_target = std::min(hidden->gauge, remaining * rule->gauge_cost);
        hidden->gauge -= consume_target;
        if (hidden->gauge <= 0.0f) hidden->clear();
        ctx.record(ReactionType::Crystallize, ElementType::None, 0.0f, shard_element);
        spawn_crystal_shard(*ctx.world, ctx.target, shard_element);
    }
}

// 普通附着目标上的反应结算（单元素或水雷共存）
void ElementReactionSystem::resolve_attached_targets(
    HitContext& ctx, ElementType trigger, const ElementStrengthParams& params,
    std::vector<SwirlBurst>* swirl_bursts) const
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

        // 感电：进入共存态 — 不消耗目标，把待处理元素写入第二槽
        if (rule->kind == ReactionKind::ElectroCharged) {
            // 双槽共存时没有空槽：刷新本次触发元素槽，避免传播的大量元素被直接丢弃。
            if (ElementStatus::AttachedSlot* same = elem.find_slot(trigger)) {
                refresh_same_element(*same, params);
            } else if (elem.find_empty_slot()) {
                attach_element_with_params(elem, trigger, params);
            }
            ctx.record(rule->result);
            // 触发瞬间立即产生一段剧变伤害，后续 DoT 每秒再触发
            ctx.deal_transformative(rule->result);
            if (elem.electrocharged_cooldown <= 0.0f) {
                elem.electrocharged_cooldown = ElementReactionConst::EC_TICK_SECONDS;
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
            add_frozen_gauge(elem, ElementReactionConst::FROZEN_GAUGE_SCALE * frozen_gain);
            ctx.record(ReactionType::Frozen);
            if (slot->gauge <= 0.0f) slot->clear();
            return;
        }

        // 普通反应：按规则比例消耗目标
        if (!can_consume(remaining, rule->gauge_cost)) continue;
        ElementType target_type    = slot->type;
        const float aura_before    = slot->gauge;
        const float anemo_before   = remaining;
        float       consume_target = std::min(slot->gauge, remaining * rule->gauge_cost);
        float       consume_trigger = consume_target / rule->gauge_cost;
        if (consume_trigger <= 0.0f) continue;

        if (swirl_element(rule->result) != ElementType::None) {
            queue_swirl_burst(swirl_bursts, ctx.target, rule->result,
                              aura_before, anemo_before);
        }

        slot->gauge -= consume_target;
        if (slot->gauge <= 0.0f) slot->clear();
        remaining -= consume_trigger;

        if (rule->kind == ReactionKind::Crystallize) {
            ctx.record(rule->result, ElementType::None, 0.0f, target_type);
            spawn_crystal_shard(*ctx.world, ctx.target, target_type);
        } else {
            ctx.record(rule->result);
        }

        if (rule->kind == ReactionKind::Amplify) {
            ctx.damage_mult     = rule->amplifier;
            ctx.damage_reaction = rule->result;
        }
        ctx.deal_transformative(rule->result);
    }
    // 无规则匹配 / 余量用尽：后手元素不残留，直接丢弃
}

void ElementReactionSystem::queue_swirl_burst(
    std::vector<SwirlBurst>* bursts, Entity center, ReactionType rt,
    float aura_before, float anemo_before) const
{
    if (!bursts) return;

    // 盈额：附着量足够承受风的最大消耗，x 取风元素量；
    // 亏额：附着量不足，x 取反应前剩余附着量（即本次实际消耗量）。
    const ReactionRule* rule = find_rule(ElementType::Anemo, swirl_element(rt));
    const float gauge_cost = rule ? rule->gauge_cost : 0.5f;
    float x = (aura_before >= gauge_cost * anemo_before) ? anemo_before : aura_before;
    float spread_gauge = 1.25f * x + 0.95f;

    SwirlBurst burst;
    burst.center       = center;
    burst.reaction     = rt;
    burst.spread_gauge = spread_gauge;
    bursts->push_back(burst);
}

void ElementReactionSystem::settle_swirl_bursts(
    World& world, const std::vector<SwirlBurst>& bursts,
    DamageQueue* dq, ReactionEventQueue* rq, float em, float elem_mult) const
{
    if (bursts.empty()) return;

    // 快照：apply_hit 只修改元素组件与队列，不创建/销毁实体。
    const auto enemies = world.query<Transform, IdentityTag, ElementStatus>();
    for (const SwirlBurst& burst : bursts) {
        Transform* center_t = world.get_component<Transform>(burst.center);
        if (!center_t) continue;

        const ElementType element = swirl_element(burst.reaction);
        if (element == ElementType::None) continue;
        const bool hydro = burst.reaction == ReactionType::SwirlHydro;

        // 登记一个扩散爆点：客户端据此画出伤害圈与传播圈，便于观察 AoE 范围。
        if (rq) {
            ReactionEventQueue::SwirlBurstFx fx;
            fx.center        = burst.center;
            fx.element       = element;
            fx.damage_radius = hydro ? 0.0f : SwirlRange::DAMAGE_RADIUS;
            fx.spread_radius = SwirlRange::SPREAD_RADIUS;
            rq->swirl_fx.push_back(fx);
        }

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
            float damage_limit = SwirlRange::DAMAGE_RADIUS + radius;
            float spread_limit = SwirlRange::SPREAD_RADIUS + radius;
            bool in_damage = !hydro && dist_sq <= damage_limit * damage_limit;
            bool in_spread = dist_sq <= spread_limit * spread_limit;
            if (!in_damage && !in_spread) continue;

            ElementStatus* elem = world.get_component<ElementStatus>(target);
            auto* ricd = world.get_component<TransformativeReactionICDStatus>(target);
            if (!elem) continue;

            HitInput input;
            input.damage_element = element;
            input.base_reaction  = burst.reaction;
            input.trigger_params = get_params_by_gauge(burst.spread_gauge);
            input.base_damage = transformative_base_damage(burst.reaction, em);
            if (in_spread) input.attach_element = element;
            if (hydro) input.base_damage = 0.0f;  // 水扩散只传播与减抗，不伤害周围目标
            if (rq) {
                ReactionEventQueue::PendingShred pending;
                pending.target  = target;
                pending.element = element;
                rq->post_damage_shreds.push_back(pending);
            }

            apply_hit(world, target, *elem, input, dq, rq, ricd, em, elem_mult, nullptr);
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

    // 玩家反应伤害倍率 / 元素精通：直接读玩家 PlayerStats（buff 已就地写入）
    float elem_dmg_mult     = 1.0f;
    float elemental_mastery = 2.0f;
    for (auto e : world.query<PlayerStats, IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (!id || id->identity_type != Identity::Player) continue;
        PlayerStats* ps = world.get_component<PlayerStats>(e);
        if (ps) {
            elem_dmg_mult     = ps->elem_dmg_mult;
            elemental_mastery = ps->elemental_mastery;
        }
        break;
    }

    std::vector<SwirlBurst> swirl_bursts;
    for (auto e : world.query<ElementStatus, ElementICDStatus>()) {
        auto* elem = world.get_component<ElementStatus>(e);
        auto* icd  = world.get_component<ElementICDStatus>(e);
        if (!elem || !icd) continue;
        auto* reaction_icd = world.get_component<TransformativeReactionICDStatus>(e);

        // 阶段 0：读取本帧命中输入（必须在 ICD 计时推进之前，先判定再衰减）
        HitInput hit = read_hit_input(world, hit_queue, e, *icd);

        // 阶段 0.5：各冷却计时推进
        icd_decay_tick(*icd, dt);
        if (reaction_icd) transformative_icd_tick(*reaction_icd, dt);
        if (Resistance* resist = world.get_component<Resistance>(e)) resistance_tick(*resist, dt);

        // 阶段 1：每个附着槽独立自然衰减
        decay_slots(*elem, dt);

        // 阶段 2：感电 1 秒共存 DoT 节拍
        tick_electrocharged_dot(world, *elem, dt, damage_queue, reaction_queue, reaction_icd,
                                e, elemental_mastery, elem_dmg_mult);

        // 阶段 3：解析本帧命中 + 直射/增幅伤害
        apply_hit(world, e, *elem, hit, damage_queue, reaction_queue, reaction_icd,
                  elemental_mastery, elem_dmg_mult, &swirl_bursts);

        // 末尾：清理归零的槽位与冻元素，并同步感电冷却
        finalize_element_status(*elem);
    }

    // 所有子弹命中处理完后再统一扩散，避免敌人遍历顺序影响结果或在遍历中修改其他目标。
    settle_swirl_bursts(world, swirl_bursts, damage_queue, reaction_queue,
                        elemental_mastery, elem_dmg_mult);

    // 传播可能在主循环之后消耗/清空其他目标的槽位，这里统一收尾。
    for (auto e : world.query<ElementStatus>()) {
        ElementStatus* elem = world.get_component<ElementStatus>(e);
        if (elem) finalize_element_status(*elem);
    }
}
