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
#include "../components/AttackCooldown.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/BuffRegistry.h"
#include "../utils/ElementColor.h"
#include <cmath>
#include <algorithm>

InputState g_input;

// 函数功能：把本帧输入快照转成玩家移动/朝向/元素切换，并在冷却就绪时发射子弹。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒），本函数未直接使用
// 返回值：无
void InputSystem::update(World& world, float dt) {
    // 注意：冷却递减已由流水线最前的 AttackCooldownSystem 统一完成，
    // 本系统只负责查 remaining → 触发 → 重置。
    GameState* gs = world.get_component<GameState>(0);

    // 用 IdentityTag 过滤玩家
    for (auto e : world.query<Transform, Velocity, FacingDirection, IdentityTag, RenderInfo, AttackCooldown>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id->identity_type != Identity::Player) continue;

        auto* t    = world.get_component<Transform>(e);
        auto* v    = world.get_component<Velocity>(e);
        auto* face = world.get_component<FacingDirection>(e);
        auto* ri   = world.get_component<RenderInfo>(e);
        auto* cd   = world.get_component<AttackCooldown>(e);
        auto* ps   = world.get_component<PlayerStats>(e);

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

        // 射击
        bool want_fire = g_input.mouse_click || g_input.mouse_right_click;
        if (want_fire && cd && cd->is_ready()) {
            // duration 已含 AttackSpeedUp 累乘效果，直接用作本次冷却时长
            cd->remaining = cd->duration;
            ElementType elem = ps ? ps->current_element : ElementType::Pyro;
            if (elem == ElementType::None) elem = ElementType::Pyro;
            ElementStrength strength = g_input.mouse_right_click
                                         ? ElementStrength::Strong
                                         : ElementStrength::Weak;
            fire(world, t->x, t->y, face->dx, face->dy, elem, strength, gs, ps);
        }
    }
}

// 函数功能：按玩家属性计算伤害，并通过公共工厂发射一颗玩家阵营子弹。
// 参数：world — ECS 世界
// 参数：from_x — 发射点 X
// 参数：from_y — 发射点 Y
// 参数：dir_x — 单位方向 X
// 参数：dir_y — 单位方向 Y
// 参数：elem — 子弹元素
// 参数：strength — 元素强度档
// 参数：gs — 全局状态（读基础伤害），可为 nullptr
// 参数：ps — 玩家属性（读攻击倍率），可为 nullptr
// 返回值：无
void InputSystem::fire(World& world, float from_x, float from_y, float dir_x, float dir_y,
                       ElementType elem, ElementStrength strength, GameState* gs,
                       const PlayerStats* ps) {
    // 子弹伤害 = 基础伤害（base 配置）× 攻击增益倍率（玩家 PlayerStats，AttackUp 累乘）
    float base_damage = (gs ? gs->base.bullet_base_damage : 10.0f)
                      * (ps ? ps->atk_dmg_mult : 1.0f);

    // 子弹颜色统一用元素颜色
    ElementColor bc = get_element_color(elem);

    // 走公共子弹工厂：玩家阵营、出生偏移 28px、速度 520
    spawn_bullet(world, from_x, from_y, dir_x, dir_y, 28.0f,
                     520.0f, base_damage, elem, strength,
                     bc.r, bc.g, bc.b, Faction::Player);
}
