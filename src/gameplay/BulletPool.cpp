#include "BulletPool.h"
#include "../components/Transform.h"
#include "../components/Velocity.h"
#include "../components/Lifetime.h"
#include "../components/ElementPayload.h"
#include "../components/SphereCollider.h"
#include "../components/IdentityTag.h"
#include "../components/RenderInfo.h"
#include <cmath>

BulletPool g_bullet_pool;

// 函数功能：预创建 POOL_SIZE 个空实体并全部标记未占用
// 参数：world — 世界
// 返回值：无
void BulletPool::preallocate(World& world) {
    m_entities.clear();
    m_in_use.clear();
    for (int i = 0; i < POOL_SIZE; ++i) {
        m_entities.push_back(world.create_entity());
        m_in_use.push_back(false);
    }
}

// 函数功能：取一个空闲实体
// 参数：无
// 返回值：空闲实体 ID；池满返回 INVALID_ENTITY
Entity BulletPool::acquire() {
    for (int i = 0; i < (int)m_entities.size(); ++i) {
        if (!m_in_use[i]) {
            m_in_use[i] = true;
            return m_entities[i];
        }
    }
    return INVALID_ENTITY;
}

// 函数功能：把实体标记为池内空闲（仅标记，不拆组件）
// 参数：e — 待归还实体
// 返回值：无
void BulletPool::release(Entity e) {
    for (int i = 0; i < (int)m_entities.size(); ++i) {
        if (m_entities[i] == e && m_in_use[i]) {
            m_in_use[i] = false;
            return;
        }
    }
}

// 函数功能：判断实体是否属于本池
// 参数：e — 待判断实体
// 返回值：属于本池返回 true
bool BulletPool::is_pooled(Entity e) const {
    for (auto id : m_entities) if (id == e) return true;
    return false;
}

// 函数功能：归还子弹实体——池内成员拆除全部子弹组件后标记空闲，非池内实体直接销毁
// 参数：world — 世界
// 参数：e — 待归还实体
// 返回值：无
void release_bullet_entity(World& world, Entity e) {
    if (!g_bullet_pool.is_pooled(e)) {
        world.destroy_entity(e);
        return;
    }
    // 移除子弹发射时 add 的 7 个组件（Transform/Velocity/Lifetime/ElementPayload/SphereCollider/IdentityTag/RenderInfo）
    world.remove_component<Transform>(e);
    world.remove_component<Velocity>(e);
    world.remove_component<Lifetime>(e);
    world.remove_component<ElementPayload>(e);
    world.remove_component<SphereCollider>(e);
    world.remove_component<IdentityTag>(e);
    world.remove_component<RenderInfo>(e);
    g_bullet_pool.release(e);
}

// 函数功能：生成一颗子弹并全量装配 Transform/Velocity/Lifetime/ElementPayload/SphereCollider/IdentityTag/RenderInfo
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
                        uint8_t r, uint8_t g, uint8_t b, Faction faction) {
    Entity e = g_bullet_pool.acquire();
    if (e == INVALID_ENTITY) return INVALID_ENTITY;

    // 方向归一化兜底（调用方通常已归一，此处防御零向量/非单位向量）
    float dlen = std::sqrt(dir_x * dir_x + dir_y * dir_y);
    if (dlen > 0.0001f) { dir_x /= dlen; dir_y /= dlen; }
    else                { dir_x = 1.0f;   dir_y = 0.0f; }

    // 1. 位置：沿方向偏移，避免出生即与发射者碰撞箱重叠
    Transform tform;
    tform.x = from_x + dir_x * spawn_offset;
    tform.y = from_y + dir_y * spawn_offset;
    world.add_component<Transform>(e, tform);

    // 2. 速度：方向单位向量 + 速度标量（MovementSystem 用 speed 缩放）
    Velocity vel;
    vel.vx    = dir_x;
    vel.vy    = dir_y;
    vel.speed = speed;
    world.add_component<Velocity>(e, vel);

    // 3. 寿命
    Lifetime life;
    life.remaining = 2.5f;
    world.add_component<Lifetime>(e, life);

    // 4. 攻击载荷（None 元素即无元素子弹）
    ElementPayload payload;
    payload.element     = elem;
    payload.strength    = strength;
    payload.base_damage = damage;
    world.add_component<ElementPayload>(e, payload);

    // 5. 碰撞体
    SphereCollider col;
    col.radius = 6.0f;
    world.add_component<SphereCollider>(e, col);

    // 6. 身份 + 阵营（阵营决定命中哪一方）
    IdentityTag bid;
    bid.identity_type = Identity::Bullet;
    bid.faction       = faction;
    world.add_component<IdentityTag>(e, bid);

    // 7. 渲染颜色（由调用方按元素/阵营决定）
    RenderInfo ri;
    ri.radius  = 6.0f;
    ri.color_r = r;
    ri.color_g = g;
    ri.color_b = b;
    ri.color_a = 255;
    world.add_component<RenderInfo>(e, ri);

    return e;
}
