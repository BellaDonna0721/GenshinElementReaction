#pragma once
#include "../core/World.h"
#include "SpawnPreset.h"

// EnemyManager —— 敌人管理器（gameplay 层辅助类，非 ECS System）：敌人生成/移除/清空的薄封装。

// 新增敌人类型只需在 SpawnPreset 加预设并扩展 preset_id 映射。

class EnemyManager {
public:
    EnemyManager() = default;

    // 函数功能：按预设生成敌人
    // 参数：world — 世界
    // 参数：preset — 敌人预设
    // 参数：x/y — 生成位置
    // 返回值：生成的实体 ID；失败返回 INVALID_ENTITY
    Entity spawn(World& world, const EnemyPreset& preset, float x, float y);

    // 函数功能：移除指定敌人（销毁实体）
    // 参数：world — 世界
    // 参数：e — 目标敌人
    // 返回值：无
    void remove(World& world, Entity e);

    // 函数功能：清空场上所有敌人（关卡切换/重置用）
    // 参数：world — 世界
    // 返回值：无
    void clear_all(World& world);

    // 函数功能：统计存活敌人数量（胜利条件判定用，遍历 ECS 实时统计）
    // 参数：world — 世界
    // 返回值：存活敌人数量
    int alive_count(World& world) const;

    // 函数功能：敌人死亡回调——销毁实体
    // 参数：world — 世界
    // 参数：e — 死亡敌人
    // 返回值：无
    void on_enemy_died(World& world, Entity e);
};

extern EnemyManager g_enemy_manager;  // 全局实例（wasm_api / DamageSystem 共享）
