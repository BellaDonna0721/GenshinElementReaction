#pragma once
#include "ElementType.h"
#include <cstdint>

// 元素颜色映射：六元素 + None 兜底灰，值为 RGB（0~255）。

struct ElementColor { uint8_t r,g,b; };

// 函数功能：取元素的展示颜色
// 参数：type — 元素类型
// 返回值：RGB 颜色；None 或未知返回灰色 (160,160,160)
inline ElementColor get_element_color(ElementType type) {
    switch (type) {
        case ElementType::Pyro:    return {255, 60,  40 };  // 火：红色
        case ElementType::Hydro:   return {30,  80,  230};  // 水：深蓝色
        case ElementType::Electro: return {180, 60,  255};  // 雷：紫色
        case ElementType::Cryo:    return {200, 235, 255};  // 冰：蓝白色
        case ElementType::Anemo:   return {120, 235, 175};  // 风：浅绿
        case ElementType::Geo:     return {210, 170, 70 };  // 岩：土黄色
        case ElementType::None:    return {160, 160, 160};  // 无：灰色（兜底）
        default:                    return {160, 160, 160};
    }
}
