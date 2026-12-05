#pragma once
#include "../utils/ElementType.h"

// RangedAttack —— 远程射击行为：仅 EnemyAISystem 的 Chase 分支消费，周期性朝玩家发弹。
// 每帧递减 remaining，就绪且玩家在 range 内则射击并重置冷却；Patrol/Flee 与冻结态不射击。
struct RangedAttack {
    // —— 配置段（真源：EnemyPreset；运行时只读）——
    float       cooldown = 1.2f;              // 射击间隔（秒）
    float       damage   = 15.0f;             // 单发基础伤害
    float       speed    = 360.0f;            // 子弹速度（像素/秒）
    float       range    = 320.0f;            // 射程：玩家超出此距离不射击
    ElementType element  = ElementType::None; // 子弹携带元素（取预设，仅着色用）

    // —— 运行时状态（行为细节计时器，<=0 表示就绪）——
    float       remaining = 0.0f;
};
