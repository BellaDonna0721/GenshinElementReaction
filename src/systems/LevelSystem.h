#pragma once
#include "../systems/System.h"
#include "../components/singletonComponents/GameState.h"
#include "../gameplay/LevelConfig.h"
#include <cstdint>

// LevelSystem：流水线第 10 步（DamageSystem 之后、OutputSystem 之前），负责关卡加载、按波次刷怪、
// 通关判定与增益候选生成；所有进度存在 GameState 单例，系统本身无状态。
class LevelSystem : public System {
public:
    // 波次刷怪与通关判定。
    void update(World& world, float dt) override;

    // 加载指定关卡（1-based）；reset_hp=true 时回满血量（仅重新开始时使用）。
    void load_level(World& world, int level_number, bool reset_hp = false);

    // 以训练场配置加载场景：所有波次立即生成，怪物固定高血量且静止。
    void load_training(World& world, const LevelConfig& cfg);

    // 重置到第 1 关。
    void reset(World& world);

    // 应用增益并进入下一关。
    void apply_buff_and_next(World& world, BuffType buff);

private:
    // 按关卡配置重建场景（清场、墙体、玩家位置、波次状态与寻路网格）。
    void apply_level_config(World& world, const LevelConfig& cfg, bool reset_hp);
    // 刷出当前波次。
    void start_wave(World& world);
    // 通关结算（可能进入选增益或下一关）。
    void complete_level(World& world);
    // 随机生成 3 个不重复的增益候选。
    void pick_buff_choices(World& world);

    // 由 gs->level 推导关卡索引（0-based）。
    int level_index(World& world) const;
};
