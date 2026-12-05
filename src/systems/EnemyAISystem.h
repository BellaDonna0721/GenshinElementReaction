#pragma once
#include "../systems/System.h"
#include "../core/Entity.h"

// EnemyAISystem：流水线第 4 步（MovementSystem 之前），按行为组件分派敌人 AI：
// StateMachineAI（Boss 巡逻/追击/逃跑）与 PatrolAI（小怪随机巡逻），巡逻数据统一在 PatrolAI。

struct Transform;
struct Velocity;
struct EnemyAI;
struct StateMachineAI;
struct PatrolAI;
struct PathFollowAI;
struct ObstacleContact;
struct Health;
struct RangedAttack;

class EnemyAISystem : public System {
public:
    void update(World& world, float dt) override;

private:
    // 状态机行为（需 StateMachineAI + PathFollowAI）。
    void update_state_machine(World& world, float dt, Entity player);
    // 小怪随机巡逻（需 PatrolAI 且 ai_type == RandomPatrol）。
    void update_patrol(World& world, float dt);

    // 集中决定状态转换（只改 state 与寻路残留，不碰 Velocity）。
    void decide_state_transition(StateMachineAI* sm, const EnemyAI* ai, PatrolAI* pc,
                                 PathFollowAI* pf, const Health* hp, const Transform* pt,
                                 float dist, float dir_x, float dir_y);
    // 各状态行为只算速度，不再改 state。
    // 巡逻核心：Boss Patrol 态与小怪共用。
    void update_patrol_behavior(float dt, Transform* t, Velocity* v, EnemyAI* ai,
                                PatrolAI* pc, ObstacleContact* oc);
    // 追击核心：A* 路径 + 平滑转向。
    void update_chase_behavior(float dt, Transform* t, Velocity* v, PathFollowAI* pf,
                               const Transform* pt, float dir_x, float dir_y,
                               ObstacleContact* oc);
    // 逃跑核心：复用路径跟随，速度倍率由调用方写入。
    void update_flee_behavior(float dt, Transform* t, Velocity* v, PathFollowAI* pf,
                              const Transform* pt, float dir_x, float dir_y, ObstacleContact* oc);
    // 远程射击：冷却就绪且玩家在射程内时发射子弹。
    void try_ranged_attack(World& world, Entity self, RangedAttack* ra,
                           const Transform* t, const Transform* pt,
                           float dist, float dir_x, float dir_y, float dt);
};
