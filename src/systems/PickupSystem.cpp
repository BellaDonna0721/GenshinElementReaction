#include "PickupSystem.h"
#include "../core/World.h"
#include "../components/ShieldPickup.h"
#include "../components/IdentityTag.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/GameState.h"
#include "../components/PlayerStats.h"
#include <vector>
#include <algorithm>

// 函数功能：消费 PlayerTouchPickup 事件，执行道具效果并销毁被拾取实体。
// 参数：world — ECS 世界
// 参数：dt — 未使用
// 返回值：无
void PickupSystem::update(World& world, float dt) {
    (void)dt;

    HitEventQueue* hit_queue = world.get_component<HitEventQueue>(0);
    if (!hit_queue) return;

    // 定位玩家 PlayerStats（护盾层数 / 上限）
    PlayerStats* ps = nullptr;
    for (auto e : world.query<PlayerStats, IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) { ps = world.get_component<PlayerStats>(e); break; }
    }

    // 收集本帧被拾取的道具（遍历中不销毁，避免迭代器失效）
    std::vector<Entity> picked;

    // 碰撞事实由 CollisionSystem 唯一写入 PlayerTouchPickup 事件，
    // 本系统只消费：执行道具效果并标记销毁，不再自研圆-圆检测。
    for (const auto& ev : hit_queue->events) {
        if (ev.type != HitEventQueue::Type::PlayerTouchPickup) continue;

        // 护盾晶片
        if (auto* shield = world.get_component<ShieldPickup>(ev.victim)) {
            if (ps) ps->shield_count = std::min(ps->shield_count + shield->layers, ps->shield_max);
        }

        picked.push_back(ev.victim);
    }

    // 统一销毁已拾取道具
    for (Entity e : picked) {
        world.destroy_entity(e);
    }
}
