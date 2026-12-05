#pragma once

// BoxCollider —— 轴对齐矩形碰撞体（AABB），仅存宽高，中心由 Transform 决定。
// 墙体用它；圆形实体用 SphereCollider，碰撞系统按组件类型选择圆-圆 / 圆-矩算法。

struct BoxCollider {
    float width  = 0.0f;  // 矩形宽（沿 X 方向，像素）
    float height = 0.0f;  // 矩形高（沿 Y 方向，像素）
};
