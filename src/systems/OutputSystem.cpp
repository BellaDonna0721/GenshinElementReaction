#include "OutputSystem.h"
#include "../components/Transform.h"
#include "../components/ElementStatus.h"
#include "../components/ElementPayload.h"
#include "../components/RenderInfo.h"
#include "../components/FacingDirection.h"
#include "../components/Health.h"
#include "../components/IdentityTag.h"
#include "../components/BoxCollider.h"
#include "../components/EnemyAI.h"
#include "../components/Velocity.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/GameState.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../utils/ElementReactionRules.h"
#include <cmath>

std::vector<RenderCommand>   g_render_commands;
std::vector<HealthBarInfo>   g_health_bars;
std::vector<WallRenderInfo>  g_walls;

// 渲染数据打包：把浮点状态归一化成 0~255 整数下发（文件内私有）
namespace OutputPacking {
    // 函数功能：把附着元素量打包成 0~255 的进度条比例（gauge / initial_gauge，所有档位都从 100% 起）。
    // 参数：s — 附着槽
    // 返回值：归一化后的 uint8 比例
    inline uint8_t pack_progress_ratio(const ElementStatus::AttachedSlot& s) {
        if (s.initial_gauge <= 0.0001f) return 0;
        float ratio = s.gauge / s.initial_gauge;
        if (ratio <= 0.0f) return 0;
        if (ratio >= 1.0f) return 255;
        return static_cast<uint8_t>(ratio * 255.0f);
    }

    // 函数功能：把血量比例打包成 0~255。
    // 参数：current — 当前血量
    // 参数：max_hp — 最大血量
    // 返回值：归一化后的 uint8 比例
    inline uint8_t pack_hp_ratio(float current, float max_hp) {
        if (max_hp <= 0.0001f) return 0;
        float ratio = current / max_hp;
        if (ratio <= 0.0f) return 0;
        if (ratio >= 1.0f) return 255;
        return static_cast<uint8_t>(ratio * 255.0f);
    }

    // 函数功能：把冻元素量打包成 0~255（gauge / initial_gauge）。
    // 参数：fz — 冻结状态
    // 返回值：归一化后的 uint8 比例
    inline uint8_t pack_frozen_ratio(const ElementStatus::FrozenState& fz) {
        if (fz.initial_gauge <= 0.0001f) return 0;
        float ratio = fz.gauge / fz.initial_gauge;
        if (ratio <= 0.0f) return 0;
        if (ratio >= 1.0f) return 255;
        return static_cast<uint8_t>(ratio * 255.0f);
    }
}  // namespace OutputPacking

