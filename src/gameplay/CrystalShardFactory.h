#pragma once
#include "../core/World.h"
#include "../components/Transform.h"
#include "../components/SphereCollider.h"
#include "../components/RenderInfo.h"
#include "../components/Lifetime.h"
#include "../components/IdentityTag.h"
#include "../components/ShieldPickup.h"
#include "../utils/Random.h"
#include <numbers>
#include <cmath>

// =====================================================================
//  结晶晶片工厂
//
//  为什么不是 System：晶片生成是"反应事件驱动的一次性 effect"，没有逐帧状态，
//  不需要独立的调度单元（ECS 里实体创建本就是系统的职责，Unity DOTS 也是
//  在系统内用 EntityCommandBuffer 延迟创建）。这里只把创建细节抽成工厂函数，
//  由 ElementReactionSystem 在反应判定点调用。
//
//  规则：
//    · 晶片存活 10 秒（Lifetime 控制，过期由 LifetimeSystem 销毁）
//    · 场上同时最多 3 个晶片，超过则销毁最早生成的（Lifetime.remaining 最小）
//    · 位置：目标坐标 + 随机方向偏移（避开敌人身体重叠）
//    · 外观：土黄色小圆（岩元素色）
// =====================================================================

namespace CrystalShardConst {
    constexpr float LIFETIME_SECONDS = 10.0f;
    constexpr int   MAX_ON_FIELD     = 3;
    constexpr float SPAWN_OFFSET     = 35.0f;  // 敌人半径 + 晶片半径 + 余量
    constexpr float RADIUS           = 8.0f;
    constexpr uint8_t COLOR_R        = 200;
    constexpr uint8_t COLOR_G        = 170;
    constexpr uint8_t COLOR_B        = 80;
}

// 函数功能：在目标周围生成一枚结晶护盾晶片（超过场上上限时先淘汰最早的一枚）。
// 参数：world — ECS 世界
// 参数：target — 触发结晶的目标实体
// 参数：element — 晶片对应的元素
// 返回值：无
inline void spawn_crystal_shard(World& world, Entity target, ElementType element) {
    Transform* tt = world.get_component<Transform>(target);
    if (!tt) return;

    // 单趟遍历：统计现有晶片数量并记录"剩余寿命最小 = 生成最早"的一枚
    int shard_count = 0;
    Entity oldest = INVALID_ENTITY;
    float  oldest_remaining = 0.0f;
    for (auto e : world.query<IdentityTag, Lifetime>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (!id || id->identity_type != Identity::Pickup) continue;
        if (!world.has_component<ShieldPickup>(e)) continue;

        auto* lt = world.get_component<Lifetime>(e);
        if (!lt) continue;
        ++shard_count;
        if (oldest == INVALID_ENTITY || lt->remaining < oldest_remaining) {
            oldest = e;
            oldest_remaining = lt->remaining;
        }
    }
    if (shard_count >= CrystalShardConst::MAX_ON_FIELD && oldest != INVALID_ENTITY) {
        world.destroy_entity(oldest);
    }

    // 创建晶片实体
    Entity shard = world.create_entity();

    // 位置：目标周围随机方向偏移
    float angle = game_random::range(0.0f, std::numbers::pi_v<float> * 2.0f);
    Transform t;
    t.x = tt->x + std::cos(angle) * CrystalShardConst::SPAWN_OFFSET;
    t.y = tt->y + std::sin(angle) * CrystalShardConst::SPAWN_OFFSET;
    world.add_component<Transform>(shard, t);

    SphereCollider col;
    col.radius = CrystalShardConst::RADIUS;
    world.add_component<SphereCollider>(shard, col);

    RenderInfo ri;
    ri.radius  = CrystalShardConst::RADIUS;
    ri.color_r = CrystalShardConst::COLOR_R;
    ri.color_g = CrystalShardConst::COLOR_G;
    ri.color_b = CrystalShardConst::COLOR_B;
    ri.color_a = 255;
    world.add_component<RenderInfo>(shard, ri);

    Lifetime lt;
    lt.remaining = CrystalShardConst::LIFETIME_SECONDS;
    world.add_component<Lifetime>(shard, lt);

    IdentityTag id;
    id.identity_type = Identity::Pickup;
    world.add_component<IdentityTag>(shard, id);

    ShieldPickup sp;
    sp.layers  = 1;
    sp.element = element;
    world.add_component<ShieldPickup>(shard, sp);
}
