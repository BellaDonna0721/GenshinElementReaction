#pragma once
#include <cstdint>
#include <vector>
#include "../../utils/ElementType.h"

// =====================================================================
//  GameState —— 全局游戏状态（单例组件，挂 Entity 0）
//
//  职责：
//    · 游戏流程阶段（Playing / LevelComplete / GameOver / Victory）
//    · 当前关卡编号、累计分数
//    · 波次进度（wave_index / wave_timer / wave_spawned / all_waves_done）—— 关卡状态唯一真源
//    · 玩家基础属性配置 base（只读，spawn 初始化 / reset 恢复的单一真相源）
//      （玩家运行时战斗属性已迁移到玩家实体的 PlayerStats 组件）
//    · 已选增益列表（每关通关后追加，死亡后清零）
//    · 本关候选增益（LevelComplete 时由 LevelSystem 填入，等待 TS 选择）
//
//  不属于任何具体实体，因此挂在保留的单例实体 Entity 0 上。
// =====================================================================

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
    ElementDamageUp = 5,  // 元素反应伤害 +25%
    Shield          = 6,  // 护盾层数上限 +1
    MasteryUp       = 7,  // 元素精通 +5
    Count           = 8,  // 增益总数
};

struct GameState {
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

    // —— 玩家基础属性配置（只读，单一真相源）——
    // spawn_player 初始化读这里；LevelSystem::reset / load_level(reset_hp) 把玩家
    // 运行时字段从这里写回出厂值。玩家运行时当前值（被 buff 改写的）挂在玩家实体的
    // PlayerStats 组件上，GameState 不再持有任何运行时战斗字段。
    // 倍率类基础值恒为 1.0，也放这里以便 reset 统一恢复。
    struct PlayerBase {
        float       move_speed         = 200.0f;  // 玩家移速标量
        float       max_hp             = 100.0f;  // 生命上限
        int         shield_max         = 5;       // 护盾层数上限
        float       attack_cooldown    = 0.5f;    // 射击冷却基础时长（秒）
        float       bullet_base_damage = 10.0f;   // 子弹基础伤害
        float       elemental_mastery  = 2.0f;    // 元素精通基础值
        ElementType start_element      = ElementType::Pyro;  // 初始射击元素
        float       atk_dmg_mult       = 1.0f;    // 子弹伤害倍率基础值
        float       elem_dmg_mult      = 1.0f;    // 反应伤害倍率基础值
    } base;
};
