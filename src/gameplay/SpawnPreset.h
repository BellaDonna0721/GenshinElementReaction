#pragma once
#include "../core/World.h"
#include "../utils/ElementType.h"
#include "../components/EnemyAI.h"
#include <cstdint>

// 敌人生成预设：把不同种类敌人的差异全部抽成配置数据（ECS 组合优于继承），每个实例即一种敌人原型。
struct EnemyPreset {
    // 预设编号（与 levels.json / 编辑器 preset_id 对应，血条类型名显示用）
    uint8_t         preset_id;

    // 元素附着状态
    ElementType     element;   // 本体元素（决定抗性/染色；Anemo / Geo 不可附着，故无初始附着）
    ElementStrength strength;  // 元素强度档（Weak / Medium / Strong / ExtraStrong）

    // 战斗数值
    float           max_hp;    // 最大血量（Health 组件初始值）

    // 外形
    float       radius;        // 半径（像素），碰撞与视觉一致

    // 颜色
    uint8_t     color_r;       // 红通道 0~255
    uint8_t     color_g;       // 绿通道 0~255
    uint8_t     color_b;       // 蓝通道 0~255

    // 冻结免疫（false 时冻元素立即消失）
    bool        can_be_frozen = true;

    // —— AI 参数：配置唯一真源，生成时由 spawn_enemy 写入组件，运行期系统只读组件 ——
    AIType      ai_type        = AIType::RandomPatrol;  // AI 行为（小怪随机巡逻，Boss 用状态机）
    float       move_speed     = 60.0f;   // 移动速度（像素/秒）
    float       alert_radius   = 180.0f;  // 警戒半径（像素）
    float       attack_radius  = 36.0f;   // 接触伤害判定半径（像素）
    float       attack_power   = 10.0f;   // 每次接触伤害
    int         score_value    = 10;      // 击杀得分
    float       attack_cooldown = 0.6f;   // 攻击间隔（秒）

    // —— 巡逻配置（小怪随机巡逻 / Boss 状态机 Patrol 态共用同一个 PatrolAI）——
    float       patrol_interval = 2.5f;   // 换点间隔（秒）
    float       patrol_radius   = 100.0f; // 巡逻半径（像素）

    // —— 状态机专用（仅 ai_type==StateMachine 时由 spawn_enemy 消费）——
    float       flee_hp_ratio   = 0.25f;  // 血量比例低于此值进入逃跑

    // —— 领地半径（写入 PatrolAI::leash_radius，限制目标点不超出出生点范围）——
    float       leash_radius    = 200.0f; // 目标点距出生点的上限（像素）

    // —— 远程射击（仅 can_ranged_attack=true 时挂载 RangedAttack 组件，当前 Boss 用）——
    bool        can_ranged_attack = false; // 是否启用远程射击
    float       ranged_cooldown   = 1.2f;  // 射击间隔（秒）
    float       ranged_damage     = 15.0f; // 单发基础伤害
    float       ranged_speed      = 360.0f;// 子弹速度（像素/秒）
    float       ranged_range      = 320.0f;// 射程（像素，玩家超出不射击）
};

// 内置敌人预设：元素量/时长统一按原神模型查表，不要手填 decay_rate。

