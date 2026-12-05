#pragma once
#include <cstdint>
#include "../utils/ElementType.h"

// ElementICDStatus —— 元素命中冷却（ICD）组件：每个目标实体独立持有
// 7(元素) × 2(档位) = 14 组 {timer, counter}，控制同一元素+档位的附着频率。
// 与 ElementStatus（光环）正交，本组件只决定"这次命中放不放行"。
//
// 规则（每组独立）：
//   · timer<=0 停表；首次命中开启新一轮（2.5s, counter=0）
//   · 每次命中 counter += 1（被拦截也计入），counter%3==1 时放行（序列 1,4,7…）
//   · 周期结束 timer/counter 归零，下次命中重启
//   · 被拦截的命中不挂元素、不触发反应
struct ElementICDStatus {
    static constexpr int ELEM_DIM = 7;  // None=0 + 六元素，直接用枚举值做下标
    static constexpr int GEAR_DIM = 2;  // 0=Weak/Medium；1=Strong（项目实际只用 Weak/Strong 两档，ExtraStrong 未使用）

    struct CounterSlot {
        float timer   = 0.0f;  // 当前周期剩余时间（秒），<=0 表示停表
        int   counter = 0;     // 本轮命中计数
    };
    CounterSlot icd_counters[ELEM_DIM][GEAR_DIM];  // [元素枚举值][档位]

    static constexpr float CYCLE_SECONDS = 2.5f;   // 每轮周期（秒）
};

// ICD 组件 API：只读写本组件自身数据，不触碰 ElementStatus（每帧调度由 ElementReactionSystem 负责）。

// 函数功能：每帧递减各槽 timer，归零时清零 counter（None 槽跳过）
// 参数：icd — 目标实体的 ICD 状态
// 参数：dt — 帧时长（秒）
// 返回值：无
inline void icd_decay_tick(ElementICDStatus& icd, float dt) {
    for (int ei = 1; ei < ElementICDStatus::ELEM_DIM; ++ei) {
        for (int gi = 0; gi < ElementICDStatus::GEAR_DIM; ++gi) {
            ElementICDStatus::CounterSlot& s = icd.icd_counters[ei][gi];
            if (s.timer > 0.0f) {
                s.timer -= dt;
                if (s.timer <= 0.0f) {
                    s.timer   = 0.0f;
                    s.counter = 0;
                }
            }
        }
    }
}

// 函数功能：判定一次命中是否通过 ICD（None 或越界元素直接放行）
// 参数：icd — 目标实体的 ICD 状态
// 参数：trigger — 触发元素
// 参数：strength — 攻击强度档
// 返回值：放行返回 true；否则 false（该次命中不挂元素、不触发反应）
inline bool icd_hit_allowed(ElementICDStatus& icd, ElementType trigger, ElementStrength strength) {
    int ei = static_cast<int>(trigger);
    if (ei <= 0 || ei >= ElementICDStatus::ELEM_DIM) return true;
    int gi = (strength == ElementStrength::Strong) ? 1 : 0;

    ElementICDStatus::CounterSlot& s = icd.icd_counters[ei][gi];

    // 新一轮启动
    if (s.timer <= 0.0f) {
        s.timer   = ElementICDStatus::CYCLE_SECONDS;
        s.counter = 0;
    }

    s.counter += 1;
    return (s.counter % 3 == 1);
}
