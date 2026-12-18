#pragma once
#include "../core/World.h"
#include "../utils/ElementType.h"
#include "../components/RangedAttack.h"
#include "../gameplay/BulletPool.h"

// 输入状态快照（TS 侧每帧写入，C++ 侧只读）
struct InputState {
    bool move_up         = false;  //W 键按下
    bool move_down       = false;  //S 键按下
    bool move_left       = false;  //A 键按下
    bool move_right      = false;  //D 键按下
    float mouse_x        = 0.0f;   //鼠标世界坐标 X（像素）
    float mouse_y        = 0.0f;   //鼠标世界坐标 Y（像素）
    bool mouse_click     = false;  //鼠标左键按下（Weak 子弹）
    bool mouse_right_click = false;//鼠标右键按下（Strong 子弹）
    int  element_key     = 0;      //数字键 1-6 切角色元素
};

extern InputState g_input;  //全局输入实例（wasm_api.cpp 写，InputSystem 读）

// InputSystem：流水线第 2 步（AttackCooldownSystem 之后），读 g_input → 写玩家
// Velocity/FacingDirection → 递减并查 RangedAttack 冷却 → fire() 生成子弹。
class InputSystem : public System {
public:
    void update(World& world, float dt) override;

private:
    // 数字键 1-6 → 对应 ElementType 枚举值（数组下标即按键，索引 0=不用）
    // 1=Pyro火 2=Hydro水 3=Electro雷 4=Cryo冰 5=Anemo风 6=Geo岩
    static constexpr ElementType s_key_to_elem[7] = {
        ElementType::None,    // 0 占位
        ElementType::Pyro,    // 1 火
        ElementType::Hydro,   // 2 水
        ElementType::Electro, // 3 雷
        ElementType::Cryo,    // 4 冰
        ElementType::Anemo,   // 5 风
        ElementType::Geo,     // 6 岩
    };

    // 从 BulletPool 取实体装配子弹并发射；ra 为玩家开火配置，ps 可为 nullptr（用默认倍率）。
    void fire(World& world, float from_x, float from_y, float dir_x, float dir_y,
              const RangedAttack* ra, ElementType elem,
              ElementStrength strength = ElementStrength::Weak,
              const struct PlayerStats* ps = nullptr);
};
