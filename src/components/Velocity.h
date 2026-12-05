#pragma once

// Velocity —— 速度组件：方向恒为单位向量，speed 为基础速度（像素/秒），
// speed_mult 为临时行为倍率（如 Flee 设 1.5）。
// 位移 = (vx,vy) * speed * speed_mult * dt；方向与倍率分离，倍率不藏进向量长度。
struct Velocity {
    float vx         = 0.0f;  // 方向 X（单位向量）
    float vy         = 0.0f;  // 方向 Y（单位向量）
    float speed      = 0.0f;  // 基础速度（像素/秒）
    float speed_mult = 1.0f;  // 临时行为倍率（默认 1.0）
};
