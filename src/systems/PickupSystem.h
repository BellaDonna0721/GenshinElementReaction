#pragma once
#include "../systems/System.h"

// PickupSystem：流水线第 7 步（CollisionSystem 之后、ElementReactionSystem 之前），
// 消费 PlayerTouchPickup 事件执行道具效果（护盾晶片 → shield_count）并销毁道具。
class PickupSystem : public System {
public:
    // 处理本帧拾取事件。
    void update(World& world, float dt) override;
};
