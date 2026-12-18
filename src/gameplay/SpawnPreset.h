#pragma once
#include "../core/World.h"
#include "../utils/ElementType.h"
#include "../components/EnemyAI.h"
#include <cstdint>

// 敌人生成预设：把不同种类敌人的差异全部抽成配置数据，每个实例即一种敌人原型。
//
// 分层约定：
//   1) 每个字段都有默认值，默认值即可玩基线
//   2) 预设表一律用 C++20 指定初始化器，并把每个字段显式写出
//   3) 行为域整体抽成 AIProfile 常量：小怪共用 AI_SLIME，Boss 用 AI_BOSS，两者同样字段写全
//   4) 数值区间由 is_preset_valid + static_assert 在编译期校验，越界直接编译失败。

// 渲染颜色（0~255，默认白色）
struct Rgb {
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
};

// 接战域：接触伤害判定与击杀奖励
struct CombatCfg {
    float attack_radius = 36.0f;  // 接触伤害判定半径（像素），必须 >= 体型半径
    float attack_power  = 10.0f;  // 每次接触伤害
    float cooldown      = 0.6f;   // 攻击间隔（秒）
    int   score         = 10;     // 击杀得分
};

// 巡逻域：三项永远一起调（小怪随机巡逻 / Boss 状态机 Patrol 态共用同一个 PatrolAI）
struct PatrolCfg {
    float interval = 3.0f;    // 换点间隔（秒）
    float radius   = 150.0f;  // 单步游走半径：每次在当前位置附近多远选新点（像素）
    float leash    = 300.0f;  // 领地半径：目标点距出生点的上限（像素），必须 >= radius
};

// 远程射击域：enabled 时由 spawn_enemy 挂载 RangedAttack 组件（当前仅 Boss 用）
struct RangedCfg {
    bool  enabled  = false;   // 是否启用远程射击
    float cooldown = 1.2f;    // 射击间隔（秒）
    float damage   = 15.0f;   // 单发基础伤害
    float speed    = 360.0f;  // 子弹速度（像素/秒）
    float range    = 320.0f;  // 射程（像素，玩家超出不射击），不应大于 AIProfile::alert_radius
};

// 行为域：一整块可整体复用的 AI 模板（小怪基线 AI_SLIME / Boss 基线 AI_BOSS）
struct AIProfile {
    AIType    ai_type       = AIType::RandomPatrol;  // AI 行为（小怪随机巡逻，Boss 用状态机）
    float     move_speed    = 60.0f;   // 移动速度（像素/秒）
    float     alert_radius  = 180.0f;  // 警戒半径（像素，仅 StateMachine 读，小怪不追击）
    PatrolCfg patrol{};                // 巡逻参数
    float     flee_hp_ratio = 0.25f;   // 血量比例低于此值进入逃跑（仅 StateMachine 读）
    RangedCfg ranged{};                // 远程射击参数
};

// 敌人预设：身份/外形 + 接战域 + 行为域。
struct EnemyPreset {
    uint8_t        preset_id;             // 预设编号（与 levels.json / 编辑器 preset_id 对应，血条类型名显示用）
    ElementType    element;               // 本体元素（决定抗性/染色；Anemo / Geo 不可附着，故无初始附着）
    ElementStrength strength;             // 元素强度档（Weak / Medium / Strong / ExtraStrong）
    float          max_hp;                // 最大血量（Health 组件初始值）
    float          radius;                // 体型半径（像素），碰撞与视觉一致
    Rgb            color;                 // 渲染颜色
    bool           can_be_frozen = true;  // 冻结免疫（false 时冻元素立即消失）
    CombatCfg      combat{};              // 接战参数
    AIProfile      ai{};                  // 行为参数
};

// 函数功能：校验一个敌人预设的数值是否落在合法区间（供 static_assert 在编译期调用）
// 参数：p — 待校验的敌人预设
// 返回值：全部合法返回 true，否则 false
constexpr bool is_preset_valid(const EnemyPreset& p) {
    if (!(p.max_hp > 0.0f) || !(p.radius > 0.0f)) return false;   // 血量/体型必须为正
    if (p.ai.move_speed < 0.0f) return false;                     // 移速不可为负（0 = 静止木桩）
    if (p.combat.attack_radius < p.radius) return false;          // 接触判定不能小于体型
    if (p.combat.cooldown <= 0.0f) return false;                  // 攻击间隔必须为正
    if (p.ai.patrol.interval < 0.0f) return false;                // 换点间隔不可为负
    if (p.ai.patrol.leash < p.ai.patrol.radius) return false;     // 领地必须容得下单步巡逻半径
    if (p.ai.ranged.enabled && p.ai.ranged.speed <= 0.0f) return false;   // 弹速必须为正
    if (p.ai.ranged.enabled && p.ai.ranged.range > p.ai.alert_radius) return false;  // 射程不该超警戒
    return true;
}

// 小怪基线：所有史莱姆共用（改这里 = 改全部小怪）；字段全部写出，便于直接对照调数值
inline constexpr AIProfile AI_SLIME = {
    .ai_type       = AIType::RandomPatrol,
    .move_speed    = 60.0f,
    .alert_radius  = 180.0f,
    .patrol        = { .interval = 3.0f, .radius = 150.0f, .leash = 300.0f },
    .flee_hp_ratio = 0.25f,
    .ranged        = { .enabled = false, .cooldown = 1.2f, .damage = 15.0f,
                       .speed   = 360.0f, .range   = 320.0f },
};

