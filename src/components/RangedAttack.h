#pragma once
#include "../utils/ElementType.h"

// RangedAttack —— 远程射击配置（玩家 / 敌人共用）：把射击间隔、单发伤害、弹速、射程、
// 出生偏移、子弹元素作为纯数据挂在实体上，由各自的消费系统读取并触发 spawn_bullet。
//   - 敌人：EnemyAISystem 的 Chase 分支消费，仅追击态递减 remaining，超出 range 不射击。
//   - 玩家：InputSystem 消费，每帧递减 remaining，就绪且有开火输入即射击（不做射程判定）。
// 冷却节拍由消费方就地推进（敌人仅 Chase、玩家每帧），不另设全局递减系统，
struct RangedAttack {
    // —— 配置段（真源：EnemyPreset::ai.ranged / GameState::base；玩家 cooldown 会被
    //    AttackSpeedUp 累乘改写，死亡重开时从 base 恢复；其余字段运行期不变）——
    float       cooldown     = 1.2f;              // 射击间隔（秒）
    float       damage       = 15.0f;             // 单发基础伤害（玩家会再乘 atk_dmg_mult）
    float       speed        = 360.0f;            // 子弹速度（像素/秒）
    float       range        = 320.0f;            // 射程：目标超出此距离不射击（玩家忽略）
    float       spawn_offset = 28.0f;             // 出生点沿方向偏移（避免首帧自碰撞）
    ElementType element      = ElementType::None; // 子弹携带元素（敌人取预设；玩家取初始元素，运行时由 PlayerStats::current_element 覆盖）

    bool is_ready() const { return remaining <= 0.0f; }

    // —— 运行时状态（射击节拍计时器，<=0 表示就绪）——
    float       remaining = 0.0f;
};
