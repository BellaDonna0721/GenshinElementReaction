#pragma once
#include "Entity.h"
#include "ComponentRegistry.h"
#include "ComponentPool.h"
#include "../systems/System.h"
#include <memory>
#include <vector>

// World —— ECS 协调器：实体生命周期、组件增删查（委托各组件池）、掩码查询、系统调度。
// 组件池与实体掩码均按 ID 惰性扩容；Entity 0 留给单例组件。

class World {
public:
    World();
    ~World();

    Entity create_entity();
    void   destroy_entity(Entity e);
    bool   is_alive(Entity e) const;

    template<typename T>
    void add_component(Entity e, const T& comp);

    template<typename T>
    void remove_component(Entity e);

    template<typename T>
    T* get_component(Entity e);

    template<typename T>
    bool has_component(Entity e) const;

    template<typename... Args>
    std::vector<Entity> query();

    void add_system(std::unique_ptr<System> system);
    void update(float dt);

private:
    template<typename T>
    ComponentPool<T>& get_pool();

    std::vector<std::unique_ptr<IComponentPool>> m_pools;   // 下标=ComponentTypeID
    std::vector<ComponentMask> m_masks;                     // 下标=EntityID，值=该实体的组件位掩码
    std::vector<Entity> m_free_ids;                         // 已销毁实体 ID 栈（LIFO 复用）
    Entity m_next_id = 1;                                   // 下一个未分配的实体 ID

    std::vector<std::unique_ptr<System>> m_systems;         // 系统列表（按加入顺序执行）
};

// 函数功能：给实体添加/覆盖组件，并置位对应掩码
// 参数：e — 目标实体
// 参数：comp — 组件值
// 返回值：无
template<typename T>
void World::add_component(Entity e, const T& comp) {
    if (e >= m_masks.size()) return;  // 未创建的实体 ID：拒绝写入，避免越界
    if (!get_pool<T>().add(e, comp)) return;  // 组件池到容量上限：不同步置位掩码
    m_masks[e] |= get_component_mask<T>();
}

// 函数功能：移除实体组件并清位对应掩码
// 参数：e — 目标实体
// 返回值：无
template<typename T>
void World::remove_component(Entity e) {
    get_pool<T>().remove(e);
    m_masks[e] &= ~get_component_mask<T>();
}

// 取组件指针，不存在返回 nullptr
template<typename T>
T* World::get_component(Entity e) {
    return get_pool<T>().get(e);
}

// 实体是否持有该组件
template<typename T>
bool World::has_component(Entity e) const {
    if (e >= m_masks.size()) return false;
    return (m_masks[e] & get_component_mask<T>()) != 0;
}

// 函数功能：取 T 的组件池，首次访问时创建
// 参数：无
// 返回值：ComponentPool<T> 引用
template<typename T>
ComponentPool<T>& World::get_pool() {
    ComponentTypeID id = get_component_type_id<T>();
    if (id >= m_pools.size()) {
        m_pools.resize(id + 1);
    }
    if (!m_pools[id]) {
        m_pools[id] = std::make_unique<ComponentPool<T>>();
    }
    return *static_cast<ComponentPool<T>*>(m_pools[id].get());
}

// 函数功能：返回同时拥有 Args... 全部组件的存活实体
// 参数：无（模板参数 Args 为要求具备的组件类型）
// 返回值：满足条件的实体 ID 列表（升序）
template<typename... Args>
std::vector<Entity> World::query() {
    std::vector<Entity> result;
    ComponentMask required = make_mask<Args...>();
    for (Entity e = 1; e < static_cast<Entity>(m_masks.size()); ++e) {
        if (m_masks[e] != 0 && (m_masks[e] & required) == required) {
            result.push_back(e);
        }
    }
    return result;
}
