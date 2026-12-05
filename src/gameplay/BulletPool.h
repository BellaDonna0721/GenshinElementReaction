#pragma once
#include "../core/World.h"
#include "../utils/ElementType.h"
#include "../components/IdentityTag.h"
#include <vector>
#include <cstdint>

// BulletPool —— 子弹对象池：预分配固定数量实体供子弹高频复用，避免频繁创建/销毁。
// 复用约定：acquire 取得的实体必须全量装配子弹组件，避免继承上一轮脏数据。
class BulletPool {
public:
    static constexpr int POOL_SIZE = 40;  // 池容量（同屏子弹上限）

    BulletPool() = default;

    // 函数功能：预创建 POOL_SIZE 个空实体并全部标记未占用
    // 参数：world — 世界
    // 返回值：无
    void preallocate(World& world);

    // 函数功能：取一个空闲实体
    // 参数：无
    // 返回值：空闲实体 ID；池满返回 INVALID_ENTITY
    Entity acquire();

    // 函数功能：判断实体是否属于本池
    // 参数：e — 待判断实体
    // 返回值：属于本池返回 true
    bool is_pooled(Entity e) const;

    friend void release_bullet_entity(World& world, Entity e);

private:
    // 仅供 release_bullet_entity 调用：标记空闲前必须已拆除全部子弹组件，
    // 否则下次 acquire 到的实体会带旧 Transform/ElementPayload 等脏数据。
    // 函数功能：把实体标记为池内空闲
    // 参数：e — 待归还实体
    // 返回值：无
    void release(Entity e);

    std::vector<Entity> m_entities;        // 全部池化实体 ID（长度固定 POOL_SIZE）
    std::vector<bool>   m_in_use;          // 对应下标是否已被占用（true=在用）
};

extern BulletPool g_bullet_pool;  // 全局子弹池（生成走 spawn_bullet，归还走 release_bullet_entity）

// 函数功能：归还子弹实体——池内成员拆除全部子弹组件后标记空闲，非池内实体直接销毁
// 参数：world — 世界
// 参数：e — 待归还实体
// 返回值：无
void release_bullet_entity(World& world, Entity e);

// 所有子弹的唯一生成入口：收敛生成路径，保证对象池复用时全量重写组件、不继承旧状态。
// 函数功能：生成一颗子弹并装配 Transform/Velocity/Lifetime/ElementPayload/SphereCollider/IdentityTag/RenderInfo
// 参数：world — 世界
// 参数：from_x/from_y — 发射点世界坐标
// 参数：dir_x/dir_y — 单位飞行方向
// 参数：spawn_offset — 出生点沿方向的偏移（避免出生即与发射者碰撞箱重叠）
// 参数：speed — 子弹速度（像素/秒）
// 参数：damage — 单发基础伤害
// 参数：elem — 元素载荷类型（None 即无元素子弹）
// 参数：strength — 元素强度
// 参数：r/g/b — 子弹渲染颜色
// 参数：faction — 阵营（Player 命中敌人，Enemy 命中玩家）
// 返回值：装配好的子弹实体；池满返回 INVALID_ENTITY
Entity spawn_bullet(World& world, float from_x, float from_y,
                        float dir_x, float dir_y, float spawn_offset,
                        float speed, float damage,
                        ElementType elem, ElementStrength strength,
                        uint8_t r, uint8_t g, uint8_t b, Faction faction);
