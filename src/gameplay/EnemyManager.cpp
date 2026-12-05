#include "EnemyManager.h"
#include <algorithm>

EnemyManager g_enemy_manager;

// 函数功能：按预设生成敌人并登记到存活列表
// 参数：world — 世界
// 参数：preset — 敌人预设
// 参数：x/y — 生成位置
// 返回值：生成的实体 ID；失败返回 INVALID_ENTITY
Entity EnemyManager::spawn(World& world, const EnemyPreset& preset, float x, float y) {
    Entity e = spawn_enemy(world, x, y, preset);
    if (e != INVALID_ENTITY) {
        m_enemies.push_back(e);
    }
    return e;
}

// 函数功能：移除指定敌人（销毁实体并注销）
// 参数：world — 世界
// 参数：e — 目标敌人
// 返回值：无
void EnemyManager::remove(World& world, Entity e) {
    world.destroy_entity(e);
    unregister(e);
}

// 函数功能：清空所有敌人（关卡切换/重置用）
// 参数：world — 世界
// 返回值：无
void EnemyManager::clear_all(World& world) {
    for (Entity e : m_enemies) {
        world.destroy_entity(e);
    }
    m_enemies.clear();
}

// 函数功能：敌人死亡回调——销毁实体并从存活列表注销
// 参数：world — 世界
// 参数：e — 死亡敌人
// 返回值：无
void EnemyManager::on_enemy_died(World& world, Entity e) {
    world.destroy_entity(e);
    unregister(e);
}

// 函数功能：从存活列表注销实体（不销毁实体）
// 参数：e — 目标实体
// 返回值：无
void EnemyManager::unregister(Entity e) {
    auto it = std::find(m_enemies.begin(), m_enemies.end(), e);
    if (it != m_enemies.end()) {
        m_enemies.erase(it);
    }
}
