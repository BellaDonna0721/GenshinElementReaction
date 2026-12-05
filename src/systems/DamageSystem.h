#pragma once
#include "../systems/System.h"

// DamageSystem：流水线第 9 步（ElementReactionSystem 之后、OutputSystem 之前），统一结算
// DamageQueue 伤害 → 扣血/护盾/无敌帧/飘字，帧末销毁死亡敌人；伤害只在此处扣减。
class DamageSystem : public System {
public:
    // 结算本帧伤害并处理死亡。
    void update(World& world, float dt) override;
};
