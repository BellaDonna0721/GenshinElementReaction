#pragma once
#include <cstdint>

// StateMachineAI —— Boss 三态决策壳（Patrol / Chase / Flee），只决定"现在做什么"。
// 执行：巡逻 → PatrolAI；追击 → PathFollowAI；逃跑 → PathFollowAI（speed_mult 设 1.2）。
enum class AIState : uint8_t {
    Patrol = 0,  // 巡逻：PatrolAI 消费
    Chase  = 1,  // 追击：PathFollowAI 消费
    Flee   = 2,  // 逃跑：PathFollowAI 寻路远离玩家
};

struct StateMachineAI {
    AIState state         = AIState::Patrol;  // 当前状态

    // —— 配置段（真源：EnemyPreset；运行时只读）——
    float   flee_hp_ratio = 0.25f;            // 血量比例低于此值进入逃跑
};