// Boss 基线：与默认基线不同的项在此一次写全，且不省略任何域成员，
// 避免以后调整 AI_SLIME 或结构体默认值时 Boss 被动跟随。
inline constexpr AIProfile AI_BOSS = {
    .ai_type      = AIType::StateMachine,
    .move_speed   = 100.0f,
    .alert_radius = 450.0f,
    .patrol       = { .interval = 3.0f, .radius = 200.0f, .leash = 500.0f },
    .flee_hp_ratio = 0.25f,
    .ranged       = { .enabled = true, .cooldown = 1.2f, .damage = 15.0f,
                      .speed   = 360.0f, .range   = 400.0f },
};

// 内置敌人预设：元素量/时长统一按原神模型查表，不要手填 decay_rate。
// 每项字段全部显式写出，不依赖结构体默认值；行为域引用 AI_SLIME / AI_BOSS。

// 火史莱姆：Pyro 弱元素，白色圆身体（外层亮橙红元素光环），标准 20px 体型
inline constexpr EnemyPreset ENEMY_PYRO = {
    .preset_id     = 0,
    .element       = ElementType::Pyro,
    .strength      = ElementStrength::Weak,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 水史莱姆：Hydro 弱元素，白色圆，标准 20px 体型
inline constexpr EnemyPreset ENEMY_HYDRO = {
    .preset_id     = 1,
    .element       = ElementType::Hydro,
    .strength      = ElementStrength::Weak,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 冰史莱姆：Cryo 中元素，白色圆，标准 20px 体型
inline constexpr EnemyPreset ENEMY_CRYO = {
    .preset_id     = 2,
    .element       = ElementType::Cryo,
    .strength      = ElementStrength::Medium,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 测试木桩：Hydro 弱元素，血量极高，静止且不造成伤害（用于长时间测试元素反应/冻结）；不参与 preset_id 映射
inline constexpr EnemyPreset ENEMY_TEST = {
    .preset_id     = 255,
    .element       = ElementType::Hydro,
    .strength      = ElementStrength::Weak,
    .max_hp        = 99999.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 0.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = {
        .ai_type       = AIType::RandomPatrol,
        .move_speed    = 0.0f,   // 木桩不移动
        .alert_radius  = 180.0f,
        .patrol        = { .interval = 3.0f, .radius = 150.0f, .leash = 300.0f },
        .flee_hp_ratio = 0.25f,
        .ranged        = { .enabled = false, .cooldown = 1.2f, .damage = 15.0f,
                           .speed   = 360.0f, .range   = 320.0f },
    },
};

// 雷史莱姆：Electro 弱元素，白色圆，标准 20px 体型
inline constexpr EnemyPreset ENEMY_ELECTRO = {
    .preset_id     = 4,
    .element       = ElementType::Electro,
    .strength      = ElementStrength::Weak,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 风史莱姆：Anemo 本体，风元素不可附着故无初始光环，标准 20px 体型
inline constexpr EnemyPreset ENEMY_ANEMO = {
    .preset_id     = 5,
    .element       = ElementType::Anemo,
    .strength      = ElementStrength::Weak,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 岩史莱姆：Geo 本体，岩元素不可附着故无初始光环，标准 20px 体型
inline constexpr EnemyPreset ENEMY_GEO = {
    .preset_id     = 6,
    .element       = ElementType::Geo,
    .strength      = ElementStrength::Weak,
    .max_hp        = 50.0f,
    .radius        = 20.0f,
    .color         = { .r = 255, .g = 255, .b = 255 },
    .can_be_frozen = true,
    .combat        = { .attack_radius = 36.0f, .attack_power = 10.0f, .cooldown = 0.6f, .score = 10 },
    .ai            = AI_SLIME,
};

// 大型雷史莱姆（Boss）：Electro 中元素，大体型 36px、300 血、高攻高分，带状态机与远程射击
inline constexpr EnemyPreset ENEMY_BOSS = {
    .preset_id     = 3,
    .element       = ElementType::Electro,
    .strength      = ElementStrength::Medium,
    .max_hp        = 300.0f,
    .radius        = 36.0f,
    .color         = { .r = 180, .g = 120, .b = 220 },   // 紫色
    .can_be_frozen = true,
    .combat        = { .attack_radius = 50.0f, .attack_power = 20.0f, .cooldown = 0.6f, .score = 100 },
    .ai            = AI_BOSS,
};

// 编译期校验：任一预设数值越界都会直接编译失败
static_assert(is_preset_valid(ENEMY_PYRO),    "ENEMY_PYRO 数值越界");
static_assert(is_preset_valid(ENEMY_HYDRO),   "ENEMY_HYDRO 数值越界");
static_assert(is_preset_valid(ENEMY_CRYO),    "ENEMY_CRYO 数值越界");
static_assert(is_preset_valid(ENEMY_TEST),    "ENEMY_TEST 数值越界");
static_assert(is_preset_valid(ENEMY_ELECTRO), "ENEMY_ELECTRO 数值越界");
static_assert(is_preset_valid(ENEMY_ANEMO),   "ENEMY_ANEMO 数值越界");
static_assert(is_preset_valid(ENEMY_GEO),     "ENEMY_GEO 数值越界");
static_assert(is_preset_valid(ENEMY_BOSS),    "ENEMY_BOSS 数值越界");

// 函数功能：按 preset_id 取敌人预设（levels.json / 编辑器 / wasm 共用的唯一映射真源）
// 参数：preset_id — 敌人预设 ID（0=火史莱姆 1=水史莱姆 2=冰史莱姆 3=大型雷史莱姆 4=雷史莱姆 5=风史莱姆 6=岩史莱姆 7=测试木桩）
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
