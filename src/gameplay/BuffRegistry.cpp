#include "BuffRegistry.h"

// 增益表：下标与 BuffType 枚举值严格对应，顺序不可调换
const BuffInfo BuffRegistry::s_table[static_cast<int>(BuffType::Count)] = {
    { BuffType::AttackUp,        "攻击强化", "攻击力 +20%",             0.20f },
    { BuffType::AttackSpeedUp,   "疾速射击", "攻击速度 +15%",            0.15f },
    { BuffType::MoveSpeedUp,     "疾风步",   "移动速度 +15%",            0.15f },
    { BuffType::MaxHpUp,         "强健体魄", "生命上限 +30",             30.0f },
    { BuffType::Heal,            "治愈之光", "立即回复 50% 生命值",      0.50f },
    { BuffType::ElementDamageUp, "反应强化", "元素反应伤害 +25%",        0.25f },
    { BuffType::Shield,          "护盾扩容", "护盾层数上限 +1",              1.0f },
    { BuffType::MasteryUp,       "元素精通", "元素精通 +5",              5.0f  },
};

// 函数功能：按类型查增益元数据
// 参数：type — 增益类型
// 返回值：对应增益信息的静态引用
const BuffInfo& BuffRegistry::get(BuffType type) {
    return s_table[static_cast<int>(type)];
}
