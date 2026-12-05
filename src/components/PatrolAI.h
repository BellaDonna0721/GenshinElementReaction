#pragma once

// PatrolAI —— 通用巡逻数据（小怪的全部行为 / Boss 的 Patrol 态共用）。
// 目标点须落在出生点 leash_radius 内（硬牵绳，防无界漂移）；撞墙沿推开方向反向避让。
struct PatrolAI {
    // —— 配置段（真源：EnemyPreset，spawn 时填充；运行时只读）——
    float   patrol_interval = 2.5f;    // 换点间隔（秒）
    float   patrol_radius   = 100.0f;  // 单步游走半径：每次在当前位置附近多远选新点
    float   leash_radius    = 200.0f;  // 领地半径：相对出生点，目标点不得超出此范围

    // —— 运行时状态段 ——
    float   patrol_timer    = 0.0f;    // 换点计时
    float   target_x        = 0.0f;   // 当前巡逻目标点 X
    float   target_y        = 0.0f;   // 当前巡逻目标点 Y
};
