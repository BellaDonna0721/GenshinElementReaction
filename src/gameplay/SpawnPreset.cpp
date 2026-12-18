#include "SpawnPreset.h"
#include "../components/Transform.h"
#include "../components/Velocity.h"
#include "../components/ElementStatus.h"
#include "../components/ElementICDStatus.h"
#include "../components/TransformativeReactionICDStatus.h"
#include "../components/Resistance.h"
#include "../components/RenderInfo.h"
#include "../components/FacingDirection.h"
#include "../components/SphereCollider.h"
#include "../components/IdentityTag.h"
#include "../components/Health.h"
#include "../components/BoxCollider.h"
#include "../components/EnemyAI.h"
#include "../components/StateMachineAI.h"
#include "../components/PatrolAI.h"
#include "../components/PathFollowAI.h"
#include "../components/ObstacleContact.h"
#include "../components/AttackCooldown.h"
#include "../components/RangedAttack.h"
#include "../components/PlayerStats.h"
#include "../components/singletonComponents/GameState.h"

// 函数功能：按 preset_id 取敌人预设（levels.json / 编辑器 / wasm 共用的唯一映射真源）
// 参数：preset_id — 敌人预设 ID
// 返回值：对应预设指针；未知 preset_id 返回 nullptr
const EnemyPreset* get_enemy_preset(int preset_id) {
    switch (preset_id) {
        case 0: return &ENEMY_PYRO;     // 火史莱姆
        case 1: return &ENEMY_HYDRO;    // 水史莱姆
        case 2: return &ENEMY_CRYO;     // 冰史莱姆
        case 3: return &ENEMY_BOSS;     // 大型雷史莱姆（Boss）
        case 4: return &ENEMY_ELECTRO;  // 雷史莱姆
        case 5: return &ENEMY_ANEMO;    // 风史莱姆
        case 6: return &ENEMY_GEO;      // 岩史莱姆
        case 7: return &ENEMY_TEST;     // 测试木桩
        default: return nullptr;
    }
}

// 函数功能：生成玩家实体（标准配置，目前没有玩家变体）
// 参数：world — 世界
// 参数：x/y — 生成位置
// 返回值：玩家实体 ID
Entity spawn_player(World& world, float x, float y) {
    Entity e = world.create_entity();
    GameState* gs = world.get_component<GameState>(0);

    // 1. 位置
    Transform tform;
    tform.x = x;
    tform.y = y;
    world.add_component<Transform>(e, tform);

    // 2. 速度（初始静止，WASD 驱动；speed 为移速标量，与方向配合）
    Velocity vel;
    vel.vx    = 0.0f;
    vel.vy    = 0.0f;
    vel.speed = gs ? gs->base.move_speed : 200.0f;
    world.add_component<Velocity>(e, vel);

    // 3. 元素状态（玩家初始身上无附着元素）
    ElementStatus elem;
    world.add_component<ElementStatus>(e, elem);

    // 3b. 元素附着 ICD（玩家自身也带，因为规则⑤要求 ICD 对所有 ElementStatus 实体生效）
    ElementICDStatus icd;
    world.add_component<ElementICDStatus>(e, icd);

    // 3c. 剧变反应伤害 ICD（0.5s 内 超载/感电 1 次、超导/扩散 2 次）
    TransformativeReactionICDStatus reaction_icd;
    world.add_component<TransformativeReactionICDStatus>(e, reaction_icd);

    // 玩家运行时战斗属性（当前生效值）：由只读配置 base 初始化；buff 直接改写这些字段，死亡重开时从 base 写回。
    PlayerStats ps;
    if (gs) {
        ps.current_element   = gs->base.start_element;
        ps.elemental_mastery = gs->base.elemental_mastery;
        ps.shield_max        = gs->base.shield_max;
        ps.atk_dmg_mult      = gs->base.atk_dmg_mult;
        ps.elem_dmg_mult     = gs->base.elem_dmg_mult;
    }
    world.add_component<PlayerStats>(e, ps);

    // 4. 朝向（初始朝右，InputSystem 每帧跟随鼠标覆盖）
    FacingDirection face;
    face.dx = 1.0f;
    face.dy = 0.0f;
    world.add_component<FacingDirection>(e, face);

    // 5. 渲染信息（火红 22px 圆，和 Pyro 元素色一致）
    RenderInfo ri;
    ri.radius      = 22.0f;
    ri.color_r     = 255;
    ri.color_g     = 70;
    ri.color_b     = 50;
    ri.color_a     = 255;
    world.add_component<RenderInfo>(e, ri);

    // 6. 碰撞半径
    SphereCollider col;
    col.radius = 22.0f;
    world.add_component<SphereCollider>(e, col);

    // 7. 逻辑身份 + 阵营
    IdentityTag id;
    id.identity_type = Identity::Player;
    id.faction       = Faction::Player;
    world.add_component<IdentityTag>(e, id);

    // 8. 血量
    Health hp;
    hp.max_hp     = gs ? gs->base.max_hp : 100.0f;
    hp.current_hp = hp.max_hp;
    world.add_component<Health>(e, hp);

    // 9. 远程射击配置（冷却/伤害/弹速/元素从 base 初始化；AttackSpeedUp 增益会累乘改小
    //    cooldown，射击时 remaining 重置为 cooldown；运行时元素由 PlayerStats::current_element 覆盖）
    RangedAttack ra;
    ra.cooldown     = gs ? gs->base.attack_cooldown : 0.5f;
    ra.damage       = gs ? gs->base.bullet_base_damage : 10.0f;
    ra.speed        = 520.0f;   // 玩家子弹速度
    ra.range        = 1e9f;     // 玩家不做射程判定，置极大值占位
    ra.spawn_offset = 28.0f;    // 出生偏移（碰撞箱半径 22 + 6）
    ra.element      = gs ? gs->base.start_element : ElementType::Pyro;
    ra.remaining    = 0.0f;     // 初始就绪
    world.add_component<RangedAttack>(e, ra);

    // 10. 记录玩家实体：各系统通过 player_entity() / player_stats() 走缓存读取，不再全表扫描
    if (gs) gs->player = e;

    return e;
}

