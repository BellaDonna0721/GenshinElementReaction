#pragma once
#include <cstdint>
#include <vector>
#include "../../utils/ElementType.h"
#include "../../core/World.h"
#include "../IdentityTag.h"
#include "../PlayerStats.h"

// GameState —— 全局游戏状态（单例组件，挂 Entity 0）：流程阶段、关卡/分数、
// 波次进度（关卡状态唯一真源）、已选/候选增益、玩家基础属性 base（只读，reset 时写回）。
// 玩家运行时战斗属性在 PlayerStats 组件，不在此处。
// 末尾另附玩家实体访问器（player_entity / player_stats）：缓存玩家实体 ID，避免反复全表扫描。

enum class GamePhase : uint8_t {
    Playing       = 0,  // 游戏中
    LevelComplete = 1,  // 关卡通关，等待选增益
    GameOver      = 2,  // 玩家死亡
    Victory       = 3,  // 全部关卡完成，游戏胜利
};

// 增益类型（与 BuffRegistry 中的索引一一对应）
enum class BuffType : uint8_t {
    AttackUp        = 0,  // 攻击力 +20%
    AttackSpeedUp   = 1,  // 攻速 +15%（冷却 -15%）
    MoveSpeedUp     = 2,  // 移速 +15%
    MaxHpUp         = 3,  // 血量上限 +30
    Heal            = 4,  // 立即回复 50% 血量
    ElementDamageUp = 5,  // 元素伤害加成 +25%
    Shield          = 6,  // 护盾层数上限 +1
    MasteryUp       = 7,  // 元素精通 +5
    Count           = 8,  // 增益总数
};

struct GameState {
    // 玩家实体缓存：spawn_player 写入，各系统通过 player_entity() / player_stats() 读取。
    // 世界重建时 GameState 随之重建，缓存自动回到 INVALID_ENTITY，不会残留旧世界的实体 ID。
    Entity    player         = INVALID_ENTITY;

    GamePhase phase          = GamePhase::Playing;
    int       level          = 1;          // 当前关卡编号（从 1 开始）
    int       score          = 0;          // 累计分数
    bool      level_cleared  = false;      // 本关是否已通关
    bool      is_training    = false;      // 是否为训练模式（训练模式下 LevelSystem 不运行）

    // —— 波次进度（由 LevelSystem 读写，关卡状态唯一真源，系统本身无状态）——
    int   wave_index      = 0;             // 当前波次索引（0-based）
    float wave_timer      = 0.0f;          // 下一波开始倒计时（秒）
    bool  wave_spawned    = false;         // 本波已刷完，等待敌人全部消灭
    bool  all_waves_done  = false;         // 所有波次已刷完且敌人全灭

    std::vector<BuffType> active_buffs;    // 已选增益（死亡后清零）
    std::vector<BuffType> buff_choices;    // 本关候选增益（3 个，LevelComplete 时填入）

    // —— 玩家基础属性（只读单一真源）：spawn 初始化与 reset 恢复都读这里；倍率类基础值恒为 1.0 ——
    struct PlayerBase {
        float       move_speed         = 200.0f;  // 玩家移速标量
        float       max_hp             = 100.0f;  // 生命上限
        int         shield_max         = 5;       // 护盾层数上限
        float       attack_cooldown    = 0.5f;    // 射击冷却基础时长（秒）
        float       bullet_base_damage = 10.0f;   // 子弹基础伤害
        float       elemental_mastery  = 2.0f;    // 元素精通基础值
        ElementType start_element      = ElementType::Pyro;  // 初始射击元素
        float       atk_dmg_mult       = 1.0f;    // 子弹伤害倍率基础值
        float       elem_dmg_mult      = 1.0f;    // 元素伤害加成倍率基础值
    } base;
};

// =====================================================================
//  玩家实体访问器
//  玩家实体 ID 由 spawn_player 写入 GameState::player，各系统统一从这里取，
//  不再每帧用 world.query<..., IdentityTag>() 全表扫描再按身份过滤。
// =====================================================================

// 函数功能：取玩家实体 ID（读 GameState::player 缓存并做 O(1) 校验，缓存失效时回退全表扫描一次并修正缓存）
// 参数：world — ECS 世界
// 返回值：玩家实体 ID；当前世界没有玩家时返回 INVALID_ENTITY
inline Entity player_entity(World& world) {
    GameState* gs = world.get_component<GameState>(0);
    const Entity cached = gs ? gs->player : INVALID_ENTITY;

    // 校验：实体仍存活且身份仍是 Player（实体 ID 会被回收复用，防止缓存串到别的实体）
    if (cached != INVALID_ENTITY && world.is_alive(cached)) {
        const IdentityTag* id = world.get_component<IdentityTag>(cached);
        if (id && id->identity_type == Identity::Player) return cached;
    }

    // 缓存失效（世界重建 / 玩家被销毁 / 玩家来自非 spawn_player 途径）：扫一次并修正缓存
    Entity found = INVALID_ENTITY;
    for (Entity e : world.query<PlayerStats, IdentityTag>()) {
        const IdentityTag* id = world.get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) { found = e; break; }
    }
    if (gs) gs->player = found;
    return found;
}

// 函数功能：取玩家 PlayerStats 组件（运行时战斗属性：倍率 / 精通 / 护盾 / 当前元素）
// 参数：world — ECS 世界
// 返回值：玩家 PlayerStats 指针；当前世界没有玩家时返回 nullptr
inline PlayerStats* player_stats(World& world) {
    const Entity p = player_entity(world);
    return (p != INVALID_ENTITY) ? world.get_component<PlayerStats>(p) : nullptr;
}
