#pragma once

// AttackCooldown —— 攻击节拍冷却（玩家射击 / 敌人近战）：remaining <= 0 表示就绪。
// duration 由 spawn 从 GameState::base 填入，AttackSpeedUp 运行时累乘改写，reset 时恢复。
// 递减统一由 AttackCooldownSystem 处理；本组件只管攻击触发节拍，不含元素 ICD 等其他计时。
struct AttackCooldown {
    float duration  = 0.0f;   // 冷却时长（秒）；玩家会被 AttackSpeedUp 累乘改写，reset 从 base 恢复
    float remaining = 0.0f;   // 剩余时间（秒），<=0 表示就绪

    bool is_ready() const { return remaining <= 0.0f; }
};