// 函数功能：按 EnemyPreset 组装并生成敌人实体（含 AI、巡逻、状态机、远程射击等可选组件）
// 参数：world — 世界
// 参数：x/y — 生成位置
// 参数：preset — 敌人预设
// 返回值：敌人实体 ID
Entity spawn_enemy(World& world, float x, float y, const EnemyPreset& preset) {
    Entity e = world.create_entity();

    // 1. 位置
    Transform tform;
    tform.x = x;
    tform.y = y;
    world.add_component<Transform>(e, tform);

    // 2. 速度（speed 真源在 EnemyPreset::ai.move_speed）
    Velocity vel;
    vel.vx    = 0.0f;
    vel.vy    = 0.0f;
    vel.speed = preset.ai.move_speed;
    world.add_component<Velocity>(e, vel);

    // 3. 元素状态（从 preset.element + preset.strength 统一查表：×0.8 八折、duration、decay_rate 全是原神模型）
    // Anemo / Geo 不可附着，因此不产生初始光环（风/岩史莱姆无自附着元素）
    ElementStatus elem;
    if (is_attachable_element(preset.element)) {
        attach_element(elem, preset.element, preset.strength);
    }
    elem.frozen.can_freeze = preset.can_be_frozen;  // 冻结免疫配置
    world.add_component<ElementStatus>(e, elem);

    // 3b. 元素附着 ICD（每个敌人独立一套 Weak/Strong 计数+计时）
    ElementICDStatus icd;
    world.add_component<ElementICDStatus>(e, icd);

    // 3c. 剧变反应伤害 ICD（每个敌人独立一套 0.5s 窗口）
    TransformativeReactionICDStatus reaction_icd;
    world.add_component<TransformativeReactionICDStatus>(e, reaction_icd);

    // 3d. 元素抗性（本项目怪物统一按史莱姆模型：自身元素 70%，其余元素 10%）
    Resistance resist = make_resistance_for_enemy(preset.element);
    world.add_component<Resistance>(e, resist);

    // 4. 渲染信息（颜色+半径来自 preset）
    RenderInfo ri;
    ri.radius      = preset.radius;
    ri.color_r     = preset.color.r;
    ri.color_g     = preset.color.g;
    ri.color_b     = preset.color.b;
    ri.color_a     = 255;
    world.add_component<RenderInfo>(e, ri);

    // 5. 碰撞半径 和视觉半径一致
    SphereCollider col;
    col.radius = preset.radius;
    world.add_component<SphereCollider>(e, col);

    // 6. 逻辑身份 + 阵营（Enemy）
    IdentityTag id;
    id.identity_type = Identity::Enemy;
    id.faction       = Faction::Enemy;
    world.add_component<IdentityTag>(e, id);

    // 7. 血量（按预设配置）
    Health hp;
    hp.max_hp     = preset.max_hp;
    hp.current_hp = preset.max_hp;
    world.add_component<Health>(e, hp);

    // 8. AI 公共数据（参数来自预设的 ai / combat 域，攻击冷却已抽成独立 AttackCooldown 组件）
    EnemyAI ai;
    ai.ai_type       = preset.ai.ai_type;
    ai.preset_id     = preset.preset_id;                      // 预设编号，供血条显示类型名
    ai.element_type  = static_cast<uint8_t>(preset.element);  // 敌人本体元素类型，用于血条显示与贴图选择
    ai.alert_radius  = preset.ai.alert_radius;
    ai.attack_radius = preset.combat.attack_radius;
    ai.attack_power  = preset.combat.attack_power;
    ai.score_value   = preset.combat.score;
    ai.home_x        = x;
    ai.home_y        = y;
    world.add_component<EnemyAI>(e, ai);

    // 8b. 攻击冷却组件（配置真源在 EnemyPreset::combat.cooldown）
    AttackCooldown atk_cd;
    atk_cd.duration  = preset.combat.cooldown;
    atk_cd.remaining = 0.0f;  // 初始就绪，进 CollisionSystem 第一帧即可攻击
    world.add_component<AttackCooldown>(e, atk_cd);

    // 9. 挂载巡逻组件（通用：小怪随机巡逻 / Boss 状态机 Patrol 态共用）
    PatrolAI pc;
    pc.target_x        = x;
    pc.target_y        = y;
    pc.patrol_interval = preset.ai.patrol.interval;
    pc.patrol_radius   = preset.ai.patrol.radius;
    pc.leash_radius    = preset.ai.patrol.leash;
    world.add_component<PatrolAI>(e, pc);

    // 10. 状态机附加组件（仅 ai_type==StateMachine 时挂载，Boss 用）
    if (preset.ai.ai_type == AIType::StateMachine) {
        StateMachineAI sm;
        sm.flee_hp_ratio = preset.ai.flee_hp_ratio;
        world.add_component<StateMachineAI>(e, sm);

        PathFollowAI pf;  // A* 寻路追击执行器
        world.add_component<PathFollowAI>(e, pf);
    }

    // 10b. 远程射击组件（仅 ranged.enabled 时挂载，当前 Boss 用）；子弹元素取预设自身元素
    if (preset.ai.ranged.enabled) {
        RangedAttack ra;
        ra.cooldown     = preset.ai.ranged.cooldown;
        ra.damage       = preset.ai.ranged.damage;
        ra.speed        = preset.ai.ranged.speed;
        ra.range        = preset.ai.ranged.range;
        ra.spawn_offset = preset.radius + 4.0f;  // 出生偏移到碰撞箱外侧，避免首帧自碰撞
        ra.element      = preset.element;
        ra.remaining    = 0.0f;  // 初始就绪
        world.add_component<RangedAttack>(e, ra);
    }

    // 11. 挂载障碍接触反馈组件（CollisionSystem 写，AI 系统消费，与行为类型无关）
    world.add_component<ObstacleContact>(e, ObstacleContact{});

    return e;
}

