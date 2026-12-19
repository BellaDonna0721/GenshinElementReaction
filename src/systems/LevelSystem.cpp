#include "LevelSystem.h"
#include "../core/World.h"
#include "../components/Transform.h"
#include "../components/IdentityTag.h"
#include "../components/singletonComponents/GameState.h"
#include "../components/Health.h"
#include "../components/Velocity.h"
#include "../components/RenderInfo.h"
#include "../components/PlayerStats.h"
#include "../components/RangedAttack.h"
#include "../utils/ElementColor.h"
#include "../gameplay/SpawnPreset.h"
#include "../gameplay/EnemyManager.h"
#include "../gameplay/BulletPool.h"
#include "../gameplay/LevelLoader.h"
#include "../gameplay/BuffRegistry.h"
#include "../utils/PathFinder.h"
#include "../utils/Random.h"
#include <algorithm>

// 函数功能：由 gs->level 推导关卡索引（0-based），作为所有关卡索引的唯一来源。
// 参数：world — ECS 世界
// 返回值：levels 数组下标
int LevelSystem::level_index(World& world) const {
    const auto& levels = get_levels();
    if (levels.empty()) return 0;
    const GameState* gs = world.get_component<GameState>(0);
    int lv = gs ? gs->level : 1;
    int sz = static_cast<int>(levels.size());
    int idx = (lv - 1) % sz;
    if (idx < 0) idx += sz;  // 防御：level 异常为负时回绕
    return idx;
}

// 函数功能：重置全部关卡进度并回到第 1 关（玩家从 base 恢复出厂属性）。
// 参数：world — ECS 世界
// 返回值：无
void LevelSystem::reset(World& world) {
    GameState* gs = world.get_component<GameState>(0);
    if (gs) {
        gs->phase          = GamePhase::Playing;
        gs->level          = 1;
        gs->score          = 0;
        gs->level_cleared  = false;
        gs->active_buffs.clear();
        gs->buff_choices.clear();
        gs->is_training    = false;  // 进入关卡模式
        // 玩家运行时字段（被 buff 改写的）由下方 load_level(1, true) 从 base 写回出厂值
        // 波次进度重置
        gs->wave_index     = 0;
        gs->wave_timer     = 0.0f;
        gs->wave_spawned   = false;
        gs->all_waves_done = false;
    }

    load_level(world, 1, true);
}

// 函数功能：加载指定关卡：写入关卡编号后复用统一的建关流程。
// 参数：world — ECS 世界
// 参数：level_number — 关卡编号（1-based）
// 参数：reset_hp — true 时从 base 恢复全部玩家运行时字段并回满血
// 返回值：无
void LevelSystem::load_level(World& world, int level_number, bool reset_hp) {
    const auto& levels = get_levels();
    if (levels.empty()) return;

    // 先写入对外显示的关卡编号，后续关卡索引从 gs->level 推导（单一权威来源）
    if (GameState* gs = world.get_component<GameState>(0)) gs->level = level_number;

    apply_level_config(world, levels[level_index(world)], reset_hp);
}

