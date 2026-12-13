#include <emscripten.h>
#include "../core/World.h"
#include "../systems/InputSystem.h"
#include "../systems/AttackCooldownSystem.h"
#include "../systems/LifetimeSystem.h"
#include "../systems/MovementSystem.h"
#include "../systems/EnemyAISystem.h"
#include "../systems/CollisionSystem.h"
#include "../systems/PickupSystem.h"
#include "../systems/ElementReactionSystem.h"
#include "../systems/DamageSystem.h"
#include "../systems/LevelSystem.h"
#include "../systems/OutputSystem.h"
#include "../gameplay/SpawnPreset.h"
#include "../gameplay/BulletPool.h"
#include "../gameplay/EnemyManager.h"
#include "../gameplay/LevelLoader.h"
#include "../gameplay/BuffRegistry.h"
#include "../components/singletonComponents/DamageQueue.h"
#include "../components/singletonComponents/DamageNumberQueue.h"
#include "../components/singletonComponents/HitFxQueue.h"
#include "../components/singletonComponents/HitEventQueue.h"
#include "../components/singletonComponents/ReactionEventQueue.h"
#include "../components/singletonComponents/GameState.h"
#include "../components/Health.h"
#include "../components/PlayerStats.h"
#include "../components/IdentityTag.h"
#include "../components/EnemyAI.h"
#include "../components/PathFollowAI.h"
#include "../utils/PathFinder.h"
#include "../components/Transform.h"
#include "../utils/GameConfig.h"
#include <string>
#include <vector>

static World* g_world = nullptr;
static LevelSystem* g_level_system = nullptr;
// 训练场 JSON 文本：由 TS 读取本地文件写入，wasm_init / wasm_reset 时据此构建场景
static std::string g_training_json;

// 函数功能：按训练场 JSON（复用关卡数组格式）构建场景；缺失或解析失败时回退到内置默认关卡
// 参数：world — 待构建的世界
// 返回值：无
static void apply_training_config(World& world) {
    if (!g_training_json.empty()) {
        try {
            std::vector<LevelConfig> levels = parse_levels_json(g_training_json);
            if (!levels.empty()) {
                g_level_system->load_training(world, levels.front());
                return;
            }
        } catch (...) {
            // 落到下方内置兜底
        }
    }

    // 兜底：2 面测试墙 + 1 只测试木桩
    LevelConfig fallback{};
    fallback.level_id = 1;
    fallback.player_spawn.x = 200.0f;
    fallback.player_spawn.y = 350.0f;

    WallDef wall;
    wall.x = 420.0f; wall.y = 200.0f; wall.w = 30.0f;  wall.h = 220.0f;
    fallback.walls.push_back(wall);
    wall.x = 530.0f; wall.y = 420.0f; wall.w = 200.0f; wall.h = 30.0f;
    fallback.walls.push_back(wall);

    EnemySpawn spawn;
    spawn.preset_id = 7;   // 测试木桩
    spawn.x = 650.0f;
    spawn.y = 350.0f;

    WaveConfig wave;
    wave.delay = 0.0f;
    wave.spawns.push_back(spawn);
    fallback.waves.push_back(wave);

    g_level_system->load_training(world, fallback);
}

