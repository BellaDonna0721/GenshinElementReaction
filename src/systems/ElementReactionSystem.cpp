// ElementReactionSystem：元素附着/衰减/反应解析（四阶段：ICD → 附着衰减 → 感电 DoT → 命中结算）；
// 只写 DamageQueue，伤害由 DamageSystem 统一结算。
#include "ElementReactionSystem.h"
#include "../components/ElementICDStatus.h"
#include "../components/Transform.h"
#include "../components/SphereCollider.h"
#include "../components/RenderInfo.h"
#include "../components/Lifetime.h"
#include "../components/IdentityTag.h"
#include "../components/ShieldPickup.h"
#include "../components/ElementPayload.h"
#include "../components/Resistance.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/DamageQueue.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/BuffRegistry.h"
#include "../utils/Random.h"
#include <cstdio>
#include <utility>
#include <cmath>
#include <numbers>

// 函数功能：取增幅反应（蒸发/融化）的伤害倍率。
// 参数：rt — 反应类型
// 返回值：倍率；非增幅反应返回 0
static float get_amplifying_multiplier(ReactionType rt) {
    switch (rt) {
        case ReactionType::Vaporize:        return 2.0f;  // 水打火
        case ReactionType::ReverseVaporize: return 1.5f;  // 火打水
        case ReactionType::Melt:            return 2.0f;  // 火打冰
        case ReactionType::ReverseMelt:     return 1.5f;  // 冰打火
        default:                            return 0.0f;  // 非增幅反应
    }
}

// 函数功能：取剧变反应伤害系数（伤害 = 元素精通 × 系数，与子弹基础伤害无关）。
// 参数：rt — 反应类型
// 返回值：系数；非剧变反应返回 0
static float get_transformative_coefficient(ReactionType rt) {
    switch (rt) {
        case ReactionType::Overload:       return 2.0f;
        case ReactionType::ElectroCharged: return 1.2f;
        case ReactionType::Superconduct:   return 1.0f;
        case ReactionType::SwirlPyro:
        case ReactionType::SwirlHydro:
        case ReactionType::SwirlElectro:
        case ReactionType::SwirlCryo:      return 1.2f;
        default:                           return 0.0f;
    }
}

// 函数功能：取剧变反应飘字颜色对应的元素。
// 参数：rt — 反应类型
// 返回值：元素类型；非剧变反应返回 None
static ElementType get_transformative_damage_element(ReactionType rt) {
    switch (rt) {
        case ReactionType::Overload:       return ElementType::Pyro;
        case ReactionType::ElectroCharged: return ElementType::Electro;
        case ReactionType::Superconduct:   return ElementType::Cryo;
        case ReactionType::SwirlPyro:      return ElementType::Pyro;
        case ReactionType::SwirlHydro:     return ElementType::Hydro;
        case ReactionType::SwirlElectro:   return ElementType::Electro;
        case ReactionType::SwirlCryo:      return ElementType::Cryo;
        default:                           return ElementType::None;
    }
}

