#include "HitResolveSystem.h"
#include "../components/Transform.h"
#include "../components/Velocity.h"
#include "../components/RenderInfo.h"
#include "../components/ElementPayload.h"
#include "../components/singletonComponents/HitFxQueue.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../gameplay/BulletPool.h"
#include "../utils/ElementColor.h"
#include <cmath>

// 命中特效参数：尺寸基准与 hit_type 编码，与 TS 侧 28 字节特效协议一一对应
namespace HitFxConst {
constexpr float   BASE_RADIUS = 20.0f;  // scale=1.0 对应的承受方渲染半径（像素）
constexpr uint8_t TYPE_ENTITY = 0;      // 命中实体（敌人 / 玩家）
constexpr uint8_t TYPE_WALL   = 1;      // 撞墙火花
constexpr uint8_t TYPE_RING   = 2;      // 扩散 / 感电传导范围环
}  // namespace HitFxConst

// 函数功能：结算本帧命中事实（范围环与命中特效入队、命中子弹归池、队列收尾清空）。
// 参数：world — ECS 世界
// 参数：dt — 未使用
// 返回值：无
void HitResolveSystem::update(World& world, float dt) {
    (void)dt;

    // 帧首清空上一帧特效：本系统是 HitFxQueue 的唯一写入方，wasm_api 在帧末读取该 vector
    HitFxQueue* fx_queue = world.get_component<HitFxQueue>(0);
    if (fx_queue) fx_queue->items.clear();

    // ① 范围环特效：ElementReactionSystem 本帧写入的爆点属纯渲染数据，转换后清空子队列
    ReactionEventQueue* reaction_queue = world.get_component<ReactionEventQueue>(0);
    if (reaction_queue) emit_area_fx(world, *reaction_queue, fx_queue);

    // ② 子弹命中事实 → 特效 + 归池；无论特效队列是否存在都必须归池并清空队列，
    //    否则子弹池会耗尽、命中事件会滞留到下一帧被重复消费。
    HitEventQueue* hit_queue = world.get_component<HitEventQueue>(0);
    if (!hit_queue) return;

    for (const auto& ev : hit_queue->events) {
        // 接触类事件（敌人接触玩家 / 玩家拾取）不涉及子弹，由各自系统消费
        if (ev.type != HitEventQueue::Type::BulletHitEnemy &&
            ev.type != HitEventQueue::Type::BulletHitWall &&
            ev.type != HitEventQueue::Type::BulletHitPlayer) continue;

        if (fx_queue) emit_bullet_hit_fx(world, ev, *fx_queue);
        release_bullet_entity(world, ev.aggressor);  // 命中 / 撞墙 / 命中玩家一律归池
    }

    // 本帧消费完毕，供下帧 CollisionSystem 重写
    hit_queue->events.clear();
}

// 函数功能：把一条子弹命中事实翻译成命中特效并入队。
// 参数：world — ECS 世界
// 参数：ev — 子弹类命中事件
// 参数：fx_queue — 命中特效队列
// 返回值：无
void HitResolveSystem::emit_bullet_hit_fx(World& world, const HitEventQueue::HitEvent& ev,
                                          HitFxQueue& fx_queue) const {
    // 值初始化：HitFx 是 28 字节传输结构，未写字段（含对齐填充）必须为 0
    HitFxQueue::HitFx fx{};
    fx.x = ev.x;
    fx.y = ev.y;

    // 载荷只决定颜色 / 元素 / 方向；缺失时按无元素兜底，不影响归池
    const ElementPayload* payload = world.get_component<ElementPayload>(ev.aggressor);
    const ElementType element = payload ? payload->element : ElementType::None;
    const ElementColor color  = get_element_color(element);
    fx.r = color.r;
    fx.g = color.g;
    fx.b = color.b;

    if (ev.type == HitEventQueue::Type::BulletHitWall) {
        fx.hit_type = HitFxConst::TYPE_WALL;
        fx.scale    = 1.0f;
    } else {
        fx.hit_type = HitFxConst::TYPE_ENTITY;
        // 尺寸系数按承受方渲染半径自适应（以 BASE_RADIUS 为 1.0 基准）
        const RenderInfo* victim_render = world.get_component<RenderInfo>(ev.victim);
        fx.scale = victim_render ? (victim_render->radius / HitFxConst::BASE_RADIUS) : 1.0f;
    }

    // 子弹元素与飞行方向：供客户端选择色调并把朝向性特效旋转到打击方向
    fx.element = static_cast<uint8_t>(element);
    if (const Velocity* vel = world.get_component<Velocity>(ev.aggressor)) {
        const float len = std::sqrt(vel->vx * vel->vx + vel->vy * vel->vy);
        if (len > 1e-6f) {
            fx.dir_x = vel->vx / len;
            fx.dir_y = vel->vy / len;
        }
    }

    fx_queue.items.push_back(fx);
}

// 函数功能：把本帧扩散/感电范围爆点翻译成环状特效，并清空对应子队列。
// 参数：world — ECS 世界
// 参数：reaction_queue — 反应事件队列
// 参数：fx_queue — 命中特效队列，可为空
// 返回值：无
void HitResolveSystem::emit_area_fx(World& world, ReactionEventQueue& reaction_queue,
                                    HitFxQueue* fx_queue) const {
    if (fx_queue) {
        // 扩散范围环：scale 传伤害半径，dir_x 传传播半径；水扩散伤害半径为 0，只画传播圈
        for (const auto& swirl : reaction_queue.swirl_fx) {
            const Transform* center = world.get_component<Transform>(swirl.center);
            if (!center) continue;  // 中心实体本帧已销毁：不再画环

            HitFxQueue::HitFx fx{};
            fx.x = center->x;
            fx.y = center->y;
            const ElementColor color = get_element_color(swirl.element);
            fx.r = color.r;
            fx.g = color.g;
            fx.b = color.b;
            fx.hit_type = HitFxConst::TYPE_RING;
            fx.scale    = swirl.damage_radius / HitFxConst::BASE_RADIUS;
            fx.dir_x    = swirl.spread_radius / HitFxConst::BASE_RADIUS;
            fx.element  = static_cast<uint8_t>(swirl.element);
            fx_queue->items.push_back(fx);
        }

        // 感电传导环：无伤害半径（scale 恒 0），只画 dir_x 传入的传导半径圈，元素固定为雷
        for (const auto& burst : reaction_queue.ec_fx) {
            const Transform* center = world.get_component<Transform>(burst.center);
            if (!center) continue;

            HitFxQueue::HitFx fx{};
            fx.x = center->x;
            fx.y = center->y;
            const ElementColor color = get_element_color(ElementType::Electro);
            fx.r = color.r;
            fx.g = color.g;
            fx.b = color.b;
            fx.hit_type = HitFxConst::TYPE_RING;  // 复用扩散范围环
            fx.scale    = 0.0f;
            fx.dir_x    = burst.radius / HitFxConst::BASE_RADIUS;
            fx.element  = static_cast<uint8_t>(ElementType::Electro);
            fx_queue->items.push_back(fx);
        }
    }

    // fx 队列缺失时也必须清空，避免爆点滞留到下一帧被重复结算/重复画环
    reaction_queue.swirl_fx.clear();
    reaction_queue.ec_fx.clear();
}
