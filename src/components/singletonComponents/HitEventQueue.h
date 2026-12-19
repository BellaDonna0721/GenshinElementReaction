#pragma once
#include <vector>
#include <cstdint>
#include "../../core/Entity.h"

// HitEventQueue —— 碰撞事件队列（单例，挂 Entity 0）：CollisionSystem 是唯一几何检测方，
// 检测到碰撞只 push 事件，其他系统一律消费本队列，禁止重做几何判定。
// 消费顺序：PickupSystem(PlayerTouchPickup) → ElementReactionSystem(BulletHitEnemy)
// → DamageSystem(EnemyTouchPlayer / BulletHitPlayer) → HitResolveSystem(特效/归池，并无条件 clear)。

struct HitEventQueue {
    enum class Type : uint8_t {
        BulletHitEnemy,   // 玩家阵营子弹命中敌人：aggressor=子弹, victim=敌人
        BulletHitWall,    // 子弹撞墙：  aggressor=子弹, victim=INVALID_ENTITY
        BulletHitPlayer,  // 敌方阵营子弹命中玩家：aggressor=子弹, victim=玩家
        EnemyTouchPlayer, // 敌人接触玩家：aggressor=敌人, victim=玩家
        PlayerTouchPickup,// 玩家接触道具：aggressor=玩家, victim=道具
    };

    // 单条碰撞事件
    struct HitEvent {
        Type   type;
        Entity aggressor;  // 发起方实体（子弹 / 敌人 / 玩家）
        Entity victim;     // 承受方实体（敌人 / 玩家 / 道具；撞墙为 INVALID_ENTITY）
        float  x, y;       // 接触点坐标
    };

    std::vector<HitEvent> events;
};
