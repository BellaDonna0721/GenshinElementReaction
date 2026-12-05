#pragma once
#include <cstdint>

// 实体身份类型：逻辑层与渲染层（OutputSystem）统一读取的唯一身份来源。
enum class Identity : uint8_t {
    Player   = 0,  //玩家
    Enemy    = 1,  //敌人
    Bullet   = 2,  //子弹/投射物
    AoEZone  = 3,  //AoE 区域（预留，RenderCommand 协议兼容值）
    Wall     = 4,  //墙体（静态矩形障碍物，无血量/无元素/不移动）
    Pickup   = 5,  //可拾取道具（结晶晶片、回血包等）
};

// 阵营归属：决定子弹命中哪一方。玩家子弹只打敌人、敌方子弹只打玩家，结构上杜绝自伤/友伤。
enum class Faction : uint8_t {
    Player = 0,  // 玩家阵营（玩家本体 + 玩家发射的子弹）
    Enemy  = 1,  // 敌方阵营（敌人本体 + 敌人发射的子弹）
};

// 统一身份标签组件（替代原 BulletTag/PlayerTag/EnemyTag）；spawn / fire 时写入，运行时不变。
struct IdentityTag {
    Identity identity_type = Identity::Player;  // 实体身份（Player / Enemy / Bullet）
    Faction  faction       = Faction::Player;   // 阵营归属（决定伤害方向）
};