// 函数功能：对扩散反应的目标施加对应元素的减抗（翠绿之影 4 件套模型）。
// 参数：world — ECS 世界
// 参数：target — 承受扩散的目标
// 参数：rt — 反应类型（仅扩散反应生效，其余直接忽略）
// 返回值：无
static void apply_swirl_res_shred(World& world, Entity target, ReactionType rt) {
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

// 函数功能：向 DamageQueue 写入一段剧变反应伤害事件。
// 参数：dq — 伤害队列（可为 nullptr）
// 参数：target — 承受伤害的实体
// 参数：rt — 反应类型
// 参数：em — 元素精通
// 返回值：无
static void push_transformative_damage(DamageQueue* dq, Entity target, ReactionType rt, float em) {
    if (!dq) return;
    float coeff = get_transformative_coefficient(rt);
    if (coeff <= 0.0f) return;
    DamageQueue::DamageEvent ev;
    ev.target   = target;
    ev.source   = INVALID_ENTITY;  // 剧变反应伤害：玩家发起，无敌人来源
    ev.amount   = em * coeff;
    ev.element  = get_transformative_damage_element(rt);
    ev.reaction = rt;
    dq->events.push_back(ev);
}

// 函数功能：在目标附近生成结晶护盾晶片（存活 10s，场上最多 3 个，超出销毁最早生成的）。
// 参数：world — ECS 世界
// 参数：target — 产生反应的目标
// 参数：reacted_element — 参与反应的元素
// 返回值：无
static void spawn_crystallize_shard(World& world, Entity target, ElementType reacted_element) {
    Transform* tt = world.get_component<Transform>(target);
    if (!tt) return;

    // 场上晶片上限 3：超过则销毁最早生成的（remaining 最小 = 生成最早）
    std::vector<Entity> shards;
    for (auto e : world.query<IdentityTag, Lifetime>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Pickup) {
            if (world.has_component<ShieldPickup>(e)) shards.push_back(e);
        }
    }
    while (shards.size() >= 3) {
        // 找到 remaining 最小的（最早生成的）
        Entity oldest = shards[0];
        float min_rem = world.get_component<Lifetime>(oldest)->remaining;
        for (size_t i = 1; i < shards.size(); ++i) {
            float r = world.get_component<Lifetime>(shards[i])->remaining;
            if (r < min_rem) { min_rem = r; oldest = shards[i]; }
        }
        world.destroy_entity(oldest);
        // 从列表移除后重新统计
        shards.clear();
        for (auto e : world.query<IdentityTag, Lifetime>()) {
            auto* id = world.get_component<IdentityTag>(e);
            if (id && id->identity_type == Identity::Pickup) {
                if (world.has_component<ShieldPickup>(e)) shards.push_back(e);
            }
        }
    }

    // 创建晶片实体
    Entity shard = world.create_entity();

    // 位置：目标周围随机方向偏移
    float angle = game_random::range(0.0f, std::numbers::pi_v<float> * 2.0f);
    float offset = 35.0f;  // 偏移距离（敌人半径 + 晶片半径 + 余量）
    Transform t;
    t.x = tt->x + std::cos(angle) * offset;
    t.y = tt->y + std::sin(angle) * offset;
    world.add_component<Transform>(shard, t);

    SphereCollider col;
    col.radius = 8.0f;
    world.add_component<SphereCollider>(shard, col);

    // 土黄色（岩元素色）
    RenderInfo ri;
    ri.radius = 8.0f;
    ri.color_r = 200;
    ri.color_g = 170;
    ri.color_b = 80;
    ri.color_a = 255;
    world.add_component<RenderInfo>(shard, ri);

    Lifetime lt;
    lt.remaining = 10.0f;  // 10 秒后消失
    world.add_component<Lifetime>(shard, lt);

    IdentityTag id;
    id.identity_type = Identity::Pickup;
    world.add_component<IdentityTag>(shard, id);

    ShieldPickup sp;
    sp.layers = 1;
    sp.element = reacted_element;
    world.add_component<ShieldPickup>(shard, sp);
}

// 函数功能：注册所有元素反应规则。
// 参数：无
// 返回值：无
ElementReactionSystem::ElementReactionSystem() {
    // 注册一条规则到 m_rule_map（同键覆盖）。
    auto add_rule = [this](
        ElementType trigger, ElementType target, ReactionType result,
        bool consumes_target, bool consumes_trigger, float target_cost_per_trigger
    ) {
        ReactionRule rule;
        rule.trigger               = trigger;
        rule.target                = target;
        rule.result                = result;
        rule.consumes_target       = consumes_target;
        rule.consumes_trigger      = consumes_trigger;
        rule.target_cost_per_trigger = target_cost_per_trigger;
        m_rule_map.insert_or_assign(
            std::make_pair(trigger, target),
            rule
        );
    };

    // 蒸发
    add_rule(ElementType::Hydro,  ElementType::Pyro,   ReactionType::Vaporize,         true,true, 2.0f);
    add_rule(ElementType::Pyro,   ElementType::Hydro,  ReactionType::ReverseVaporize,  true,true, 0.5f);
    // 融化
    add_rule(ElementType::Pyro,   ElementType::Cryo,   ReactionType::Melt,             true,true, 2.0f);
    add_rule(ElementType::Cryo,   ElementType::Pyro,   ReactionType::ReverseMelt,      true,true, 0.5f);
    // 超载
    add_rule(ElementType::Pyro,   ElementType::Electro,ReactionType::Overload,         true,true, 1.0f);
    add_rule(ElementType::Electro,ElementType::Pyro,   ReactionType::Overload,         true,true, 1.0f);

    // 感电反应（水↔雷）→ 进入共存态
    // consumes_target/trigger 均 false：不立即扣量，目标保留原光环，新元素写入第二槽；
    // 实际消耗量由后续每秒 DoT 循环统一处理（每次各扣 0.4）。
    add_rule(ElementType::Electro, ElementType::Hydro,  ReactionType::ElectroCharged,  false,false, 1.0f);
    add_rule(ElementType::Hydro,   ElementType::Electro,ReactionType::ElectroCharged,  false,false, 1.0f);

    // 冻结
    add_rule(ElementType::Cryo,   ElementType::Hydro,  ReactionType::Frozen,           true,true, 1.0f);
    add_rule(ElementType::Hydro,  ElementType::Cryo,   ReactionType::Frozen,           true,true, 1.0f);
    // 超导
    add_rule(ElementType::Cryo,   ElementType::Electro,ReactionType::Superconduct,     true,true, 1.0f);
    add_rule(ElementType::Electro,ElementType::Cryo,   ReactionType::Superconduct,     true,true, 1.0f);
    // 扩散（风 × 4，每种元素一个独立 SwirlXxx → 位掩码可同时标记多个）
    // 消耗比例 2:1（风:目标）：1 单位风消耗 0.5 单位目标元素
    // 关键：consumes_trigger = false → 触发方（Anemo）不被按比例扣除 remaining，
    //       这样水雷共存目标先 k=0 扩散雷后，仍有足够 remaining 继续 k=1 扩散水，
    //       最终两个扩散都会被 mark_reaction → 同时飘字"雷扩散 + 水扩散"。
    add_rule(ElementType::Anemo,  ElementType::Pyro,   ReactionType::SwirlPyro,        true,false, 0.5f);
    add_rule(ElementType::Anemo,  ElementType::Hydro,  ReactionType::SwirlHydro,       true,false, 0.5f);
    add_rule(ElementType::Anemo,  ElementType::Electro,ReactionType::SwirlElectro,     true,false, 0.5f);
    add_rule(ElementType::Anemo,  ElementType::Cryo,   ReactionType::SwirlCryo,        true,false, 0.5f);
    // 结晶（岩 × 4）
    add_rule(ElementType::Geo,    ElementType::Pyro,   ReactionType::Crystallize,      true,true, 0.5f);
    add_rule(ElementType::Geo,    ElementType::Hydro,  ReactionType::Crystallize,      true,true, 0.5f);
    add_rule(ElementType::Geo,    ElementType::Electro,ReactionType::Crystallize,      true,true, 0.5f);
    add_rule(ElementType::Geo,    ElementType::Cryo,   ReactionType::Crystallize,      true,true, 0.5f);
}

