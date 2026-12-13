#include "DamageSystem.h"
#include "../components/Health.h"
#include "../components/Transform.h"
#include "../components/IdentityTag.h"
#include "../components/EnemyAI.h"
#include "../components/ElementStatus.h"
#include "../components/Resistance.h"
#include "../components/AttackCooldown.h"
#include "../components/ElementPayload.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/DamageQueue.h"
#include "../components/singletonComponents/DamageNumberQueue.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/EnemyManager.h"
#include "../utils/ElementColor.h"
#include "../utils/ElementReactionRules.h"
#include <vector>
#include <cmath>

// 函数功能：结算 DamageQueue 中的全部伤害（护盾/无敌帧/扣血/飘字），并销毁本帧死亡敌人。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒），用于无敌帧递减
// 返回值：无
void DamageSystem::update(World& world, float dt) {
    // 取出全局伤害队列（挂在 Entity 0 单例上）
    DamageQueue* queue = world.get_component<DamageQueue>(0);
    if (!queue) return;

    DamageNumberQueue* num_queue = world.get_component<DamageNumberQueue>(0);
    GameState* gs = world.get_component<GameState>(0);

    // 帧首清空上一帧飘字（wasm_api 直接读此 vector，由写入方管理生命周期）
    if (num_queue) num_queue->numbers.clear();

    // 本帧死亡的敌人（帧末统一销毁，避免遍历中删实体）
    std::vector<Entity> dead_enemies;

    // 先递减所有玩家的无敌帧（玩家通常只有一个）
    for (auto e : world.query<Health, IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) {
            Health* php = world.get_component<Health>(e);
            if (php && php->invincible_timer > 0.0f) {
                php->invincible_timer -= dt;
            }
        }
    }

    // 敌人接触玩家：CollisionSystem 已写入 EnemyTouchPlayer 事实，这里只在冷却就绪时
    // 写 DamageQueue 并重置敌人冷却，不再重做距离检测。
    HitEventQueue* hit_queue = world.get_component<HitEventQueue>(0);
    Entity player = INVALID_ENTITY;
    for (auto e : world.query<Transform, Health, IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) { player = e; break; }
    }
    PlayerStats* player_ps = (player != INVALID_ENTITY) ? world.get_component<PlayerStats>(player) : nullptr;
    if (hit_queue && player != INVALID_ENTITY) {
        Health* php = world.get_component<Health>(player);
        if (php && php->invincible_timer <= 0.0f) {
            for (const auto& ev : hit_queue->events) {
                if (ev.type != HitEventQueue::Type::EnemyTouchPlayer) continue;
                EnemyAI* eai = world.get_component<EnemyAI>(ev.aggressor);
                AttackCooldown* ecd = world.get_component<AttackCooldown>(ev.aggressor);
                if (!eai || !ecd || !ecd->is_ready()) continue;

                DamageQueue::DamageEvent dev;
                dev.target   = ev.victim;     // 玩家
                dev.source   = ev.aggressor;  // 发起接触的敌人
                dev.amount   = eai->attack_power;
                dev.element  = ElementType::None;
                dev.reaction = ReactionType::None;
                queue->events.push_back(dev);

                ecd->remaining = ecd->duration;  // 重置攻击冷却
                break;  // 一帧只受一次接触伤害
            }
        }

        // 敌方子弹命中玩家：读子弹载荷伤害写入 DamageQueue。
        // 无敌帧 / 护盾 / 飘字 / 死亡判定由下方 DamageQueue 统一循环复用处理，此处只入队。
        for (const auto& ev : hit_queue->events) {
            if (ev.type != HitEventQueue::Type::BulletHitPlayer) continue;
            ElementPayload* payload = world.get_component<ElementPayload>(ev.aggressor);
            if (!payload) continue;

            DamageQueue::DamageEvent dev;
            dev.target   = ev.victim;     // 玩家
            dev.source   = ev.aggressor;  // 命中的子弹
            dev.amount   = payload->base_damage;
            dev.element  = payload->element;
            dev.reaction = ReactionType::None;
            queue->events.push_back(dev);
        }
    }

    // 周围目标的扩散减抗必须等本帧所有伤害结算完再提交；水扩散没有伤害事件时也要生效。
    auto submit_post_damage_shreds = [&]() {
        auto* reaction_queue = world.get_component<ReactionEventQueue>(0);
        if (!reaction_queue) return;
        for (const auto& pending : reaction_queue->post_damage_shreds) {
            if (!world.is_alive(pending.target)) continue;
            Resistance* resist = world.get_component<Resistance>(pending.target);
            if (!resist) continue;
            resistance_apply_shred(*resist, pending.element,
                                   ResistanceConfig::SWIRL_SHRED_AMOUNT,
                                   ResistanceConfig::SWIRL_SHRED_DURATION);
        }
        reaction_queue->post_damage_shreds.clear();
    };

    if (queue->events.empty()) {
        submit_post_damage_shreds();
        return;
    }

    for (const auto& ev : queue->events) {
        if (!world.is_alive(ev.target)) continue;

        Health* hp = world.get_component<Health>(ev.target);
        if (!hp) continue;

        // 本帧已被前序事件打死：跳过后续伤害，避免重复加分与过量飘字
        if (hp->is_dead()) continue;

        // 冻结敌人不造成任何伤害（来源为敌人且处于冻结状态）
        if (ev.source != INVALID_ENTITY && world.is_alive(ev.source)) {
            IdentityTag* src_id = world.get_component<IdentityTag>(ev.source);
            if (src_id && src_id->identity_type == Identity::Enemy) {
                ElementStatus* src_es = world.get_component<ElementStatus>(ev.source);
                if (src_es && src_es->frozen.is_frozen) continue;
            }
        }

        // 玩家在无敌帧内，跳过此伤害
        IdentityTag* id = world.get_component<IdentityTag>(ev.target);
        if (id && id->identity_type == Identity::Player && hp->invincible_timer > 0.0f) {
            continue;
        }

        // 护盾优先抵挡（玩家）
        if (id && id->identity_type == Identity::Player && player_ps && player_ps->shield_count > 0) {
            player_ps->shield_count--;
            // 产生飘字提示护盾抵挡
            if (num_queue) {
                Transform* t = world.get_component<Transform>(ev.target);
                if (t) {
                    DamageNumberQueue::DamageNumber dn;
                    dn.x = t->x;
                    dn.y = t->y;
                    dn.amount = 0;  // 0 表示护盾抵挡
                    dn.r = 180; dn.g = 200; dn.b = 255;
                    num_queue->numbers.push_back(dn);
                }
            }
            continue;
        }

        // 中心目标的扩散减抗已在反应结算前施加；周围目标的减抗在本循环结束后才提交，
        // 因此周围目标的本次范围扩散及二次反应伤害仍使用旧抗性。
        const Resistance* resist = world.get_component<Resistance>(ev.target);
        float final_damage = ev.amount * compute_resistance_multiplier(resist, ev.element);

        // 扣血
        hp->current_hp -= final_damage;

        // 玩家受击后启动 0.5s 无敌帧（统一在此设置）
        if (id && id->identity_type == Identity::Player) {
            hp->invincible_timer = 0.5f;
        }

        // 产生伤害飘字（元素色 + 整数）
        Transform* t = world.get_component<Transform>(ev.target);
        if (num_queue && t) {
            ElementColor c = get_element_color(ev.element);
            DamageNumberQueue::DamageNumber dn;
            dn.x = t->x;
            dn.y = t->y;
            dn.amount = static_cast<int>(std::round(final_damage));
            dn.r = c.r;
            dn.g = c.g;
            dn.b = c.b;
            // 剧变反应伤害标记为 1（前端小字号右侧显示）；分类查 ElementReactionRules 的静态表
            dn.is_transformative = is_transformative_reaction(ev.reaction) ? 1 : 0;
            num_queue->numbers.push_back(dn);
        }

        // 死亡判定
        if (hp->current_hp <= 0.0f) {
            if (id) {
                if (id->identity_type == Identity::Enemy) {
                    dead_enemies.push_back(ev.target);
                } else if (id->identity_type == Identity::Player) {
                    // 玩家死亡 → GameOver
                    if (gs) gs->phase = GamePhase::GameOver;
                }
            }
        }
    }

    // 帧末统一销毁死亡敌人
    queue->events.clear();
    submit_post_damage_shreds();

    for (Entity e : dead_enemies) {
        // 击杀加分
        if (gs) {
            EnemyAI* ai = world.get_component<EnemyAI>(e);
            if (ai) gs->score += ai->score_value;
        }
        g_enemy_manager.on_enemy_died(world, e);
    }
}
