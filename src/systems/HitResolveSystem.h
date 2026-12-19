#pragma once
#include "../core/World.h"
#include "../components/singletonComponents/HitEventQueue.h"

struct HitFxQueue;
struct ReactionEventQueue;

// HitResolveSystem：流水线中 DamageSystem 之后、LevelSystem 之前。
// 作为 HitEventQueue 的最后消费者：把命中事实翻译成 HitFxQueue 的渲染参数、
// 无条件回收命中的子弹实体、并清空已消费的队列（含反应范围环子队列）。
// 只做"事实 → 表现参数"与实体归池，不扣血、不判定死亡、不写渲染通道。
class HitResolveSystem : public System {
public:
    void update(World& world, float dt) override;

private:
    // 函数功能：把一条子弹命中事实翻译成命中特效并入队
    // 参数：world — ECS 世界
    // 参数：ev — 子弹类命中事件（aggressor 必为子弹实体）
    // 参数：fx_queue — 命中特效队列
    // 返回值：无
    void emit_bullet_hit_fx(World& world, const HitEventQueue::HitEvent& ev,
                            HitFxQueue& fx_queue) const;

    // 函数功能：把本帧扩散/感电范围爆点翻译成环状特效，并清空对应子队列
    // 参数：world — ECS 世界
    // 参数：reaction_queue — 反应事件队列
    // 参数：fx_queue — 命中特效队列，可为空（为空时只清空子队列）
    // 返回值：无
    void emit_area_fx(World& world, ReactionEventQueue& reaction_queue,
                      HitFxQueue* fx_queue) const;
};
