#pragma once
#include "../core/World.h"

// CollisionSystem：流水线第 6 步，纯几何碰撞检测 + 物理响应（推开/沿墙滑动/敌人互推）+ 碰撞→AI 反馈；
// 只写 HitEventQueue（碰撞事实唯一出口），附着/特效/归池由后续系统消费。
class CollisionSystem : public System {
public:
    // 执行本帧全部碰撞检测与响应。
    void update(World& world, float dt) override;
};
