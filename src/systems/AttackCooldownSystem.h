#pragma once
#include "System.h"

// AttackCooldownSystem：流水线第 1 步（InputSystem 之前），每帧把所有 AttackCooldown.remaining
// 递减 dt；消费方只查询 remaining 并自行触发/重置，保证冷却推进只有一处。
class AttackCooldownSystem : public System {
public:
    // 统一递减所有攻击冷却。
    void update(World& world, float dt) override;
};