extern "C" {

// 函数功能：初始化世界、系统流水线、全局单例组件与训练模式默认场景（已初始化则直接返回）
// 参数：无
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_init() {
    if (g_world) return;
    g_world = new World();

    // 系统执行流水线：
    //   1. AttackCooldown — 统一递减所有 AttackCooldown 组件（玩家射击/敌人攻击…）
    //   2. Input      — 读输入、写速度/朝向、生成子弹
    //   3. Lifetime   — 子弹寿命扣减、回收
    //   4. EnemyAI    — 敌人状态机：算速度（巡逻/警戒/战斗/逃跑），先算速度再移动
    //   5. Movement   — 所有带 Velocity 的实体移动
    //   6. Collision  — 碰撞检测、物理推开、写命中事件（HitEventQueue）
    //   7. Pickup     — 玩家拾取道具（结晶晶片等）
    //   8. ElementReaction — 元素反应、衰减、增幅伤害
    //   9. Damage     — 消费伤害队列、扣血、死亡、加分
    //  10. Level      — 波次刷怪、通关判定、增益
    //  11. Output     — 打包渲染数据
    g_world->add_system(std::make_unique<AttackCooldownSystem>());
    g_world->add_system(std::make_unique<InputSystem>());
    g_world->add_system(std::make_unique<LifetimeSystem>());
    g_world->add_system(std::make_unique<EnemyAISystem>());
    g_world->add_system(std::make_unique<MovementSystem>());
    g_world->add_system(std::make_unique<CollisionSystem>());
    g_world->add_system(std::make_unique<PickupSystem>());
    g_world->add_system(std::make_unique<ElementReactionSystem>());
    g_world->add_system(std::make_unique<DamageSystem>());
    auto* level_sys = new LevelSystem();
    g_level_system = level_sys;
    g_world->add_system(std::unique_ptr<System>(level_sys));
    g_world->add_system(std::make_unique<OutputSystem>());

    // 对象池：预创建 40 个子弹实体
    g_bullet_pool.preallocate(*g_world);

    // 全局单例组件挂在 Entity 0
    {
        DamageQueue dq;
        g_world->add_component<DamageQueue>(0, dq);

        DamageNumberQueue dnq;
        g_world->add_component<DamageNumberQueue>(0, dnq);

        HitFxQueue fxq;
        g_world->add_component<HitFxQueue>(0, fxq);

        HitEventQueue heq;
        g_world->add_component<HitEventQueue>(0, heq);

        ReactionEventQueue req;
        g_world->add_component<ReactionEventQueue>(0, req);

        GameState gs;
        g_world->add_component<GameState>(0, gs);
    }

    // 训练场：优先使用 TS 传入的本地 JSON，未加载时回退到内置默认场景
    // load_training 会把 is_training 置为 true
    apply_training_config(*g_world);
}

// 函数功能：开始/重开关卡模式（从第 1 关开始）
// 参数：无
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_start_game() {
    if (!g_world) wasm_init();
    if (g_level_system) g_level_system->reset(*g_world);
}

// 函数功能：推进一帧游戏逻辑（未初始化则忽略）
// 参数：dt — 帧间隔（秒）
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_update(float dt) {
    if (!g_world) return;
    g_world->update(dt);
}

// 函数功能：写入本帧输入状态
// 参数：move_up/move_down/move_left/move_right — 方向键是否按下（非 0 为真）
// 参数：mouse_x/mouse_y — 鼠标世界坐标
// 参数：mouse_click — 左键是否按下
// 参数：mouse_right_click — 右键是否按下
// 参数：element_key — 当前选择的元素键值
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_set_input(int move_up, int move_down,
                    int move_left, int move_right,
                    float mouse_x, float mouse_y,
                    int mouse_click,
                    int mouse_right_click,
                    int element_key)
{
    g_input.move_up          = move_up != 0;
    g_input.move_down        = move_down != 0;
    g_input.move_left        = move_left != 0;
    g_input.move_right       = move_right != 0;
    g_input.mouse_x          = mouse_x;
    g_input.mouse_y          = mouse_y;
    g_input.mouse_click      = mouse_click != 0;
    g_input.mouse_right_click = mouse_right_click != 0;
    g_input.element_key      = element_key;
}

// 函数功能：返回世界尺寸 [宽, 高] 的静态数组
// 参数：无
// 返回值：指向 2 个 float（宽、高）的指针
EMSCRIPTEN_KEEPALIVE
float* wasm_get_world_size() {
    static float size[2] = { GameConfig::WORLD_W, GameConfig::WORLD_H };
    return size;
}

// 函数功能：从 JSON 文本加载关卡列表（TS 侧 fetch levels.json 后传入；解析失败保留原数据）
// 参数：json_ptr — JSON 字符串指针
// 参数：len — 字节数
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_load_levels(const char* json_ptr, int len) {
    if (!json_ptr || len <= 0) return;
    try {
        set_levels(parse_levels_json(std::string(json_ptr, len)));
    } catch (...) {
        // 解析失败：保持现有关卡数据不变
    }
}

// 函数功能：从 JSON 文本加载训练场配置（TS 侧 fetch training.json 后传入；重置/重建世界时生效）
// 参数：json_ptr — JSON 字符串指针
// 参数：len — 字节数
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_load_training(const char* json_ptr, int len) {
    if (!json_ptr || len <= 0) return;
    g_training_json.assign(json_ptr, len);
}

// 渲染数据导出（成对 data/count 接口）：
// 函数功能：读取 OutputSystem 打包的渲染/血条/伤害数字/墙体/命中特效数据
// 参数：无
// 返回值：data 族返回内部数组首地址（不拷贝，无数据为 nullptr），count 族返回元素数量
EMSCRIPTEN_KEEPALIVE
RenderCommand* wasm_get_render_data() {
    return g_render_commands.data();
}
EMSCRIPTEN_KEEPALIVE
int wasm_get_render_count() {
    return static_cast<int>(g_render_commands.size());
}
EMSCRIPTEN_KEEPALIVE
HealthBarInfo* wasm_get_health_data() {
    return g_health_bars.data();
}
EMSCRIPTEN_KEEPALIVE
int wasm_get_health_count() {
    return static_cast<int>(g_health_bars.size());
}
EMSCRIPTEN_KEEPALIVE
DamageNumberQueue::DamageNumber* wasm_get_damage_numbers() {
    auto* q = g_world->get_component<DamageNumberQueue>(0);
    return q ? q->numbers.data() : nullptr;
}
EMSCRIPTEN_KEEPALIVE
int wasm_get_damage_number_count() {
    auto* q = g_world->get_component<DamageNumberQueue>(0);
    return q ? static_cast<int>(q->numbers.size()) : 0;
}
EMSCRIPTEN_KEEPALIVE
WallRenderInfo* wasm_get_wall_data() {
    return g_walls.data();
}
EMSCRIPTEN_KEEPALIVE
int wasm_get_wall_count() {
    return static_cast<int>(g_walls.size());
}
EMSCRIPTEN_KEEPALIVE
HitFxQueue::HitFx* wasm_get_hit_fx_data() {
    auto* q = g_world->get_component<HitFxQueue>(0);
    return q ? q->items.data() : nullptr;
}
EMSCRIPTEN_KEEPALIVE
int wasm_get_hit_fx_count() {
    auto* q = g_world->get_component<HitFxQueue>(0);
    return q ? static_cast<int>(q->items.size()) : 0;
}

// 函数功能：按 preset_id 生成敌人（映射见 get_enemy_preset；0=火史莱姆 1=水史莱姆 2=冰史莱姆 3=大型雷史莱姆 4=雷史莱姆 5=风史莱姆 6=岩史莱姆）
// 参数：preset_id — 敌人预设 ID
// 参数：x/y — 生成位置
// 返回值：敌人实体 ID；非法 preset_id 或未初始化返回 INVALID_ENTITY
EMSCRIPTEN_KEEPALIVE
int wasm_spawn_enemy(int preset_id, float x, float y) {
    if (!g_world) return static_cast<int>(INVALID_ENTITY);
    const EnemyPreset* preset = get_enemy_preset(preset_id);
    if (!preset) return static_cast<int>(INVALID_ENTITY);
    Entity e = g_enemy_manager.spawn(*g_world, *preset, x, y);
    return static_cast<int>(e);
}

// 函数功能：移除指定敌人
// 参数：entity_id — 敌人实体 ID
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_remove_enemy(int entity_id) {
    if (!g_world) return;
    g_enemy_manager.remove(*g_world, static_cast<Entity>(entity_id));
}

// 函数功能：清空所有敌人
// 参数：无
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_clear_enemies() {
    if (!g_world) return;
    g_enemy_manager.clear_all(*g_world);
}

// 函数功能：查询存活敌人数量
// 参数：无
// 返回值：存活敌人数量
EMSCRIPTEN_KEEPALIVE
int wasm_get_alive_enemy_count() {
    return g_enemy_manager.alive_count();
}

// 游戏状态 / 关卡 / 增益查询与操作

// 函数功能：读取游戏阶段
// 参数：无
// 返回值：0=Playing 1=LevelComplete 2=GameOver 3=Victory
EMSCRIPTEN_KEEPALIVE
int wasm_get_game_phase() {
    if (!g_world) return 0;
    GameState* gs = g_world->get_component<GameState>(0);
    return gs ? static_cast<int>(gs->phase) : 0;
}

// 函数功能：读取累计得分
// 参数：无
// 返回值：当前得分
EMSCRIPTEN_KEEPALIVE
int wasm_get_score() {
    if (!g_world) return 0;
    GameState* gs = g_world->get_component<GameState>(0);
    return gs ? gs->score : 0;
}

// 函数功能：读取当前关卡编号
// 参数：无
// 返回值：关卡编号（未初始化返回 1）
EMSCRIPTEN_KEEPALIVE
int wasm_get_level() {
    if (!g_world) return 1;
    GameState* gs = g_world->get_component<GameState>(0);
    return gs ? gs->level : 1;
}

// 函数功能：查询玩家当前血量百分比
// 参数：无
// 返回值：0~100 的血量比例（找不到玩家返回 100）
EMSCRIPTEN_KEEPALIVE
int wasm_get_player_hp_ratio() {
    if (!g_world) return 100;
    for (auto e : g_world->query<Health, IdentityTag>()) {
        auto* id = g_world->get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) {
            Health* hp = g_world->get_component<Health>(e);
            if (hp && hp->max_hp > 0) {
                return static_cast<int>(hp->current_hp / hp->max_hp * 100.0f);
            }
        }
    }
    return 100;
}

