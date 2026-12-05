#pragma once
#include <cstdint>
#include <vector>

// DamageNumberQueue —— 伤害飘字队列（单例，挂 Entity 0）：DamageSystem 帧首清空并写入，
// wasm_api 在管线结束后读取 numbers 供 TS 渲染。

// 单例组件：本帧产生的所有伤害飘字
struct DamageNumberQueue {
    // 子结构：单条伤害飘字数据（内聚在 DamageNumberQueue 中，非独立组件）
    struct DamageNumber {
        float   x, y;       // 出现位置（怪物坐标；TS 侧再加偏移上浮）
        int     amount;     // 整数伤害（DamageSystem 中 round 后写入）
        uint8_t r, g, b;    // 元素颜色（DamageSystem 中查 get_element_color）
        uint8_t is_transformative = 0;  // 1=剧变反应伤害（小字号右侧），0=直伤/增幅（大字号）
    };

    std::vector<DamageNumber> numbers;
};
