#pragma once
#include "Entity.h"
#include <memory>
#include <vector>
#include <utility>

// 组件存储层（sparse-set）：IComponentPool 提供类型擦除接口，ComponentPool<T> 用
// sparse/dense 双数组存单类组件，增删查 O(1)，dense 连续利于遍历。
// 约定：实体 ID 必须 < MAX_ENTITIES，越界操作被静默忽略（视为无该组件）。

// 类型擦除的组件池接口，供 World 用统一容器管理任意 ComponentPool<T>
class IComponentPool {
public:
    virtual ~IComponentPool() = default;
    virtual void remove(Entity e) = 0;
    virtual bool has(Entity e) const = 0;
};

template<typename T>
class ComponentPool : public IComponentPool {
    static constexpr int MAX_ENTITIES = 2048;  // 稀疏数组容量上限

    std::vector<int>    m_sparse;      // 实体 ID → dense 下标（-1 = 无组件）
    std::vector<Entity> m_dense;       // 持有组件的实体 ID
    std::vector<T>      m_components;  // 与 m_dense 一一对应的组件数据

public:
    // 初始化稀疏数组为 -1（全部实体无组件）
    ComponentPool() {
        m_sparse.assign(MAX_ENTITIES, -1);
    }

    // 函数功能：写入/覆盖实体 e 的组件
    // 参数：e — 目标实体 ID
    // 参数：comp — 组件值
    // 返回值：写入成功返回 true；实体 ID 超出容量上限返回 false（未写入）
    bool add(Entity e, const T& comp) {
        if (e >= MAX_ENTITIES) return false;
        int idx = m_sparse[e];
        if (idx >= 0) {
            m_components[idx] = comp;
            return true;
        }
        m_sparse[e] = static_cast<int>(m_dense.size());
        m_dense.push_back(e);
        m_components.push_back(comp);
        return true;
    }

    // 函数功能：移除实体 e 的组件（用 dense 末尾元素换位填补，O(1)）
    // 参数：e — 目标实体 ID（越界或无该组件时直接返回）
    // 返回值：无
    void remove(Entity e) override {
        if (e >= MAX_ENTITIES) return;
        int idx = m_sparse[e];
        if (idx < 0) return;

        int last = static_cast<int>(m_dense.size()) - 1;
        if (idx != last) {
            m_dense[idx] = m_dense[last];
            m_components[idx] = std::move(m_components[last]);
            m_sparse[m_dense[idx]] = idx;
        }
        m_dense.pop_back();
        m_components.pop_back();
        m_sparse[e] = -1;
    }

    // 实体是否持有该组件
    bool has(Entity e) const override {
        return e < MAX_ENTITIES && m_sparse[e] >= 0;
    }

    // 函数功能：取实体 e 的组件指针
    // 参数：e — 目标实体 ID
    // 返回值：组件指针；无该组件或越界返回 nullptr
    T* get(Entity e) {
        if (e >= MAX_ENTITIES) return nullptr;
        int idx = m_sparse[e];
        return idx >= 0 ? &m_components[idx] : nullptr;
    }
};