// 函数功能：按关卡配置重建场景（清场、墙体、玩家位置、波次状态与寻路网格）。
// 参数：world — ECS 世界
// 参数：cfg — 关卡配置
// 参数：reset_hp — true 时从 base 恢复全部玩家运行时字段并回满血
// 返回值：无
void LevelSystem::apply_level_config(World& world, const LevelConfig& cfg, bool reset_hp) {
    GameState* gs = world.get_component<GameState>(0);

    if (gs) {
        gs->phase         = GamePhase::Playing;
        gs->level_cleared = false;
        gs->buff_choices.clear();

        // 重置波次状态（写回 GameState）
        gs->wave_index     = 0;
        gs->wave_timer     = cfg.waves.empty() ? 0.0f : cfg.waves[0].delay;
        gs->wave_spawned   = false;
        gs->all_waves_done = cfg.waves.empty();
    }

    // 清空旧敌人
    g_enemy_manager.clear_all(world);

    // 生成墙体：先清空旧墙体，再按配置生成
    // 墙体是静态实体，逐个销毁
    std::vector<Entity> walls;
    for (auto e : world.query<IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Wall) walls.push_back(e);
    }
    for (auto w : walls) world.destroy_entity(w);

    // 清空场上所有道具（结晶晶片等），避免跨关卡残留
    std::vector<Entity> pickups;
    for (auto e : world.query<IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Pickup) pickups.push_back(e);
    }
    for (auto p : pickups) world.destroy_entity(p);

    // 清空上一关残留子弹：池化实体必须走 release_bullet_entity 归还，
    std::vector<Entity> bullets;
    for (auto e : world.query<IdentityTag>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Bullet) bullets.push_back(e);
    }
    for (auto b : bullets) release_bullet_entity(world, b);

    for (const auto& wd : cfg.walls) {
        spawn_wall(world, wd.x, wd.y, wd.w, wd.h);
    }

    // 定位玩家：
    //   reset_hp=true （全量重开）→ 从 base 写回所有被 buff 改写的运行时字段（修掉"幽灵增益"），
    //                                 同时回满血、复位位置/元素/颜色；
    //   reset_hp=false（过关过渡）→ 保留 buff 累积值，仅复位位置/元素/颜色/无敌帧，当前血量继承。
    // 新世界还没有玩家实体，需要先创建；已有玩家则只做复位。玩家实体走缓存访问器，不扫全表。
    const Entity player = player_entity(world);
    if (player != INVALID_ENTITY) {
        auto* t  = world.get_component<Transform>(player);
        if (t) { t->x = cfg.player_spawn.x; t->y = cfg.player_spawn.y; }

        PlayerStats* ps = world.get_component<PlayerStats>(player);
        RenderInfo*  ri = world.get_component<RenderInfo>(player);
        Health*      hp = world.get_component<Health>(player);

        // 两分支都做：复位射击元素为初始元素 + 对应颜色 + 清无敌帧
        if (gs && ps) ps->current_element = gs->base.start_element;
        if (ri) {
            ElementType el = ps ? ps->current_element : ElementType::Pyro;
            ElementColor c = get_element_color(el);
            ri->color_r = c.r; ri->color_g = c.g; ri->color_b = c.b;
        }
        if (hp) hp->invincible_timer = 0.0f;

        // 全量重开：从 base 恢复所有运行时字段出厂值
        if (reset_hp && gs) {
            Velocity* vel = world.get_component<Velocity>(player);
            if (vel) vel->speed = gs->base.move_speed;
            if (hp) { hp->max_hp = gs->base.max_hp; hp->current_hp = gs->base.max_hp; }
            RangedAttack* ra = world.get_component<RangedAttack>(player);
            if (ra) ra->cooldown = gs->base.attack_cooldown;  // 清掉 AttackSpeedUp 累乘，恢复出厂冷却
            if (ps) {
                ps->elemental_mastery = gs->base.elemental_mastery;
                ps->shield_count      = 0;
                ps->shield_max        = gs->base.shield_max;
                ps->atk_dmg_mult      = gs->base.atk_dmg_mult;
                ps->elem_dmg_mult     = gs->base.elem_dmg_mult;
            }
        }
    } else {
        // 新世界还没有玩家实体：创建（缓存由 spawn_player 写入 GameState::player）
        spawn_player(world, cfg.player_spawn.x, cfg.player_spawn.y);
    }

    // 构建路径网格
    // 关卡墙矩形 → PathFinder 内部 grid，Boss Chase 态 A* 依赖
    PathFinder::build_grid(cfg.walls);
}

