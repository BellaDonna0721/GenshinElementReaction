#pragma once
#include "../utils/ElementType.h"

// =====================================================================
//  PlayerStats —— 玩家运行时战斗属性组件（仅挂玩家实体）
//
//  职责：存放"当前生效值"，增益效果直接写到这里，各系统每帧/每次直接读。
//  与 GameState.base（只读配置）分层：
//    · base  = 出厂默认值（spawn 初始化 / reset 恢复的单一真相源）
//    · 这里  = 运行时当前值（被 buff 改写，死亡重开时由 reset 从 base 写回）
//
//  设计原则：不再有"全局增益聚合缓存"。每个 buff 选定时就地修改对应字段，
//  避免每帧遍历 active_buffs，也避免缓存与组件字段两套状态漂移。
// =====================================================================
struct PlayerStats {
    ElementType current_element   = ElementType::Pyro;  // 当前射击元素（数字键 1~7 切换）
    float       elemental_mastery = 2.0f;               // 元素精通（MasteryUp 累加，影响剧变反应伤害）
    int         shield_count      = 0;                  // 当前护盾层数（拾取 +1 / 受伤 -1）
    int         shield_max        = 5;                  // 护盾层数上限（Shield 增益 +1）
    float       atk_dmg_mult      = 1.0f;               // 子弹伤害倍率（AttackUp 累乘）
    float       elem_dmg_mult     = 1.0f;               // 反应伤害倍率（ElementDamageUp 累加）
};
