#pragma once
#include "../../core/Entity.h"
#include "../../utils/ElementType.h"
#include <vector>

// DamageQueue —— 伤害事件队列（单例，挂 Entity 0）：写入方 CollisionSystem（直射）/
// ElementReactionSystem（反应），由 DamageSystem 单帧消费，统一扣血、死亡判定与飘字。

// 单例组件：所有待结算的伤害事件，伤害数值未考虑减抗，需在DamageSystem消费时计算减抗
struct DamageQueue {
    // 子结构：伤害事件项
    struct DamageEvent {
        Entity       target;     // 受伤目标实体 ID
        Entity       source;     // 伤害来源实体 ID（敌人接触伤害填敌人；剧变反应等填 INVALID_ENTITY）
        float        amount;     // 最终伤害数值（已含反应倍率，未考虑减抗，显示时取整）
        ElementType  element;    // 伤害元素
        ReactionType reaction;   // None=直射伤害，否则对应反应类型
    };

    std::vector<DamageEvent> events;
};
