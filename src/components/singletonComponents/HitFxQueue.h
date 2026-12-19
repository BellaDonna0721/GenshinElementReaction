#pragma once
#include <cstdint>
#include <vector>

// HitFxQueue —— 命中特效队列（单例，挂 Entity 0）：HitResolveSystem 帧首清空并写入
// 命中/撞墙/范围环特效，wasm_api 在系统管线结束后读取 items 供 TS 渲染（28 字节 stride）。

// 单例组件：本帧产生的所有命中特效
struct HitFxQueue {
    // 子结构：单条命中特效事件（内聚在 HitFxQueue 中，非独立组件）
    struct HitFx {
        float   x, y;        // 命中点坐标
        uint8_t r, g, b;     // 元素主色（决定闪光/光环/粒子颜色）
        uint8_t hit_type;    // 0=命中敌人  1=命中墙体  2=扩散范围环
        float   scale;       // 尺寸系数（按敌人半径自适应，墙体固定 1.0）
        float   dir_x, dir_y;// 子弹飞行方向（单位向量，供客户端旋转朝向性特效）
        uint8_t element;     // 子弹元素类型（ElementType，供客户端选择特效色调）
        uint8_t _pad[3];     // 显式补齐，保持 4 字节对齐（总 28 字节）
    };

    std::vector<HitFx> items;
};
