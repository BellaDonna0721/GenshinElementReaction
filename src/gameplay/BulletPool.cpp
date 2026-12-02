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

// ========== BulletPool ==========

void BulletPool::preallocate(World& world) {
    m_entities.clear();
    m_in_use.clear();
    for (int i = 0; i < POOL_SIZE; ++i) {
        m_entities.push_back(world.create_entity());
        m_in_use.push_back(false);
    }
}

Entity BulletPool::acquire() {
    for (int i = 0; i < (int)m_entities.size(); ++i) {
        if (!m_in_use[i]) {
            m_in_use[i] = true;
            return m_entities[i];
        }
    }
    return INVALID_ENTITY;
}

void BulletPool::release(Entity e) {
    for (int i = 0; i < (int)m_entities.size(); ++i) {
        if (m_entities[i] == e && m_in_use[i]) {
            m_in_use[i] = false;
            return;
        }
    }
}

bool BulletPool::is_pooled(Entity e) const {
    for (auto id : m_entities) if (id == e) return true;
    return false;
}

// ========== 共享工具：归还子弹实体到对象池 ==========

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

// ========== 公共子弹工厂：所有子弹的唯一生成入口 ==========
//  全量写入 7 个组件，保证对象池复用时不继承旧阵营/颜色/载荷等脏数据。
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