// 函数功能：查反应规则表。
// 参数：trigger — 触发元素
// 参数：target — 目标附着元素
// 返回值：命中的规则指针；未命中返回 nullptr
const ReactionRule* ElementReactionSystem::find_rule(
    ElementType trigger, ElementType target) const
{
    auto* p = m_rule_map.find(std::make_pair(trigger, target));
    return p ? &p->second : nullptr;
}

// 函数功能：阶段 1：各附着槽独立自然衰减，并处理冻元素的动态衰减。
// 参数：elem — 目标元素状态
// 参数：dt — 帧时间（秒）
// 返回值：无
void ElementReactionSystem::decay_slots(ElementStatus& elem, float dt) {
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& s = elem.attached_slots[i];
        if (!s.is_valid()) continue;
        // 兜底：风/岩绝不能作为附着光环，发现立即清除
        if (!is_attachable_element(s.type)) { s.clear(); continue; }
        s.duration -= dt;
        s.gauge    -= s.decay_rate * dt;
        if (s.gauge <= 0.0f || s.duration <= 0.0f) {
            s.clear();
        }
    }

    // 冻元素衰减
    // 冻结中：初始 0.4/s，每秒 +0.1（递增衰减）
    // 解除后：每秒 -0.2 回归 0.4（为下一次冻结的初始速率做准备）
    ElementStatus::FrozenState& fz = elem.frozen;
    if (fz.is_frozen) {
        fz.gauge -= fz.decay_rate * dt;
        fz.decay_timer += dt;
        while (fz.decay_timer >= 1.0f) {
            fz.decay_rate += 0.1f;
            fz.decay_timer -= 1.0f;
        }
        if (fz.gauge <= 0.0f) {
            fz.gauge = 0.0f;
            fz.initial_gauge = 0.0f;
            fz.is_frozen = false;
        }
    } else if (fz.decay_rate > 0.4f) {
        // 解除冻结后，衰减速率逐步回归初始值 0.4
        fz.decay_timer += dt;
        while (fz.decay_timer >= 1.0f && fz.decay_rate > 0.4f) {
            fz.decay_rate = std::max(0.4f, fz.decay_rate - 0.2f);
            fz.decay_timer -= 1.0f;
        }
    }
}