// 函数功能：查询玩家当前射击元素（元素选择的唯一真源，前端据此同步 UI 高亮）
// 参数：无
// 返回值：当前元素（ElementType 枚举值 1~6，找不到玩家或未初始化返回 0=None）
EMSCRIPTEN_KEEPALIVE
int wasm_get_player_element() {
    if (!g_world) return 0;
    for (auto e : g_world->query<PlayerStats, IdentityTag>()) {
        auto* id = g_world->get_component<IdentityTag>(e);
        if (id && id->identity_type == Identity::Player) {
            PlayerStats* ps = g_world->get_component<PlayerStats>(e);
            return ps ? static_cast<int>(ps->current_element) : 0;
        }
    }
    return 0;
}

// 函数功能：读取候选增益 ID 列表
// 参数：out — 调用方提供的输出数组（容量至少为候选数）
// 返回值：实际写入的数量（最多 3）
EMSCRIPTEN_KEEPALIVE
int wasm_get_buff_choices(int* out) {
    if (!g_world || !out) return 0;
    GameState* gs = g_world->get_component<GameState>(0);
    if (!gs) return 0;
    int n = static_cast<int>(gs->buff_choices.size());
    for (int i = 0; i < n; i++) out[i] = static_cast<int>(gs->buff_choices[i]);
    return n;
}

