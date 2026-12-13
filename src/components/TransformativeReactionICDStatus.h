#pragma once
#include <cstdint>
#include "../utils/ElementReactionRules.h"

// =====================================================================
//  TransformativeReactionICDStatus —— "剧变反应伤害冷却"组件
//
//  单一职责：
//    · 每个目标按 ReactionType 独立持有伤害窗口，避免不同反应互相占次数
//    · 与 ElementICDStatus（附着频率）完全正交：
//        - ElementICDStatus 决定"这次命中要不要挂元素"
//        - 本组件决定"这次剧变反应要不要跳伤害数字"
//      两者互不读取对方数据，仅由系统层同时查询。
//
//  规则（原神）：
//    · 0.5s 窗口内，超载 / 感电 最多结算 1 次
//    · 0.5s 窗口内，超导 / 每种扩散 最多结算 2 次
//    · 被拦截时反应照常发生（照常扣附着量、照常标记反应），只是不产生伤害
// =====================================================================
struct TransformativeReactionICDStatus {
    static constexpr float WINDOW = 0.5f;

    struct Bucket {
        float   timer = 0.0f;   // 剩余窗口时间，<=0 表示窗口未开启
        uint8_t used  = 0;      // 本窗口内已结算次数
    };

    Bucket buckets[REACTION_TYPE_COUNT];
};

// 函数功能：查询一种剧变反应在 0.5s 窗口内的伤害次数上限。
// 参数：rt — 反应类型
// 返回值：次数上限；非剧变反应返回 0
inline int transformative_icd_limit(ReactionType rt) {
    switch (rt) {
        case ReactionType::Overload:
        case ReactionType::ElectroCharged:
            return 1;
        case ReactionType::Superconduct:
        case ReactionType::SwirlPyro:
        case ReactionType::SwirlHydro:
        case ReactionType::SwirlElectro:
        case ReactionType::SwirlCryo:
            return 2;
        default:
            return 0;
    }
}

// 函数功能：每帧推进冷却窗口，到点后重置计数。
// 参数：icd — 剧变反应 ICD 组件
// 参数：dt — 本帧时长（秒）
// 返回值：无
inline void transformative_icd_tick(TransformativeReactionICDStatus& icd, float dt) {
    for (int i = 0; i < REACTION_TYPE_COUNT; ++i) {
        TransformativeReactionICDStatus::Bucket& b = icd.buckets[i];
        if (b.timer <= 0.0f) continue;
        b.timer -= dt;
        if (b.timer <= 0.0f) {
            b.timer = 0.0f;
            b.used  = 0;
        }
    }
}

// 函数功能：判定一次剧变反应伤害是否放行（放行则占用一次额度）。
// 参数：icd — 剧变反应 ICD 组件
// 参数：rt — 反应类型
// 返回值：true = 允许结算伤害；false = 本次伤害被冷却拦截
inline bool transformative_icd_allow(TransformativeReactionICDStatus& icd, ReactionType rt) {
    int group = static_cast<int>(rt);
    int limit = transformative_icd_limit(rt);
    if (limit <= 0 || group < 0 || group >= REACTION_TYPE_COUNT) return true;

    TransformativeReactionICDStatus::Bucket& b = icd.buckets[group];

    if (b.timer <= 0.0f) {   // 开启新窗口
        b.timer = TransformativeReactionICDStatus::WINDOW;
        b.used  = 0;
    }
    if (b.used >= static_cast<uint8_t>(limit)) return false;
    b.used = static_cast<uint8_t>(b.used + 1);
    return true;
}
