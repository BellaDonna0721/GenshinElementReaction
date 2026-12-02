#pragma once
#include "../utils/ElementType.h"

// =====================================================================
//  RangedAttack —— 远程射击行为组件
//
//  挂载实体在 Chase 追击态下，周期性朝玩家发射子弹。
//  仅 EnemyAISystem 的 Chase 分支消费：每帧递减 remaining，就绪且玩家
//  在射程内则触发一次射击并重置冷却；Patrol / Flee 态不射击，冻结时
//  整个 AI 行为被 continue 跳过，自然也不会射击。
//
//  element 字段取 EnemyPreset.element：决定子弹颜色与伤害飘字颜色，
// =====================================================================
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