// 函数功能：应用所选增益并进入下一关
// 参数：buff_id — 增益 ID（BuffType）
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_select_buff(int buff_id) {
    if (!g_world || !g_level_system) return;
    g_level_system->apply_buff_and_next(*g_world, static_cast<BuffType>(buff_id));
}

// 函数功能：查询已选增益数量
// 参数：无
// 返回值：已选增益数量
EMSCRIPTEN_KEEPALIVE
int wasm_get_active_buff_count() {
    if (!g_world) return 0;
    GameState* gs = g_world->get_component<GameState>(0);
    return gs ? static_cast<int>(gs->active_buffs.size()) : 0;
}

// 函数功能：读取第 idx 个已选增益 ID
// 参数：idx — 已选增益下标（0-based）
// 返回值：增益 ID；越界或未初始化返回 -1
EMSCRIPTEN_KEEPALIVE
int wasm_get_active_buff(int idx) {
    if (!g_world) return -1;
    GameState* gs = g_world->get_component<GameState>(0);
    if (!gs || idx < 0 || idx >= static_cast<int>(gs->active_buffs.size())) return -1;
    return static_cast<int>(gs->active_buffs[idx]);
}

// 函数功能：返回已注册增益的总数（即 BuffType::Count），TS 侧据此拉取整张增益表
// 参数：无
// 返回值：增益总数
EMSCRIPTEN_KEEPALIVE
int wasm_get_buff_count() {
    return BuffRegistry::count();
}

// 函数功能：把指定增益的显示名称以 UTF-8 拷贝进调用方缓冲区（C++ 为唯一数据源，避免 TS 副本漂移）
// 参数：id — 增益索引（0 ~ count-1）
// 参数：buf — 目标缓冲区指针
// 参数：buf_len — 缓冲区字节数
// 返回值：写入的字节数（不含终止符）；id 越界或 buf 无效返回 -1 并将 buf[0] 置 '\0'
EMSCRIPTEN_KEEPALIVE
int wasm_get_buff_name(int id, char* buf, int buf_len) {
    if (!buf || buf_len <= 0) return -1;
    buf[0] = '\0';
    if (id < 0 || id >= BuffRegistry::count()) return -1;
    const char* s = BuffRegistry::get(static_cast<BuffType>(id)).name;
    int n = 0;
    while (n < buf_len - 1 && s[n] != '\0') { buf[n] = s[n]; ++n; }
    buf[n] = '\0';
    return n;
}

