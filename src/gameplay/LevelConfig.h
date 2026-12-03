#pragma once
#include "../components/Transform.h"
#include <vector>

// =====================================================================
//  LevelConfig —— 关卡配置（纯数据结构）
//
//  描述一个关卡的全部静态内容：
//    · 墙体布局
//    · 玩家出生点
//    · 波次刷怪配置（按顺序执行）
//    · 通关后是否弹出增益选择（is_getbuff，与是否放置 Boss 敌人无关）
//
//  关卡数据可由 JSON 加载或 C++ 硬编码内置。
//  LevelSystem 消费此结构完成刷怪与通关判定。
// =====================================================================

// 单个怪物生成配置
struct EnemySpawn {
    int   preset_id;   // 敌人预设 ID（对应 wasm_spawn_enemy 的 preset_id）
    float x;           // 生成位置 X
    float y;           // 生成位置 Y
};

// 单个波次配置
struct WaveConfig {
    float                delay;     // 波次开始前延迟（秒）
    std::vector<EnemySpawn> spawns; // 本波所有生成点
};

// 关卡配置
struct LevelConfig {
    int                            level_id;     // 关卡编号
    bool                           is_getbuff;   // 通关后是否弹增益选择（与是否放置 Boss 敌人无关）
    Transform                      player_spawn; // 玩家出生点
    std::vector<struct WallDef>    walls;        // 墙体列表
    std::vector<WaveConfig>        waves;        // 波次列表（按顺序执行）
};

// 墙体定义（独立于 ECS 组件，仅用于关卡数据描述）
struct WallDef {
    float x, y;       // 中心坐标，原点在左下角
    float w, h;       // 宽高
};
