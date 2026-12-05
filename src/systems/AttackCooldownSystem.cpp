#include "AttackCooldownSystem.h"
#include "../core/World.h"
#include "../components/AttackCooldown.h"

// 函数功能：所有 AttackCooldown 组件的 remaining 递减 dt。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒）
// 返回值：无
void AttackCooldownSystem::update(World& world, float dt) {
    for (auto e : world.query<AttackCooldown>()) {
        auto* cd = world.get_component<AttackCooldown>(e);
        if (cd && cd->remaining > 0.0f) {
            cd->remaining -= dt;
        }
    }
}
