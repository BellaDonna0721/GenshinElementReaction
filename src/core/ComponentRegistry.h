#pragma once
#include <cstdint>

// 组件类型注册：每个组件类型首次使用时分配递增 ID，掩码为 1<<ID，
// 因此 ComponentMask(uint64) 最多支持 64 种组件类型。
using ComponentTypeID = uint32_t;
using ComponentMask   = uint64_t;

inline ComponentTypeID g_next_component_id = 0;

// 取 T 的组件 ID（首次调用时分配）
template<typename T>
ComponentTypeID get_component_type_id() {
    static ComponentTypeID id = g_next_component_id++;
    return id;
}

// 取 T 的组件位掩码
template<typename T>
ComponentMask get_component_mask() {
    return 1ULL << get_component_type_id<T>();
}

// 取多个组件掩码的并集（query 用）
template<typename... Args>
ComponentMask make_mask() {
    return (get_component_mask<Args>() | ...);
}