// 函数功能：阶段 2：感电 1 秒 DoT 节拍，双方各扣 0.4 并写脉冲反应标签 + 剧变伤害。
// 参数：elem — 目标元素状态
// 参数：dt — 帧时间（秒）
// 参数：dq — 伤害队列
// 参数：entity — 承受伤害的实体
// 参数：em — 元素精通
// 返回值：无
void ElementReactionSystem::tick_electrocharged_dot(ElementStatus& elem, float dt, DamageQueue* dq, Entity entity, float em) {
    ElementStatus::AttachedSlot* h = elem.find_slot(ElementType::Hydro);
    ElementStatus::AttachedSlot* elec = elem.find_slot(ElementType::Electro);
    if (!h || !elec) {
        // 未在共存态 → 冷却清零
        elem.electrocharged_cooldown = 0.0f;
        return;
    }
    if (elem.electrocharged_cooldown <= 0.0f) {
        // 刚进入共存的第一帧 → 启动冷却
        elem.electrocharged_cooldown = 1.0f;
    }
    elem.electrocharged_cooldown -= dt;
    while (elem.electrocharged_cooldown <= 0.0f && h->is_valid() && elec->is_valid()) {
        // 一次 DoT 结算：双方各扣 0.4
        h->gauge = std::max(0.0f, h->gauge - 0.4f);
        elec->gauge = std::max(0.0f, elec->gauge - 0.4f);
        // 写入感电脉冲（位掩码 OR；同帧若同时发生其他新元素反应不再互相覆盖）
        elem.mark_reaction(ReactionType::ElectroCharged);
        // 剧变伤害：每次感电 DoT 结算产生一段（感电系数 1.2）
        push_transformative_damage(dq, entity, ReactionType::ElectroCharged, em);
        // duration 由自然衰减阶段同步处理，此处只以 gauge 为权威
        elem.electrocharged_cooldown += 1.0f;
        if (h->gauge <= 0.0f) h->clear();
        if (elec->gauge <= 0.0f) elec->clear();
    }
    // 任一共存槽在本次结算中被清空 → 感电退出共存态，冷却复位
    if (!h->is_valid() || !elec->is_valid()) elem.electrocharged_cooldown = 0.0f;
}

// 函数功能：构建反应优先级队列：雷优先，其余按槽序（水雷共存先反应雷，余量再反应水）。
// 参数：elem — 目标元素状态
// 参数：ordered_out — 输出槽指针数组（容量 2）
// 返回值：有效槽数量
int ElementReactionSystem::build_priority_slots(ElementStatus& elem, ElementStatus::AttachedSlot** ordered_out) {
    int n = 0;
    // 雷元素优先
    if (auto* s = elem.find_slot(ElementType::Electro)) ordered_out[n++] = s;
    for (int i = 0; i < 2; ++i) {
        ElementStatus::AttachedSlot& s = elem.attached_slots[i];
        if (!s.is_valid()) continue;
        if (s.type == ElementType::Electro) continue; // 已优先加入
        ordered_out[n++] = &s;
    }
    return n;
}