// 函数功能：以训练场配置加载场景：复用建关流程，所有波次立即生成，怪物高血量且静止。
// 参数：world — ECS 世界
// 参数：cfg — 训练场关卡配置
// 返回值：无
void LevelSystem::load_training(World& world, const LevelConfig& cfg) {
    if (GameState* gs = world.get_component<GameState>(0)) {
        gs->is_training = true;
        gs->level       = cfg.level_id;
    }

    apply_level_config(world, cfg, true);

    // 训练场没有波次推进：所有波次的生成点一次性铺开
    for (const WaveConfig& wave : cfg.waves) {
        for (const EnemySpawn& sp : wave.spawns) {
            const EnemyPreset* preset = get_enemy_preset(sp.preset_id);
            if (preset) g_enemy_manager.spawn(world, *preset, sp.x, sp.y);
        }
    }

    // 训练场怪物统一覆盖：高血量 + 静止
    constexpr float TRAINING_ENEMY_HP = 999999.0f;
    for (auto e : world.query<IdentityTag, Health, Velocity>()) {
        auto* id = world.get_component<IdentityTag>(e);
        if (!id || id->identity_type != Identity::Enemy) continue;

        Health* hp = world.get_component<Health>(e);
        if (hp) {
            hp->max_hp     = TRAINING_ENEMY_HP;
            hp->current_hp = TRAINING_ENEMY_HP;
        }

        Velocity* v = world.get_component<Velocity>(e);
        if (v) {
            v->vx         = 0.0f;
            v->vy         = 0.0f;
            v->speed      = 0.0f;
            v->speed_mult = 1.0f;
        }
    }
}

// 函数功能：刷出当前波次的全部敌人，并推进波次索引。
// 参数：world — ECS 世界
// 返回值：无
void LevelSystem::start_wave(World& world) {
    GameState* gs = world.get_component<GameState>(0);
    if (!gs) return;

    const auto& levels = get_levels();
    const LevelConfig& cfg = levels[level_index(world)];
    if (gs->wave_index >= static_cast<int>(cfg.waves.size())) {
        gs->all_waves_done = true;
        return;
    }

    // 一次性刷出本波所有敌人（每个 spawn 位置固定一只）
    const WaveConfig& wave = cfg.waves[gs->wave_index];
    for (const auto& sp : wave.spawns) {
        const EnemyPreset* preset = get_enemy_preset(sp.preset_id);
        if (preset) {
            g_enemy_manager.spawn(world, *preset, sp.x, sp.y);
        }
    }

    // 标记本波已刷完，等待玩家杀光后再推进下一波
    gs->wave_index++;
    gs->wave_spawned = true;
}

// 函数功能：推进波次刷怪状态机并判定通关。
// 参数：world — ECS 世界
// 参数：dt — 帧时间（秒）
// 返回值：无
void LevelSystem::update(World& world, float dt) {
    GameState* gs = world.get_component<GameState>(0);
    if (!gs) return;

    // 训练模式下不运行关卡逻辑
    if (gs->is_training) return;

    // 非 Playing 阶段不处理
    if (gs->phase != GamePhase::Playing) return;
    if (gs->level_cleared) return;

    const auto& levels = get_levels();
    if (levels.empty()) return;
    const LevelConfig& cfg = levels[level_index(world)];

    // 波次状态机：A) 本波刷完等敌人全灭；B) 扣 delay 倒计时，归零后 start_wave。
    if (!gs->all_waves_done) {
        if (gs->wave_spawned) {
            // 等本波敌人全灭，再开始下一波 delay
            if (g_enemy_manager.alive_count(world) == 0) {
                if (gs->wave_index < static_cast<int>(cfg.waves.size())) {
                    gs->wave_timer = cfg.waves[gs->wave_index].delay;
                    gs->wave_spawned = false;
                } else {
                    // 最后一波也刷完且敌人全灭
                    gs->all_waves_done = true;
                }
            }
        } else {
            // 扣 delay 倒计时，归零刷本波
            gs->wave_timer -= dt;
            if (gs->wave_timer <= 0.0f) {
                start_wave(world);
            }
        }
    }

    // 通关判定：所有波次完成且场上无敌人。
    if (gs->all_waves_done && g_enemy_manager.alive_count(world) == 0) {
        complete_level(world);
    }
}

