#pragma once
#include <cstdint>

// 敌人 AI 组件集：EnemyAI（公共数据）+ StateMachineAI（Boss 决策）
// + PatrolAI（巡逻）/ PathFollowAI（寻路）+ ObstacleContact（障碍反馈）。
// 组合优于继承：新增 AI 类型 = 新组件 + EnemyAISystem 新分支，现有代码零改动。

// AI 行为类型（用于 EnemyPreset 配置选择挂载哪个行为组件）
enum class AIType : uint8_t {
    StateMachine = 0,  // 三态状态机（巡逻/追击/逃跑）
    RandomPatrol = 1,  // 随机巡逻（不追击玩家）
};

// EnemyAI —— 所有敌人共享的公共 AI 数据（与具体行为解耦）。
// 配置段真源为 EnemyPreset（此处默认值仅兜底）；运行时状态已抽到独立行为组件。
struct EnemyAI {
    // —— 配置段（真源：EnemyPreset）——
    AIType   ai_type        = AIType::RandomPatrol;  // AI 行为类型（生成时决定挂载哪个行为组件，运行时只读）
    uint8_t  preset_id      = 0;       // 敌人预设 ID（EnemyPreset::preset_id，血条显示类型名用）
    uint8_t element_type    = 0;       // 敌人本体元素类型（ElementType 值，血条显示 / 贴图选择用）
    float   alert_radius    = 180.0f;  // 警戒/探测范围（像素）
    float   attack_radius   = 36.0f;   // 攻击范围（像素，接触伤害）
    float   attack_power    = 10.0f;   // 每次接触伤害
    int     score_value     = 10;      // 击杀得分

    // —— 实例初始数据段（spawn 确定，之后不变）——
    float   home_x          = 0.0f;    // 出生点 X
    float   home_y          = 0.0f;    // 出生点 Y
};