// 函数功能：把指定增益的显示描述以 UTF-8 拷贝进调用方缓冲区（C++ 为唯一数据源，避免 TS 副本漂移）
// 参数：id — 增益索引（0 ~ count-1）
// 参数：buf — 目标缓冲区指针
// 参数：buf_len — 缓冲区字节数
// 返回值：写入的字节数（不含终止符）；id 越界或 buf 无效返回 -1 并将 buf[0] 置 '\0'
EMSCRIPTEN_KEEPALIVE
int wasm_get_buff_desc(int id, char* buf, int buf_len) {
    if (!buf || buf_len <= 0) return -1;
    buf[0] = '\0';
    if (id < 0 || id >= BuffRegistry::count()) return -1;
    const char* s = BuffRegistry::get(static_cast<BuffType>(id)).description;
    int n = 0;
    while (n < buf_len - 1 && s[n] != '\0') { buf[n] = s[n]; ++n; }
    buf[n] = '\0';
    return n;
}

// Boss 路径调试导出：缓存每帧重建，格式为若干 {x, y} 世界坐标点（每 2 个 float 一个点）。
static std::vector<float> g_boss_path_cache;

// 函数功能：重建并导出首个 Boss 的当前 A* 路径（世界坐标）
// 参数：无
// 返回值：路径数组首地址；未初始化返回 nullptr；调试开关关闭时返回空数组首地址
EMSCRIPTEN_KEEPALIVE
float* wasm_get_boss_path_data() {
    if (!g_world) return nullptr;
    g_boss_path_cache.clear();

    // 调试开关关闭时不导出路径数据（前端据此不画黄线）
    if constexpr (!GameConfig::DEBUG_PATH_VIS) return g_boss_path_cache.data();

    // 遍历找第一个 Boss（带 PathFollowAI + Chase 态有有效路径）
    for (auto e : g_world->query<Transform, PathFollowAI>()) {
        auto* pf = g_world->get_component<PathFollowAI>(e);
        auto* t  = g_world->get_component<Transform>(e);
        if (!pf || !t) continue;
        if (pf->path.empty()) continue;

        // Boss 自身坐标作为路径起点
        g_boss_path_cache.push_back(t->x);
        g_boss_path_cache.push_back(t->y);

        // cell 坐标路径 → 世界坐标
        for (const auto& [cx, cy] : pf->path) {
            float wx = cx * GameConfig::PATH_CELL_SIZE + GameConfig::PATH_CELL_SIZE * 0.5f;
            float wy = cy * GameConfig::PATH_CELL_SIZE + GameConfig::PATH_CELL_SIZE * 0.5f;
            g_boss_path_cache.push_back(wx);
            g_boss_path_cache.push_back(wy);
        }
        break;  // 只取第一个 Boss
    }
    return g_boss_path_cache.data();
}

// 函数功能：读取缓存的路径点数量
// 参数：无
// 返回值：点数量（须先调用 wasm_get_boss_path_data 填充缓存）
EMSCRIPTEN_KEEPALIVE
int wasm_get_boss_path_count() {
    return static_cast<int>(g_boss_path_cache.size()) / 2;
}

// 寻路网格导出（调试用）：0 可通行、-1 不可通行（墙体 AABB + PATH_AGENT_CLEARANCE 膨胀带 + 边界）。
// 由 DEBUG_GRID_EXPAND 独立门控，与 DEBUG_PATH_VIS（路径黄线）解耦。
static std::vector<float> g_grid_cache;

// 函数功能：按行优先导出寻路网格
// 参数：无
// 返回值：网格数组首地址；DEBUG_GRID_EXPAND 关闭时返回 nullptr
EMSCRIPTEN_KEEPALIVE
float* wasm_get_costmap_data() {
    if constexpr (!GameConfig::DEBUG_GRID_EXPAND) return nullptr;
    g_grid_cache.clear();
    g_grid_cache.reserve(GameConfig::PATH_GRID_W * GameConfig::PATH_GRID_H);
    for (int cy = 0; cy < GameConfig::PATH_GRID_H; cy++) {
        for (int cx = 0; cx < GameConfig::PATH_GRID_W; cx++) {
            float v = PathFinder::grid[cy][cx] ? 0.0f : -1.0f;
            g_grid_cache.push_back(v);
        }
    }
    return g_grid_cache.data();
}

// 函数功能：销毁并重建世界（回到训练模式初始状态）
// 参数：无
// 返回值：无
EMSCRIPTEN_KEEPALIVE
void wasm_reset() {
    // 先在世界销毁前清空敌人登记，避免重开后残留的实体 ID 误命中新实体
    if (g_world) g_enemy_manager.clear_all(*g_world);
    delete g_world;
    g_world = nullptr;
    g_level_system = nullptr;
    wasm_init();
}

}