// 函数功能：生成静态矩形墙体实体（仅位置、矩形碰撞体、身份、渲染颜色）
// 参数：world — 世界
// 参数：x/y — 矩形中心世界坐标
// 参数：w/h — 矩形宽高（像素）
// 返回值：墙体实体 ID
Entity spawn_wall(World& world, float x, float y, float w, float h) {
    Entity e = world.create_entity();

    // 1. 位置（矩形中心）
    Transform tform;
    tform.x = x;
    tform.y = y;
    world.add_component<Transform>(e, tform);

    // 2. 矩形碰撞体（宽高）
    BoxCollider rc;
    rc.width  = w;
    rc.height = h;
    world.add_component<BoxCollider>(e, rc);

    // 3. 逻辑身份（Wall）
    IdentityTag id;
    id.identity_type = Identity::Wall;
    world.add_component<IdentityTag>(e, id);

    // 4. 渲染颜色（石墙灰，供 OutputSystem 墙体通道读取）
    RenderInfo ri;
    ri.radius      = 0.0f;  // 墙体无视觉半径，此字段无意义
    ri.color_r     = 120;
    ri.color_g     = 120;
    ri.color_b     = 130;
    ri.color_a     = 255;
    world.add_component<RenderInfo>(e, ri);

    return e;
}
