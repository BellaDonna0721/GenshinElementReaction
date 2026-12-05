#pragma once

// SphereCollider —— 圆形碰撞体，仅存逻辑碰撞半径（像素），可与渲染半径不同（判定更宽容）。
// 玩家 / 敌人 / 子弹用它；墙体用 BoxCollider，碰撞系统按组件类型选择算法。

struct SphereCollider {
    float radius = 0.0f;  //逻辑碰撞半径（像素）
};
