#include "World.h"

// 构造：预留 Entity 0（单例组件宿主）的掩码槽位，保证单例可正常挂载
World::World() {
    m_masks.assign(1, 0);
}
World::~World() = default;

// 函数功能：分配实体 ID（优先复用已销毁 ID），并清零其组件掩码
// 参数：无
// 返回值：新实体 ID（>= 1）
Entity World::create_entity() {
    Entity e;
    if (!m_free_ids.empty()) {
        e = m_free_ids.back();
        m_free_ids.pop_back();
    } else {
        e = m_next_id++;
    }
    if (e >= m_masks.size()) {
        m_masks.resize(e + 1, 0);
    }
    m_masks[e] = 0;
    return e;
}

// 函数功能：销毁实体：从所有组件池移除其组件、清零掩码并回收 ID
// 参数：e — 目标实体
// 返回值：无（ID 越界或已销毁时直接返回）
void World::destroy_entity(Entity e) {
    if (e >= m_masks.size() ||                      // 从未分配过该 ID
        m_masks[e] == 0) {                          // 已经销毁 / 未激活
        return;
    }
    for (auto& pool : m_pools) {
        if (pool) pool->remove(e);
    }
    m_masks[e] = 0;
    m_free_ids.push_back(e);
}

// 实体是否存活（曾分配且未销毁）
bool World::is_alive(Entity e) const {
    return e < m_masks.size() && m_masks[e] != 0;
}

// 函数功能：按注册顺序驱动所有系统推进一帧
// 参数：dt — 本帧时间步长（秒）
// 返回值：无
void World::update(float dt) {
    for (auto& sys : m_systems) {
        sys->update(*this, dt);
    }
}

// 注册系统（按加入顺序执行）
void World::add_system(std::unique_ptr<System> system) {
    m_systems.push_back(std::move(system));
}