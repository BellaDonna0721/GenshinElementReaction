#pragma once
#include <cstdint>

// 实体身份类型枚举：实体身份的唯一来源，逻辑层与渲染层（OutputSystem）统一读取本组件
enum class Identity : uint8_t {
    Player   = 0,  //玩家
    Enemy    = 1,  //敌人
    Bullet   = 2,  //子弹/投射物
    AoEZone  = 3,  //AoE 区域（预留，RenderCommand 协议兼容值）
    Wall     = 4,  //墙体（静态矩形障碍物，无血量/无元素/不移动）
    Pickup   = 5,  //可拾取道具（结晶晶片、回血包等）
};

// 阵营归属：决定子弹命中哪一方、伤害结算方向
// 玩家阵营子弹只检测敌人；敌方阵营子弹只检测玩家，互斥分流从结构上消除自伤/友伤
enum class Faction : uint8_t {
    Player = 0,  // 玩家阵营（玩家本体 + 玩家发射的子弹）
    Enemy  = 1,  // 敌方阵营（敌人本体 + 敌人发射的子弹）
};

// 统一身份标签组件：用一个组件替代原来的 BulletTag/PlayerTag/EnemyTag 三个空标签
// 每个"有身份的"实体（玩家/敌人/子弹）都持有一份 IdentityTag
// 身份与阵营在 spawn / fire 时一次性写入，运行时不修改
struct IdentityTag {
    Identity identity_type = Identity::Player;  // 实体身份（Player / Enemy / Bullet）
    Faction  faction       = Faction::Player;   // 阵营归属（决定伤害方向）
};
