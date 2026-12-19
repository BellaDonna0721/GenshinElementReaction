#include "EnemyManager.h"
#include "../components/IdentityTag.h"

EnemyManager g_enemy_manager;

// 函数功能：按预设生成敌人
// 参数：world — 世界
// 参数：preset — 敌人预设
// 参数：x/y — 生成位置
// 返回值：生成的实体 ID；失败返回 INVALID_ENTITY
Entity EnemyManager::spawn(World& world, const EnemyPreset& preset, float x, float y) {
    return spawn_enemy(world, x, y, preset);
}

// 函数功能：移除指定敌人（销毁实体）
// 参数：world — 世界
// 参数：e — 目标敌人
// 返回值：无
void EnemyManager::remove(World& world, Entity e) {
    world.destroy_entity(e);
}

// 函数功能：清空场上所有敌人（按 ECS 中的敌人身份筛选，销毁即完成清理）
// 参数：world — 世界
// 返回值：无
void EnemyManager::clear_all(World& world) {
    for (Entity e : world.query<IdentityTag>()) {
        IdentityTag* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Enemy) {
            world.destroy_entity(e);
        }
    }
}

// 函数功能：统计存活敌人数量（遍历 ECS 实时统计）
// 参数：world — 世界
// 返回值：存活敌人数量
int EnemyManager::alive_count(World& world) const {
    int count = 0;
    for (Entity e : world.query<IdentityTag>()) {
        IdentityTag* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Enemy) {
            ++count;
        }
    }
    return count;
}

// 函数功能：敌人死亡回调——销毁实体
// 参数：world — 世界
// 参数：e — 死亡敌人
// 返回值：无
void EnemyManager::on_enemy_died(World& world, Entity e) {
    world.destroy_entity(e);
}
