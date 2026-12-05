#pragma once
#include "../utils/ElementType.h"

// ShieldPickup —— 护盾晶片效果（挂 Identity::Pickup 实体，PickupSystem 拾取后生效）。
// 来源：岩元素结晶反应掉落；拾取后 PlayerStats.shield_count += layers（受 shield_max 上限约束）。

struct ShieldPickup {
    int         layers  = 1;                  // 提供的护盾层数
    ElementType element = ElementType::None;  // 对应结晶元素（当前仅记录，未参与结算）
};