// 函数功能：通关结算：最后一关直接胜利，is_getbuff 关进入选增益，否则进入下一关。
// 参数：world — ECS 世界
// 返回值：无
void LevelSystem::complete_level(World& world) {
    GameState* gs = world.get_component<GameState>(0);
    if (!gs) return;
    if (gs->level_cleared) return;  // 幂等：同一帧只触发一次通关
    gs->level_cleared = true;

    const auto& levels = get_levels();
    const int current_index = level_index(world);

    // 最后一关全部敌人被消灭后直接获胜，不进入下一关，也不再选择最终增益
    if (current_index + 1 >= static_cast<int>(levels.size())) {
        gs->phase = GamePhase::Victory;
        gs->buff_choices.clear();
        return;
    }

    const LevelConfig& cfg = levels[current_index];
    if (cfg.is_getbuff) {
        // 通关后给增益：进入 LevelComplete，等待选增益
        gs->phase = GamePhase::LevelComplete;
        pick_buff_choices(world);
    } else {
        // 普通关：直接进入下一关
        load_level(world, gs->level + 1);
    }
}

// 函数功能：随机抽取 3 个不重复的增益候选写入 GameState。
// 参数：world — ECS 世界
// 返回值：无
void LevelSystem::pick_buff_choices(World& world) {
    GameState* gs = world.get_component<GameState>(0);
    if (!gs) return;

    // 从所有增益中随机选 3 个不重复的
    std::vector<int> indices;
    for (int i = 0; i < BuffRegistry::count(); i++) indices.push_back(i);

    // Fisher-Yates 洗牌取前 3
    for (int i = static_cast<int>(indices.size()) - 1; i > 0; i--) {
        int j = game_random::range_int(0, i);
        std::swap(indices[i], indices[j]);
    }

    gs->buff_choices.clear();
    for (int i = 0; i < 3 && i < static_cast<int>(indices.size()); i++) {
        gs->buff_choices.push_back(static_cast<BuffType>(indices[i]));
    }
}

// 函数功能：应用增益（就地改玩家组件字段）并进入下一关。
// 参数：world — ECS 世界
// 参数：buff — 选中的增益
// 返回值：无
void LevelSystem::apply_buff_and_next(World& world, BuffType buff) {
    GameState* gs = world.get_component<GameState>(0);
    if (!gs) return;

    gs->active_buffs.push_back(buff);

    // 玩家实体：走 player_entity 缓存访问器，不扫全表
    const Entity player = player_entity(world);

    // 所有增益效果直接写到玩家对应组件字段（无中间缓存），各系统每帧直接读。
    // 选增益 → 就地改字段；死亡重开 → load_level(reset_hp) 从 base 写回出厂值。
    if (player != INVALID_ENTITY) {
        const float v = BuffRegistry::get(buff).value;
        switch (buff) {
            case BuffType::AttackUp: {
                PlayerStats* ps = world.get_component<PlayerStats>(player);
                if (ps) ps->atk_dmg_mult *= (1.0f + v);
                break;
            }
            case BuffType::AttackSpeedUp: {
                // 累乘：射击冷却 ×(1 - v)，选得越多冷却越短（常规乘算）
                RangedAttack* ra = world.get_component<RangedAttack>(player);
                if (ra) ra->cooldown *= (1.0f - v);
                break;
            }
            case BuffType::ElementDamageUp: {
                PlayerStats* ps = world.get_component<PlayerStats>(player);
                if (ps) ps->elem_dmg_mult += v;
                break;
            }
            case BuffType::MasteryUp: {
                PlayerStats* ps = world.get_component<PlayerStats>(player);
                if (ps) ps->elemental_mastery += v;
                break;
            }
            case BuffType::MaxHpUp: {
                Health* hp = world.get_component<Health>(player);
                if (hp) hp->max_hp += v;
                break;
            }
            case BuffType::Heal: {
                Health* hp = world.get_component<Health>(player);
                if (hp) hp->current_hp = std::min(hp->max_hp, hp->current_hp + hp->max_hp * v);
                break;
            }
            case BuffType::Shield: {
                PlayerStats* ps = world.get_component<PlayerStats>(player);
                if (ps) ps->shield_max++;
                break;
            }
            case BuffType::MoveSpeedUp: {
                Velocity* vel = world.get_component<Velocity>(player);
                if (vel) vel->speed *= (1.0f + v);
                break;
            }
            default: break;
        }
    }

    // 进入下一关
    load_level(world, gs->level + 1);
}