// 火史莱姆：Pyro 弱元素，白色圆身体（外层亮橙红元素光环），标准 20px 体型
inline const EnemyPreset ENEMY_PYRO = {
    0,                          // preset_id
    ElementType::Pyro,
    ElementStrength::Weak,
    50.0f,                      // 最大血量
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 水史莱姆：Hydro 弱元素，白色圆，标准 20px 体型
inline const EnemyPreset ENEMY_HYDRO = {
    1,                          // preset_id
    ElementType::Hydro,
    ElementStrength::Weak,
    50.0f,                      // 最大血量
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 冰史莱姆：Cryo 中元素，白色圆，体型更大 22px，血更厚
inline const EnemyPreset ENEMY_CRYO = {
    2,                          // preset_id
    ElementType::Cryo,
    ElementStrength::Medium,
    80.0f,                      // 最大血量
    22.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 测试木桩：Hydro 弱元素，血量极高，静止且不造成伤害（用于长时间测试元素反应/冻结）；不参与 preset_id 映射
inline const EnemyPreset ENEMY_TEST = {
    255,                        // preset_id（无编号，仅供直接生成）
    ElementType::Hydro,
    ElementStrength::Weak,
    99999.0f,                   // 最大血量（测试用）
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    0.0f,                       // 移动速度（木桩不移动）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    0.0f,                      // 每次接触伤害（木桩不攻击）
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 雷史莱姆：Electro 弱元素，白色圆，标准 20px 体型
inline const EnemyPreset ENEMY_ELECTRO = {
    4,                          // preset_id
    ElementType::Electro,
    ElementStrength::Weak,
    50.0f,                      // 最大血量
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 风史莱姆：Anemo 本体，风元素不可附着故无初始光环，标准 20px 体型
inline const EnemyPreset ENEMY_ANEMO = {
    5,                          // preset_id
    ElementType::Anemo,
    ElementStrength::Weak,
    50.0f,                      // 最大血量
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 岩史莱姆：Geo 本体，岩元素不可附着故无初始光环，标准 20px 体型
inline const EnemyPreset ENEMY_GEO = {
    6,                          // preset_id
    ElementType::Geo,
    ElementStrength::Weak,
    50.0f,                      // 最大血量
    20.0f,                      // 体型半径（像素）
    255, 255, 255,              // 颜色 RGB
    true,                       // 可被冻结
    AIType::RandomPatrol,       // AI 行为
    60.0f,                      // 移动速度（像素/秒）
    180.0f,                     // 警戒半径（像素）
    36.0f,                      // 接触伤害半径（像素）
    10.0f,                      // 每次接触伤害
    10,                         // 击杀得分
    0.6f,                       // 攻击间隔（秒）
};

// 大型雷史莱姆（Boss）：Electro 中元素，大体型 36px、300 血、高攻高分，带状态机与远程射击
inline const EnemyPreset ENEMY_BOSS = {
    3,                          // preset_id
    ElementType::Electro,
    ElementStrength::Medium,
    300.0f,                     // 最大血量
    36.0f,                      // 体型半径（像素，大体型）
    180, 120, 220,              // 颜色 RGB（紫色）
    true,                       // 可被冻结
    AIType::StateMachine,       // AI 行为（Boss 用状态机）
    100.0f,                      // 移动速度（像素/秒）
    300.0f,                     // 警戒半径（像素）
    50.0f,                      // 接触伤害半径（像素）
    20.0f,                      // 每次接触伤害（高伤害）
    100,                        // 击杀得分（高分）
    0.6f,                       // 攻击间隔（秒）
    3.0f,                       // 换点间隔（秒）
    100.0f,                     // 巡逻半径（像素）
    0.25f,                      // 逃跑血量比例阈值
    400.0f,                     // 领地半径（像素，匹配 Boss 活动空间）
    true,                       // 启用远程射击（Chase 态发射子弹）
    1.2f,                       // 射击间隔（秒）
    15.0f,                      // 单发基础伤害
    360.0f,                     // 子弹速度（像素/秒）
    300.0f,                     // 射程（像素）
};

// 函数功能：按 preset_id 取敌人预设（levels.json / 编辑器 / wasm 共用的唯一映射真源）
// 参数：preset_id — 敌人预设 ID（0=火史莱姆 1=水史莱姆 2=冰史莱姆 3=大型雷史莱姆 4=雷史莱姆 5=风史莱姆 6=岩史莱姆）
// 返回值：对应预设指针；未知 preset_id 返回 nullptr
const EnemyPreset* get_enemy_preset(int preset_id);

// 函数功能：生成玩家实体（标准配置，无变体）
// 参数：world — 世界
// 参数：x/y — 生成位置
// 返回值：玩家实体 ID
Entity spawn_player(World& world, float x, float y);

// 函数功能：按预设组装并生成敌人实体
// 参数：world — 世界
// 参数：x/y — 生成位置
// 参数：preset — 敌人预设
// 返回值：敌人实体 ID
Entity spawn_enemy(World& world, float x, float y, const EnemyPreset& preset);

// 函数功能：生成静态矩形墙体实体（无速度/血量/元素状态）
// 参数：world — 世界
// 参数：x/y — 矩形中心世界坐标
// 参数：w/h — 矩形宽高（像素）
// 返回值：墙体实体 ID
Entity spawn_wall(World& world, float x, float y, float w, float h);
