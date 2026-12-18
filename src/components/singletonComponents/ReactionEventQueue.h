#pragma once
#include <vector>
#include "../../core/Entity.h"
#include "../../utils/ElementType.h"

// =====================================================================
//  ReactionEventQueue —— 全局元素反应事件队列（单例组件，挂 Entity 0）
//
//  设计动机：
//    反应事实（"谁身上发生了什么反应"）过去写在 ElementStatus::pending_reaction_mask
//    里，让光环组件兼任事件缓冲，且无法携带伤害/晶片等额外信息。
//    现在统一成事件队列：
//      · ElementReactionSystem 只负责"记录发生了什么"
//      · OutputSystem 折叠成位掩码写 RenderCommand（飘字）
//      · 后续可扩展：统计、成就、音效、杰片提示等
//
//  写入方：ElementReactionSystem
//  消费方：OutputSystem（events / swirl_fx / ec_fx 帧末清空）；DamageSystem（post_damage_shreds 伤害后清空）
// =====================================================================
struct ReactionEventQueue {
    // 子结构：单条反应事件（内聚在本队列中，非独立组件）
    struct ReactionEvent {
        Entity       target          = INVALID_ENTITY;      // 发生反应的目标
        ReactionType type            = ReactionType::None;  // 反应类型
        ElementType  damage_element  = ElementType::None;   // 该反应伤害的元素（无伤害则 None）
        float        amount          = 0.0f;                // 本次反应伤害（被 ICD 拦截则为 0）
        ElementType  shard_element   = ElementType::None;   // 结晶产出的晶片元素（非结晶则 None）
    };

    // 子结构：范围扩散的延迟减抗（本帧伤害全部结算后由 DamageSystem 提交）
    struct PendingShred {
        Entity      target  = INVALID_ENTITY;
        ElementType element = ElementType::None;
    };

    // 子结构：扩散爆点（同一条记录承载两个阶段的职责）：
    //   · 收集阶段：ElementReactionSystem 主循环写入 reaction / spread_gauge，作为
    //     settle_swirl_bursts 的结算输入（半径与 element 此时已由 reaction 一并算出）。
    //   · 渲染阶段：settle 消费后本条记录保留，OutputSystem 读 center / element / 半径
    //     转成像素范围环特效，帧末清空。
    struct SwirlBurstFx {
        Entity       center        = INVALID_ENTITY;
        ReactionType reaction      = ReactionType::None;  // 扩散反应类型（结算用，推导 element/半径）
        float        spread_gauge  = 0.0f;                 // 传播元素量（结算用）
        ElementType  element       = ElementType::None;    // 被扩散元素（fx 用）
        float        damage_radius = 0.0f;                 // fx 用；0 表示无范围伤害（水扩散）
        float        spread_radius = 0.0f;                 // fx 用
    };

    // 子结构：感电传导爆点（同一条记录承载两个阶段的职责）：
    //   · 结算阶段：感电 DoT 每成功一跳写入，主循环结束后由 settle_electrocharged_bursts
    //     统一结算半径内的其他水附着敌人（只伤害不附着，故不需携带元素量）。
    //   · 渲染阶段：OutputSystem 读 center / radius 转成像素范围环特效，帧末清空。
    struct ElectroChargedBurst {
        Entity center = INVALID_ENTITY;  // 传导中心（刚结算完 DoT 的敌人）
        float  radius = 0.0f;            // 判定半径（像素），判定时另加目标自身半径
    };

    std::vector<ReactionEvent> events;
    std::vector<PendingShred>  post_damage_shreds;
    std::vector<SwirlBurstFx>  swirl_fx;
    std::vector<ElectroChargedBurst> ec_fx;
};