// 函数功能：构建本帧渲染/血条/墙体通道（只读组件，不修改任何实体、子弹池或事件队列）。
// 参数：world — ECS 世界
// 参数：dt — 未使用
// 返回值：无
void OutputSystem::update(World& world, float dt) {
    (void)dt;
    g_render_commands.clear();
    g_health_bars.clear();
    g_walls.clear();

    // 本帧元素反应事件（ElementReactionSystem 写入，本系统折叠成飘字位掩码后清空）
    ReactionEventQueue* reaction_queue = world.get_component<ReactionEventQueue>(0);

    for (auto e : world.query<Transform, RenderInfo, IdentityTag>()) {
        auto* t  = world.get_component<Transform>(e);
        auto* ri = world.get_component<RenderInfo>(e);
        auto* id = world.get_component<IdentityTag>(e);

        // 墙体走独立矩形通道，不写入 RenderCommand。
        if (id->identity_type == Identity::Wall) {
            auto* rc = world.get_component<BoxCollider>(e);
            if (rc) {
                WallRenderInfo wi;
                wi.x      = t->x;
                wi.y      = t->y;
                wi.width  = rc->width;
                wi.height = rc->height;
                wi.r      = ri->color_r;
                wi.g      = ri->color_g;
                wi.b      = ri->color_b;
                wi.a      = ri->color_a;
                g_walls.push_back(wi);
            }
            continue;
        }

        RenderCommand cmd = {};
        cmd.x            = t->x;
        cmd.y            = t->y;
        cmd.radius       = ri->radius;
        cmd.r            = ri->color_r;
        cmd.g            = ri->color_g;
        cmd.b            = ri->color_b;
        cmd.a            = ri->color_a;
        cmd.entity_type  = static_cast<uint8_t>(id->identity_type);
        cmd.element1_type  = 0;
        cmd.element2_type  = 0;
        cmd.element1_gauge = 0;
        cmd.element2_gauge = 0;
        cmd.reaction_mask_lo = 0;
        cmd.reaction_mask_hi = 0;
        cmd.reaction_mask_2  = 0;
        cmd.reaction_mask_3  = 0;
        cmd.facing_dx = 0.0f;
        cmd.facing_dy = 0.0f;
        // 实体 ID 低 16 位：客户端据此判断特效归属实体是否仍存活，
        // 避免敌人死亡后仍有霜爆/闪电等附着特效残留播放。
        cmd.entity_id = static_cast<uint16_t>(e & 0xFFFF);
        // 循环动画相位种子：由实体 ID 派生且逐帧稳定，客户端据此错开同屏史莱姆的蹦跳节奏
        cmd.anim_seed = static_cast<uint8_t>((e * 37u) & 0xFF);

        auto* elem = world.get_component<ElementStatus>(e);
        if (elem) {
            if (id->identity_type == Identity::Enemy) {
                // 紧凑有效附着槽：元素1=内实心环，元素2=外虚线环（仅共存时）。
                // 避免 slots[0] 被清空后，仅剩的槽只显示在外圈、内圈为空的视觉问题。
                const ElementStatus::AttachedSlot* valid[2] = {nullptr, nullptr};
                int n_valid = 0;
                for (int i = 0; i < 2 && n_valid < 2; ++i) {
                    const ElementStatus::AttachedSlot& s = elem->attached_slots[i];
                    if (!s.is_valid()) continue;
                    if (!is_attachable_element(s.type)) continue;
                    valid[n_valid++] = &s;
                }
                if (n_valid >= 1) {
                    cmd.element1_type  = static_cast<uint8_t>(valid[0]->type);
                    cmd.element1_gauge = OutputPacking::pack_progress_ratio(*valid[0]);
                }
                if (n_valid >= 2) {
                    cmd.element2_type  = static_cast<uint8_t>(valid[1]->type);
                    cmd.element2_gauge = OutputPacking::pack_progress_ratio(*valid[1]);
                }

                // 冻结状态：冻元素表现为冰附着，用 bullet_strength 字段传递冻结标志
                // （该字段对敌人恒为 0，复用为 0=正常 1=冻结）
                if (elem->frozen.is_frozen && elem->frozen.gauge > 0.0f) {
                    cmd.bullet_strength = 1;  // 冻结标志
                    uint8_t frozen_gauge = OutputPacking::pack_frozen_ratio(elem->frozen);
                    // 冻元素作为内圈主光环（表现为冰），藏元素作为外圈
                    if (n_valid == 0) {
                        // 只有冻元素，无藏元素
                        cmd.element1_type  = static_cast<uint8_t>(ElementType::Cryo);
                        cmd.element1_gauge = frozen_gauge;
                    } else {
                        // 冻元素 + 藏元素：冻元素占内圈，藏元素占外圈
                        // 把原有 valid[0] 移到外圈
                        cmd.element2_type  = cmd.element1_type;
                        cmd.element2_gauge = cmd.element1_gauge;
                        cmd.element1_type  = static_cast<uint8_t>(ElementType::Cryo);
                        cmd.element1_gauge = frozen_gauge;
                    }
                }

                // 本帧反应事件 → 折叠成 uint32 位掩码写 RenderCommand（位下标 = ReactionType）
                // 拆成 4 个字节，TS 侧拼成完整掩码；同目标同反应只占一位
                if (reaction_queue) {
                    uint32_t mask = 0;
                    for (const auto& rev : reaction_queue->events) {
                        if (rev.target != e) continue;
                        int idx = static_cast<int>(rev.type);
                        if (idx > 0 && idx < REACTION_TYPE_COUNT) mask |= (1u << idx);
                    }
                    if (mask != 0) {
                        cmd.reaction_mask_lo = static_cast<uint8_t>(mask & 0xFF);
                        cmd.reaction_mask_hi = static_cast<uint8_t>((mask >> 8) & 0xFF);
                        cmd.reaction_mask_2  = static_cast<uint8_t>((mask >> 16) & 0xFF);
                        cmd.reaction_mask_3  = static_cast<uint8_t>((mask >> 24) & 0xFF);
                    }
                }
            }
        }

        // 血条：仅敌人显示（玩家血条预留）。
        Health* hp = world.get_component<Health>(e);
        if (hp && id->identity_type == Identity::Enemy) {
            HealthBarInfo hbi;
            hbi.x     = t->x;
            hbi.y     = t->y - ri->radius - 12.0f;  // 头顶上方
            hbi.width = ri->radius * 2.0f;            // 宽度=敌人直径
            hbi.ratio = OutputPacking::pack_hp_ratio(hp->current_hp, hp->max_hp);
            // 从 EnemyAI 读取敌人预设 ID，用于血条上方显示类型名
            EnemyAI* ai = world.get_component<EnemyAI>(e);
            hbi.preset_id = ai ? ai->preset_id : 0;
            // 敌人本体元素类型写入独立字段，供 TS 侧选择对应元素史莱姆贴图
            cmd.element_type = ai ? ai->element_type : 0;
            g_health_bars.push_back(hbi);
        }

        auto* face = world.get_component<FacingDirection>(e);
        if (face && id->identity_type == Identity::Player) {
            cmd.facing_dx = face->dx;
            cmd.facing_dy = face->dy;
        }

        // 玩家护盾标记：复用 bullet_strength 字段（玩家恒为0），写入当前护盾层数
        // TS 侧据此绘制土黄色护盾圆圈（0=无护盾，1~5=护盾层数）
        if (id->identity_type == Identity::Player) {
            PlayerStats* ps = world.get_component<PlayerStats>(e);
            if (ps) {
                cmd.bullet_strength = static_cast<uint8_t>(std::min(ps->shield_count, 255));
            }
        }

        // 子弹特效标记：如果是子弹且带 ElementPayload → 写入 bullet_strength
        // 渲染层据此画外层火焰环（仅 Strong/ExtraStrong 有特效）
        if (id->identity_type == Identity::Bullet) {
            auto* payload = world.get_component<ElementPayload>(e);
            if (payload) {
                cmd.bullet_strength = static_cast<uint8_t>(payload->strength);
            }
            // 将子弹速度方向写入 facing_dx/dy（复用现有字段，供 TS 侧绘制飞行拖尾）
            auto* vel = world.get_component<Velocity>(e);
            if (vel) {
                float len = std::sqrt(vel->vx * vel->vx + vel->vy * vel->vy);
                if (len > 1e-6f) {
                    cmd.facing_dx = vel->vx / len;
                    cmd.facing_dy = vel->vy / len;
                }
            }
        }

        g_render_commands.push_back(cmd);
    }

    // 反应事件在本系统折叠成位掩码后清空，供下帧 ElementReactionSystem 重写；
    // 命中特效、范围环特效、子弹归池与 HitEventQueue 收尾统一由 HitResolveSystem 负责。
    if (reaction_queue) reaction_queue->events.clear();
}
