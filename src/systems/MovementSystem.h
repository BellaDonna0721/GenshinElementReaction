#pragma once
#include "../core/World.h"

// MovementSystem：流水线第 5 步（Collision 之前），按 Velocity 数据驱动位移，不区分身份；
// 位移后：子弹出界回收，玩家/敌人按半径夹紧屏幕。冻结定身由 EnemyAISystem 预先清零速度。
class MovementSystem : public System {
public:
    // 应用本帧位移与边界约束。
    void update(World& world, float dt) override;
};
