#pragma once
#include <cstdint>

// 实体句柄（uint32 索引）：0 保留给 INVALID_ENTITY，有效实体 ID 从 1 开始。
using Entity = uint32_t;
constexpr Entity INVALID_ENTITY = 0;