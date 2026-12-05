#pragma once

// Health —— 血量组件（玩家 / 敌人）：只存最大与当前血量、无敌帧计时；
// 扣血、死亡判定与飘字统一由 DamageSystem 处理。

struct Health {
    float max_hp     = 100.0f;  // 最大血量
    float current_hp = 100.0f;  // 当前血量（DamageSystem 扣减）
    float invincible_timer = 0.0f;  // 无敌帧计时（受击后短暂免伤）

    // current_hp <= 0 即死亡，由 DamageSystem 负责销毁
    bool is_dead() const { return current_hp <= 0.0f; }
};
