#pragma once

// AttackCooldown —— 攻击节拍冷却（敌人近战接触攻击）：remaining <= 0 表示就绪。
// duration 由 spawn_enemy 从 EnemyPreset::combat.cooldown 填入；递减统一由 AttackCooldownSystem 处理，
// 消费方（DamageSystem）查 is_ready → 触发接触伤害 → 重置 remaining。本组件只管攻击触发节拍，不含元素 ICD 等其他计时。
// 玩家射击已改用 RangedAttack 组件，不再使用本组件。
struct AttackCooldown {
    float duration  = 0.0f;   // 冷却时长（秒）
    float remaining = 0.0f;   // 剩余时间（秒），<=0 表示就绪

    bool is_ready() const { return remaining <= 0.0f; }
};
