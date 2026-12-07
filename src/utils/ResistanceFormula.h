#pragma once

// ResistanceFormula —— 抗性乘区公式（原神标准分段）。
// 实际抗性 = 基础抗性 - 减抗，可为负值：负抗收益减半，75% 以上改用除法公式。

// 函数功能：按原神分段公式把实际抗性换算为伤害乘区
// 参数：res — 实际抗性（小数，可为负）
// 返回值：抗性乘区倍率
inline float resistance_multiplier(float res) {
    if (res < 0.0f)  return 1.0f - res * 0.5f;   // 负抗：收益减半
    if (res < 0.75f) return 1.0f - res;          // 0 ~ 75%
    return 1.0f / (4.0f * res + 1.0f);           // 75% 以上
}