// 函数功能：四阶段主流水线：ICD 衰减 → 附着衰减 → 感电 DoT → 命中反应结算。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒）
// 返回值：无
void ElementReactionSystem::update(World& world, float dt) {
    // 全局伤害队列（挂 Entity 0）：增幅反应触发时写入反应伤害事件
    DamageQueue* dmg_queue = world.get_component<DamageQueue>(0);

    // 玩家反应伤害倍率 / 元素精通：直接读玩家 PlayerStats（buff 已就地写入），无中间缓存
    float elem_dmg_mult = 1.0f;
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

    // 命中输入（伤害元素/附着元素/强度/基础伤害）在单帧内用局部变量承载：
    //   hit_damage_element 每次命中都记录（不受 ICD 限制，用于抗性乘区与飘字颜色）；
    //   hit_attach_element / hit_strength 仅在 ICD 放行时记录（用于附着/反应判定）。
    //   此时子弹尚未归池（归池由 OutputSystem 在流水线末尾完成），可安全读取 payload。
    HitEventQueue* hit_queue = world.get_component<HitEventQueue>(0);

    // 对所有带 ElementStatus + ElementICDStatus 的实体生效（玩家/敌人统一处理）。
    for (auto e : world.query<ElementStatus, ElementICDStatus>()) {
        auto* elem = world.get_component<ElementStatus>(e);
        auto* icd  = world.get_component<ElementICDStatus>(e);
        if (!elem || !icd) continue;

        // 消费本实体的子弹命中事件（命中输入只在本次迭代内使用，无需写入组件）
        ElementType     hit_damage_element = ElementType::None;      // 本次伤害元素（不受 ICD 限制）
        ElementType     hit_attach_element = ElementType::None;      // 本次附着元素（仅 ICD 放行时记录）
        ElementStrength hit_strength       = ElementStrength::Weak;  // 本次附着强度（仅 ICD 放行时记录）
        float           hit_base_damage    = 0.0f;                   // 本次命中基础伤害
        if (hit_queue) {
            for (const auto& ev : hit_queue->events) {
                if (ev.type != HitEventQueue::Type::BulletHitEnemy) continue;  // 只处理子弹命中敌人
                if (ev.victim != e) continue;
                ElementPayload* payload = world.get_component<ElementPayload>(ev.aggressor);
                if (!payload) continue;
                hit_base_damage    = payload->base_damage;
                hit_damage_element = payload->element;  // ICD 只限制附着，不改变本次伤害的元素类型
                if (icd_hit_allowed(*icd, payload->element, payload->strength)) {
                    hit_attach_element = payload->element;
                    hit_strength       = payload->strength;
                }
            }
        }

        // 阶段 0：ICD 计时器每帧衰减（到点强制刷新计数）
        icd_decay_tick(*icd, dt);

        // 阶段 0.5：扩散减抗计时递减（先推进旧状态，再处理本帧新命中）
        if (Resistance* resist = world.get_component<Resistance>(e)) {
            resistance_tick(*resist, dt);
        }

        // 阶段 1：每个附着槽独立自然衰减
        decay_slots(*elem, dt);

        // 阶段 2：感电 1 秒共存 DoT 节拍
        tick_electrocharged_dot(*elem, dt, dmg_queue, e, elemental_mastery);

        // 阶段 3：解析本帧命中输入 + 直射伤害
        //   注意：hit_base_damage / hit_damage_element 每次命中都记录（不受 ICD 限制），
        //         hit_attach_element 仅在 ICD 通过时记录。
        //   结算规则：触发增幅反应 → damage_mult = 反应倍率；否则 → 1.0（直射）。
        //   最终统一推送一次 base_damage × damage_mult，保证每次命中只产生一个飘字。
        if (hit_base_damage > 0.0f) {
            ElementType pending_T = hit_attach_element;
            ElementStrength pending_S = hit_strength;
            // 后手触发元素量：用 theoretical_gauge（不 ×0.8），全额参与反应
            // 0.8 附着损耗仅适用于先手附着（attach_element / 同元素刷新），不适用于后手触发
            float trigger_gauge = get_element_strength_params(pending_S).theoretical_gauge;

            // 伤害倍率：默认 1.0（直射伤害），触发增幅反应时覆盖为对应倍率
            float damage_mult = 1.0f;
            ReactionType damage_reaction = ReactionType::None;  // 记录实际触发的反应类型

            // 冻结状态下的反应优先级（冻元素视为冰）：
            // 冻元素表现为冰附着，反应优先级不同于普通附着：
            //   水/冰：有对立藏元素 → 1:1 反应生成冻元素(2×量)，后手不残留；
            //          无对立藏元素 → 不与冻反应，附着为藏元素（同元素刷新）
            //   火/雷：藏冰优先与藏冰反应，余量再与冻反应；藏水/无藏直接与冻反应
            //   风：冻冰共存只扩散冰；冻水共存扩散冰(冻)+水
            if (elem->frozen.is_frozen && elem->frozen.gauge > 0.0f) {
                ElementStatus::AttachedSlot* hidden_hydro = elem->find_slot(ElementType::Hydro);
                ElementStatus::AttachedSlot* hidden_cryo  = elem->find_slot(ElementType::Cryo);
                float remaining = trigger_gauge;
                // 单次命中内，同一 ReactionType 的剧变伤害只结算一次：
                //   规律——一次命中只判定一次反应，因此即使先后消耗了藏冰与冻元素，
                //   超导/冰扩散等同反应剧变伤害也只跳一次数字。
                //   按 ReactionType 去重：藏水→SwirlHydro 与 冻→SwirlCryo 是不同反应，各自仍会结算。
                uint16_t transformative_once_mask = 0;
                auto push_transformative_once = [&](ReactionType rt) {
                    int idx = static_cast<int>(rt);
                    if (idx <= 0 || idx >= 16) return;

                    // 已结算过，直接返回
                    if (transformative_once_mask & (1u << idx)) return;
                    // 标记已结算
                    transformative_once_mask |= (1u << idx);
                    // 扩散：中心目标先减抗，再结算本次扩散伤害（原作时序）
                    apply_swirl_res_shred(world, e, rt);
                    push_transformative_damage(dmg_queue, e, rt, elemental_mastery);
                };

                if (pending_T == ElementType::Hydro || pending_T == ElementType::Cryo) {
                    // 水/冰打冻结目标：
                    //   有对立藏元素 → 1:1 反应生成冻元素（2× 消耗量），后手余量不残留
                    //   无对立藏元素 → 水/冰不与冻反应，附着为藏元素（同元素则刷新）
                    ElementStatus::AttachedSlot* opposite = (pending_T == ElementType::Hydro) ? hidden_cryo : hidden_hydro;
                    if (opposite) {
                        float react = std::min(opposite->gauge, remaining);
                        opposite->gauge -= react;
                        remaining -= react;
                        elem->frozen.gauge += 2.0f * react;  // 冻元素量 = 2 × 消耗量
                        elem->frozen.initial_gauge = std::max(elem->frozen.initial_gauge, elem->frozen.gauge);
                        if (opposite->gauge <= 0.0f) opposite->clear();
                        elem->mark_reaction(ReactionType::Frozen);
                        remaining = 0.0f;  // 后手不残留
                    } else {
                        // 无对立藏元素：水/冰不与冻反应，附着为藏元素
                        ElementStatus::AttachedSlot* same = (pending_T == ElementType::Hydro) ? hidden_hydro : hidden_cryo;
                        if (same) {
                            // 同元素刷新：量取较大者，衰减速率不变
                            ElementStrengthParams const& p = get_element_strength_params(pending_S);
                            if (p.actual_gauge > same->gauge) {
                                same->gauge         = p.actual_gauge;
                                same->initial_gauge = p.actual_gauge;
                            }
                            if (same->decay_rate > 0.0f) {
                                same->duration = same->gauge / same->decay_rate;
                            }
                        } else {
                            attach_element(*elem, pending_T, pending_S);
                        }
                        remaining = 0.0f;
                    }
                } else if (pending_T == ElementType::Pyro || pending_T == ElementType::Electro) {
                    // 火/雷打冻结目标：藏冰优先，再冻元素
                    if (hidden_cryo) {
                        const ReactionRule* rule = find_rule(pending_T, ElementType::Cryo);
                        if (rule) {
                            float cost = rule->target_cost_per_trigger;
                            float consume_target = std::min(hidden_cryo->gauge, remaining * cost);
                            float consume_trigger = (cost > 0.0f) ? consume_target / cost : 0.0f;
                            if (consume_trigger > 0.0f) {
                                hidden_cryo->gauge -= consume_target;
                                if (hidden_cryo->gauge <= 0.0f) hidden_cryo->clear();
                                remaining -= consume_trigger;
                                elem->mark_reaction(rule->result);
                                float mult = get_amplifying_multiplier(rule->result);
                                if (mult > 0.0f) { damage_mult = mult; damage_reaction = rule->result; }
                                // 剧变反应（雷打冰→超导）额外伤害（同反应一帧只结算一次）
                                push_transformative_once(rule->result);
                            }
                        }
                    }
                    // 余量与冻元素反应（冻元素视为冰）
                    if (remaining > 0.001f) {
                        const ReactionRule* rule = find_rule(pending_T, ElementType::Cryo);
                        if (rule) {
                            float cost = rule->target_cost_per_trigger;
                            float consume_target = std::min(elem->frozen.gauge, remaining * cost);
                            float consume_trigger = (cost > 0.0f) ? consume_target / cost : 0.0f;
                            if (consume_trigger > 0.0f) {
                                elem->frozen.gauge -= consume_target;
                                remaining -= consume_trigger;
                                elem->mark_reaction(rule->result);
                                float mult = get_amplifying_multiplier(rule->result);
                                if (mult > 0.0f) { damage_mult = mult; damage_reaction = rule->result; }
                                // 剧变反应（雷打冻→超导）额外伤害（同反应一帧只结算一次）
                                push_transformative_once(rule->result);
                                if (elem->frozen.gauge <= 0.0f) {
                                    elem->frozen.gauge = 0.0f;
                                    elem->frozen.initial_gauge = 0.0f;
                                    elem->frozen.is_frozen = false;
                                }
                            }
                        }
                    }
                } else if (pending_T == ElementType::Anemo) {
                    // 风扩散（规律二 + 规律四）：
                    //   风优先反应藏元素，再反应冻元素
                    //  先反应藏元素时，不足的量由冻元素补充——即风在藏/冻之间
                    //     按消耗比（风:目标 = 2:1，cost = target_cost_per_trigger = 0.5）分摊：
                    //     consume_trigger = consume_target / cost，扣减 remaining 后余量再扩散冻元素。
                    //   风自身不可附着，最终不残留（remaining 末尾置 0）。

                    // 1. 先扩散藏元素（藏水或藏冰）
                    ElementStatus::AttachedSlot* hidden = hidden_hydro ? hidden_hydro : hidden_cryo;
                    if (hidden) {
                        const ReactionRule* rule = find_rule(ElementType::Anemo, hidden->type);
                        if (rule) {
                            float cost = rule->target_cost_per_trigger;
                            float consume_target = std::min(hidden->gauge, remaining * cost);
                            float consume_trigger = (cost > 0.0f) ? consume_target / cost : 0.0f;
                            if (consume_trigger > 0.0f) {
                                hidden->gauge -= consume_target;
                                if (hidden->gauge <= 0.0f) hidden->clear();
                                remaining -= consume_trigger;  
                                elem->mark_reaction(rule->result);
                                // 扩散剧变伤害（同反应一帧只结算一次：如藏冰与冻同为冰扩散只跳一次）
                                push_transformative_once(rule->result);
                            }
                        }
                    }

                    // 2. 再扩散冻元素（表现为冰）
                    if (elem->frozen.gauge > 0.0f) {
                        const ReactionRule* rule = find_rule(ElementType::Anemo, ElementType::Cryo);
                        if (rule) {
                            float cost = rule->target_cost_per_trigger;
                            float consume_target = std::min(elem->frozen.gauge, remaining * cost);
                            if (consume_target > 0.0f) {
                                elem->frozen.gauge -= consume_target;
                                elem->mark_reaction(ReactionType::SwirlCryo);
                                // 扩散剧变伤害（同反应一帧只结算一次：如藏冰与冻同为冰扩散只跳一次）
                                push_transformative_once(ReactionType::SwirlCryo);
                                if (elem->frozen.gauge <= 0.0f) {
                                    elem->frozen.gauge = 0.0f;
                                    elem->frozen.initial_gauge = 0.0f;
                                    elem->frozen.is_frozen = false;
                                }
                            }
                        }
                    }

                    remaining = 0.0f;  // 风后手不残留
                } else if (pending_T == ElementType::Geo) {
                    // 岩结晶：与冻元素（冰）结晶
                    const ReactionRule* rule = find_rule(ElementType::Geo, ElementType::Cryo);
                    if (rule) {
                        float consume_target = std::min(elem->frozen.gauge, remaining);
                        elem->frozen.gauge -= consume_target;
                        remaining -= consume_target;
                        elem->mark_reaction(ReactionType::Crystallize);
                        spawn_crystallize_shard(world, e, ElementType::Cryo);
                        if (elem->frozen.gauge <= 0.0f) {
                            elem->frozen.gauge = 0.0f;
                            elem->frozen.initial_gauge = 0.0f;
                            elem->frozen.is_frozen = false;
                        }
                    }
                }
                // 未消耗完的触发元素不残留
                (void)remaining;
            } else if (ElementStatus::AttachedSlot* s = elem->find_slot(pending_T)) {
                // 同元素刷新（非共存）：命中相同元素必须刷新已有槽，绝不能写入第二槽
                // 规则：量取较大者（补充量 <= 剩余量时不更新）；但更新量不改变主元素的衰减速度，
                //       decay_rate 保持首次附着时的值，仅反算 duration 使 gauge == decay_rate×duration 恒成立。
                ElementStrengthParams const& p = get_element_strength_params(pending_S);
                // 量：二者选其多（补充量 > 剩余量才更新）
                if (p.actual_gauge > s->gauge) {
                    s->gauge         = p.actual_gauge;
                    s->initial_gauge = p.actual_gauge;   // UI 基线同步刷新为新量
                }
                // 衰减速度：保持主元素（首次附着）的 decay_rate 不变
                // 仅重算 duration 以维持 gauge == decay_rate × duration 不变量
                if (s->decay_rate > 0.0f) {
                    s->duration = s->gauge / s->decay_rate;
                }
                // 同元素刷新：无反应，damage_mult 保持 1.0
            } else {
                int attached = elem->attached_count();

                if (attached == 0) {
                    // 3-A 无元素附着 → 直接附着（若可附着）
                    if (is_attachable_element(pending_T)) {
                        attach_element(*elem, pending_T, pending_S);
                    }
                    // 首次附着：无反应，damage_mult 保持 1.0
                } else {
                    // 3-C 通用：单元素或共存目标 + 任意触发元素
                    ElementStatus::AttachedSlot* ordered[2] = {nullptr, nullptr};
                    int n = build_priority_slots(*elem, ordered);
                    float remaining = trigger_gauge;

                    for (int k = 0; k < n && remaining > 0.001f; ++k) {
                        ElementStatus::AttachedSlot* s = ordered[k];
                        if (!s || !s->is_valid()) continue;
                        const ReactionRule* rule = find_rule(pending_T, s->type);
                        if (!rule) continue;

                        // 感电分支：共存模式 — 不消耗目标，把待处理元素写入第二槽
                        if (rule->result == ReactionType::ElectroCharged) {
                            if (elem->find_empty_slot()) {
                                attach_element(*elem, pending_T, pending_S);
                            }
                            elem->mark_reaction(rule->result);
                            // 感电触发瞬间立即产生一段剧变伤害（与超载/超导一致），后续 DoT 每秒再触发
                            push_transformative_damage(dmg_queue, e, ReactionType::ElectroCharged, elemental_mastery);
                            // 首次建立感电时启动 DoT 计时
                            if (elem->electrocharged_cooldown <= 0.0f)
                                elem->electrocharged_cooldown = 1.0f;
                            remaining = 0.0f;
                            break;
                        }

                        // 冻结分支：水冰 1:1 消耗生成冻元素，冻元素量 = 2 × 消耗量，剩余成为藏元素
                        if (rule->result == ReactionType::Frozen) {
                            if (!elem->frozen.can_freeze) {
                                // 不可冻结：冻元素立即消失，水冰按 1:1 消耗但不生成冻
                                float cost = 1.0f;
                                float consume_target = std::min(s->gauge, remaining * cost);
                                float consume_trigger = consume_target / cost;
                                s->gauge -= consume_target;
                                if (s->gauge <= 0.0f) s->clear();
                                remaining -= consume_trigger;
                            } else {
                                // 1:1 消耗生成冻元素，冻元素量 = 2 × 消耗量（原神原版规则）
                                float frozen_gain = std::min(s->gauge, remaining);
                                s->gauge -= frozen_gain;
                                remaining -= frozen_gain;
                                elem->frozen.gauge += 2.0f * frozen_gain;
                                elem->frozen.initial_gauge = std::max(elem->frozen.initial_gauge, elem->frozen.gauge);
                                elem->frozen.is_frozen = true;
                                elem->mark_reaction(ReactionType::Frozen);
                                // 目标槽被完全消耗 → 清除；否则剩余成为藏元素（保留在槽中）
                                if (s->gauge <= 0.0f) s->clear();
                                // 后手余量也不残留
                                remaining = 0.0f;
                            }
                            break;
                        }

                        // 普通反应：按比例消耗目标
                        float cost = rule->target_cost_per_trigger;
                        float max_target_from_trigger = remaining * cost;
                        float consume_target = std::min(s->gauge, max_target_from_trigger);
                        float consume_trigger = (cost > 0.0f) ? consume_target / cost : 0.0f;

                        if (consume_trigger > 0.0f) {
                            if (rule->consumes_target) {
                                s->gauge -= consume_target;
                                if (s->gauge <= 0.0f) s->clear();
                            }
                            remaining -= consume_trigger;
                            elem->mark_reaction(rule->result);

                            // 结晶反应：在目标周围生成护盾晶片
                            if (rule->result == ReactionType::Crystallize) {
                                spawn_crystallize_shard(world, e, s->type);
                            }

                            // 增幅反应：记录倍率（蒸发/融化），最终伤害 = base_damage × mult
                            float mult = get_amplifying_multiplier(rule->result);
                            if (mult > 0.0f) {
                                damage_mult = mult;
                                damage_reaction = rule->result;
                            }

                            // 剧变反应：额外一段伤害，仅取决于精通（与 base_damage 无关）
                            // 扩散：中心目标先减抗，再结算本次扩散伤害（原作时序）
                            apply_swirl_res_shred(world, e, rule->result);
                            push_transformative_damage(dmg_queue, e, rule->result, elemental_mastery);
                        }
                    }
                    // 无规则匹配：已有附着光环 + 待处理元素不反应 → 直接丢弃触发元素
                    // 共存只允许水+雷（已在上方感电分支处理）。
                }
            }

            // 统一推送一次伤害事件：
            //   无反应：amount = base_damage × 1.0
            //   增幅反应：amount = base_damage × mult × elem_dmg_mult
            //   保证每次命中只产生一个伤害飘字
            if (dmg_queue && hit_base_damage > 0.0f) {
                float amount = hit_base_damage * damage_mult;
                // 触发了反应才应用元素反应伤害增益
                if (damage_reaction != ReactionType::None) amount *= elem_dmg_mult;
                DamageQueue::DamageEvent rev;
                rev.target   = e;
                rev.source   = INVALID_ENTITY;  // 直射/增幅伤害：玩家发起，无敌人来源
                rev.amount   = amount;
                rev.element  = hit_damage_element;
                rev.reaction = damage_reaction;
                dmg_queue->events.push_back(rev);
            }
        }

        // 末尾：最终槽清理（量为0或时长为0 → 清空类型）
        for (int i = 0; i < 2; ++i) {
            ElementStatus::AttachedSlot& s = elem->attached_slots[i];
            if (s.type != ElementType::None && (s.gauge <= 0.0f || s.duration <= 0.0f)) {
                s.clear();
            }
        }
        // 任一槽位消失 → 感电冷却清零
        if (!elem->find_slot(ElementType::Hydro) || !elem->find_slot(ElementType::Electro)) {
            elem->electrocharged_cooldown = 0.0f;
        }
    }
}
