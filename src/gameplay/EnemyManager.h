#pragma once
#include "../core/World.h"
#include "SpawnPreset.h"
#include <vector>

// EnemyManager —— 敌人管理器（gameplay 层辅助类，非 ECS System）：负责敌人生成/移除/清空并跟踪存活列表。
// 敌人低频生成、类别多、生命周期长，直接 create/destroy，不做对象池。
// 新增敌人类型只需在 SpawnPreset 加预设并扩展 preset_id 映射。

class EnemyManager {
public:
    EnemyManager() = default;

    // 函数功能：按预设生成敌人并登记到存活列表
    // 参数：world — 世界
    // 参数：preset — 敌人预设
    // 参数：x/y — 生成位置
    // 返回值：生成的实体 ID；失败返回 INVALID_ENTITY
    Entity spawn(World& world, const EnemyPreset& preset, float x, float y);

    // 函数功能：移除指定敌人（销毁实体并注销）
    // 参数：world — 世界
    // 参数：e — 目标敌人
    // 返回值：无
    void remove(World& world, Entity e);

    // 函数功能：清空所有敌人（关卡切换/重置用）
    // 参数：world — 世界
    // 返回值：无
    void clear_all(World& world);

    // 存活敌人数量（胜利条件判定用）
    int alive_count() const { return static_cast<int>(m_enemies.size()); }

    // 函数功能：敌人死亡回调——销毁实体并从存活列表注销
    // 参数：world — 世界
    // 参数：e — 死亡敌人
    // 返回值：无
    void on_enemy_died(World& world, Entity e);

private:
    // 从存活列表注销实体（不销毁实体，由调用方负责）
    void unregister(Entity e);

    std::vector<Entity> m_enemies;  // 当前存活的敌人实体列表
};

extern EnemyManager g_enemy_manager;  // 全局实例（wasm_api / DamageSystem 共享）
