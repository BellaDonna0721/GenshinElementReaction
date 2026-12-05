#pragma once
#include <vector>
#include <utility>

// PathFollowAI —— 寻路跟随执行器（Boss 的 Chase / Flee 共用）：只负责"怎么走"。
// 缓存 A* 路径并平滑航向；决策在 StateMachineAI、巡逻在 PatrolAI，撞墙反馈走 ObstacleContact。
struct PathFollowAI {
    // === A* 路径缓存 ===
    std::vector<std::pair<short, short>> path;  // cell 坐标路径（不含起点）
    int   path_index     = 0;                   // 当前走到第几个 waypoint
    float repath_timer   = 0.0f;                // 重算冷却计时（最小间隔见 EnemyAISystem）

    // === 平滑航向（独立于 Velocity，避免 CollisionSystem 投影污染）===
    float heading_x      = 1.0f;
    float heading_y      = 0.0f;
};
