#include "ElementReactionSystem.h"
#include "../components/ElementICDStatus.h"
#include "../components/TransformativeReactionICDStatus.h"
#include "../components/ElementPayload.h"
#include "../components/Resistance.h"
#include "../components/PlayerStats.h"
#include "../components/IdentityTag.h"
#include "../components/singletonComponents/DamageQueue.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../gameplay/CrystalShardFactory.h"
#include <algorithm>
#include <utility>

namespace {

// 函数功能：同元素刷新——量取较大者，衰减速率保持首次附着时的值。
// 参数：slot — 已有的同元素附着槽
// 参数：strength — 本次附着强度
// 返回值：无
void refresh_same_element(ElementStatus::AttachedSlot& slot, ElementStrength strength) {
    ElementStrengthParams const& p = get_element_strength_params(strength);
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

void ElementReactionSystem::HitContext::deal_transformative(ReactionType rt) {
    if (!is_transformative_reaction(rt)) return;

    // 扩散：中心目标先减抗，再结算本次扩散伤害（原作时序）
    if (world) apply_swirl_res_shred(*world, target, rt);

    // 同一次命中内，同一剧变反应只结算一次伤害（附着量照常扣、反应事件照常记）：
    //   · 雷打"冻结+藏冰"：先消耗藏冰、余量再消耗冻元素，两段同为超导 → 只跳一次数字
    //   · 风打"冻结+藏冰"：藏冰与冻元素同为冰扩散 → 只跳一次数字
    //   · 风打"冻结+藏水"：水扩散与冰扩散是不同反应 → 各结算一次
    int idx = static_cast<int>(rt);
    if (idx > 0 && idx < 16) {
        uint16_t bit = static_cast<uint16_t>(1u << idx);
        if (transformative_settled & bit) return;
        transformative_settled |= bit;
    }

    // 剧变反应伤害 ICD：0.5s 内 超载/感电 1 次、超导/扩散 2 次。
    // 被拦截时反应照常发生（附着已扣、事件照记），只是不产生伤害。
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
            input.strength       = payload->strength;
        }
    }
    return input;
}

// 阶段 3：结算一次命中（附着/反应），末尾统一推送一次直射或增幅伤害
void ElementReactionSystem::apply_hit(
    World& world, Entity target, ElementStatus& elem, const HitInput& hit,
    DamageQueue* dq, ReactionEventQueue* rq, TransformativeReactionICDStatus* ricd,
    float em, float elem_mult) const
{
    if (hit.base_damage <= 0.0f) return;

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
    // 后手触发元素量：用 theoretical_gauge（不 ×0.8），全额参与反应
    // 0.8 附着损耗仅适用于先手附着（attach_element / 同元素刷新）
    const float trigger_gauge = get_element_strength_params(hit.strength).theoretical_gauge;

    if (elem.frozen.is_frozen && elem.frozen.gauge > 0.0f) {
        resolve_frozen_target(ctx, trigger, hit.strength, trigger_gauge);
    } else if (ElementStatus::AttachedSlot* same = elem.find_slot(trigger)) {
        // 同元素刷新（非共存）：刷新已有槽，绝不能写入第二槽
        refresh_same_element(*same, hit.strength);
    } else if (elem.attached_count() == 0) {
        // 无元素附着 → 直接附着（若可附着）
        if (is_attachable_element(trigger)) attach_element(elem, trigger, hit.strength);
    } else {
        resolve_attached_targets(ctx, trigger, hit.strength, trigger_gauge);
    }

    // —— 统一推送一次伤害事件 ——
    //   无反应：amount = base_damage
    //   增幅反应：amount = base_damage × 倍率 × elem_dmg_mult
    if (dq) {
        float amount = hit.base_damage * ctx.damage_mult;
        if (ctx.damage_reaction != ReactionType::None) amount *= elem_mult;
        push_damage(dq, target, amount, hit.damage_element, ctx.damage_reaction);
    }
}

// 冻结目标上的反应结算（藏元素优先，冻元素表现为冰）
void ElementReactionSystem::resolve_frozen_target(
    HitContext& ctx, ElementType trigger, ElementStrength strength, float trigger_gauge) const
{
    ElementStatus& elem = *ctx.elem;
    ElementStatus::AttachedSlot* hidden_hydro = elem.find_slot(ElementType::Hydro);
    ElementStatus::AttachedSlot* hidden_cryo  = elem.find_slot(ElementType::Cryo);
    float remaining = trigger_gauge;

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
            if (same) refresh_same_element(*same, strength);
            else      attach_element(elem, trigger, strength);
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
                float consume_target  = std::min(hidden->gauge, remaining * rule->gauge_cost);
                float consume_trigger = consume_target / rule->gauge_cost;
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
                elem.frozen.gauge -= consume_target;
                // 冻元素照常被消耗、反应照常记录；藏冰场景的伤害已由上一步结算 → 合并为一段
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
    HitContext& ctx, ElementType trigger, ElementStrength strength, float trigger_gauge) const
{
    ElementStatus& elem = *ctx.elem;
    ElementStatus::AttachedSlot* ordered[2] = {nullptr, nullptr};
    int   n         = build_priority_slots(elem, ordered);
    float remaining = trigger_gauge;

    for (int k = 0; k < n; ++k) {
        ElementStatus::AttachedSlot* slot = ordered[k];
        if (!slot || !slot->is_valid()) continue;
        const ReactionRule* rule = find_rule(trigger, slot->type);
        if (!rule) continue;

        // 感电：进入共存态 — 不消耗目标，把待处理元素写入第二槽
        if (rule->kind == ReactionKind::ElectroCharged) {
            if (elem.find_empty_slot()) attach_element(elem, trigger, strength);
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
        float       consume_target = std::min(slot->gauge, remaining * rule->gauge_cost);
        float       consume_trigger = consume_target / rule->gauge_cost;
        if (consume_trigger <= 0.0f) continue;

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
                  elemental_mastery, elem_dmg_mult);

        // 末尾：清理归零的槽位与冻元素，并同步感电冷却
        for (int i = 0; i < 2; ++i) {
            ElementStatus::AttachedSlot& s = elem->attached_slots[i];
            if (s.type != ElementType::None && s.gauge <= 0.0f) s.clear();
        }
        clear_frozen_if_empty(*elem);
        if (!elem->find_slot(ElementType::Hydro) || !elem->find_slot(ElementType::Electro)) {
            elem->electrocharged_cooldown = 0.0f;
        }
    }
}
