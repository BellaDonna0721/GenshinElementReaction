#pragma once
#include "../core/World.h"

// LifetimeSystem：流水线第 3 步（Movement 之前），Lifetime.remaining -= dt；
// 到期后按 IdentityTag 分支：子弹还池，其他实体直接销毁。
class LifetimeSystem : public System {
public:
    // 推进生命周期并回收到期实体。
    void update(World& world, float dt) override;
};
