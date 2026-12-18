#include "InputSystem.h"
#include "../components/Transform.h"
#include "../components/Velocity.h"
#include "../components/Lifetime.h"
#include "../components/ElementPayload.h"
#include "../components/SphereCollider.h"
#include "../components/IdentityTag.h"
#include "../components/ElementStatus.h"
#include "../components/RenderInfo.h"
#include "../components/FacingDirection.h"
#include "../components/RangedAttack.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/BuffRegistry.h"
#include "../utils/ElementColor.h"
#include <cmath>
#include <algorithm>

InputState g_input;

// 函数功能：把本帧输入快照转成玩家移动/朝向/元素切换，递减 RangedAttack 冷却并在就绪时发射子弹。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒），用于递减射击冷却
// 返回值：无
void InputSystem::update(World& world, float dt) {
    // 玩家唯一：走 player_entity 缓存访问器，不扫全表
    const Entity player = player_entity(world);
    if (player == INVALID_ENTITY) return;

    auto* t    = world.get_component<Transform>(player);
    auto* v    = world.get_component<Velocity>(player);
    auto* face = world.get_component<FacingDirection>(player);
    auto* ri   = world.get_component<RenderInfo>(player);
    auto* ra   = world.get_component<RangedAttack>(player);
    auto* ps   = world.get_component<PlayerStats>(player);

    // ① 数字键 1~6 切换玩家元素。
    if (g_input.element_key >= 1 && g_input.element_key <= 6) {
        ElementType new_elem = s_key_to_elem[g_input.element_key];
        if (new_elem != ElementType::None) {
            if (ps) ps->current_element = new_elem;
            ElementColor c = get_element_color(new_elem);
            ri->color_r = c.r;
            ri->color_g = c.g;
            ri->color_b = c.b;
        }
    }

    // 移动：WASD
    v->vx = 0.0f;
    v->vy = 0.0f;
    if (g_input.move_up)    v->vy = -1.0f;
    if (g_input.move_down)  v->vy =  1.0f;
    if (g_input.move_left)  v->vx = -1.0f;
    if (g_input.move_right) v->vx =  1.0f;
    float len = sqrtf(v->vx * v->vx + v->vy * v->vy);
    if (len > 1.0f) { v->vx /= len; v->vy /= len; }

    // 朝向：跟随鼠标
    float dx = g_input.mouse_x - t->x;
    float dy = g_input.mouse_y - t->y;
    float dlen = sqrtf(dx * dx + dy * dy);
    if (dlen > 0.5f) {
        face->dx = dx / dlen;
        face->dy = dy / dlen;
    }

    // 射击：RangedAttack 冷却每帧递减（玩家无状态门控），就绪且有开火输入则射击
    if (ra && ra->remaining > 0.0f) ra->remaining -= dt;
    bool want_fire = g_input.mouse_click || g_input.mouse_right_click;
    if (want_fire && ra && ra->is_ready()) {
        // cooldown 已含 AttackSpeedUp 累乘效果，直接用作本次冷却时长
        ra->remaining = ra->cooldown;
        ElementType elem = ps ? ps->current_element
                              : (ra ? ra->element : ElementType::Pyro);
        if (elem == ElementType::None) elem = ElementType::Pyro;
        ElementStrength strength = g_input.mouse_right_click
                                     ? ElementStrength::Strong
                                     : ElementStrength::Weak;
        fire(world, t->x, t->y, face->dx, face->dy, ra, elem, strength, ps);
    }
}

// 函数功能：按 RangedAttack 配置与玩家倍率计算伤害，并通过公共工厂发射一颗玩家阵营子弹。
// 参数：world — ECS 世界
// 参数：from_x — 发射点 X
// 参数：from_y — 发射点 Y
// 参数：dir_x — 单位方向 X
// 参数：dir_y — 单位方向 Y
// 参数：ra — 玩家开火配置（伤害/弹速/出生偏移），可为 nullptr（用默认值兜底）
// 参数：elem — 子弹元素
// 参数：strength — 元素强度档
// 参数：ps — 玩家属性（读攻击倍率），可为 nullptr
// 返回值：无
void InputSystem::fire(World& world, float from_x, float from_y, float dir_x, float dir_y,
                       const RangedAttack* ra, ElementType elem, ElementStrength strength,
                       const PlayerStats* ps) {
    // 子弹伤害 = 组件基础伤害（ra->damage）× 攻击增益倍率（玩家 atk_dmg_mult，AttackUp 累乘）
    float damage = (ra ? ra->damage : 10.0f) * (ps ? ps->atk_dmg_mult : 1.0f);

    // 子弹颜色统一用元素颜色
    ElementColor bc = get_element_color(elem);

    // 走公共子弹工厂：玩家阵营；弹速/出生偏移取 RangedAttack 配置
    spawn_bullet(world, from_x, from_y, dir_x, dir_y,
                     ra ? ra->spawn_offset : 28.0f,
                     ra ? ra->speed : 520.0f, damage, elem, strength,
                     bc.r, bc.g, bc.b, Faction::Player);
}
