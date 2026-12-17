#pragma once
#include "../utils/ElementType.h"

// PlayerStats —— 玩家运行时战斗属性（仅挂玩家实体），存"当前生效值"。
// 与 GameState::base（出厂只读值）分层：buff 选定时就地改这里，reset 时由 base 写回。
struct PlayerStats {
    ElementType current_element   = ElementType::Pyro;  // 当前射击元素（数字键 1~6 切换）
    float       elemental_mastery = 2.0f;               // 元素精通（MasteryUp 累加，影响剧变反应伤害）
    int         shield_count      = 0;                  // 当前护盾层数（拾取 +1 / 受伤 -1）
    int         shield_max        = 5;                  // 护盾层数上限（Shield 增益 +1）
    float       atk_dmg_mult      = 1.0f;               // 子弹伤害倍率（AttackUp 累乘）
    float       elem_dmg_mult     = 1.0f;               // 元素伤害加成倍率（ElementDamageUp 累加，1.0 = +0%）
};
