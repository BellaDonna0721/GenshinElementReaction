#pragma once
#include "../core/World.h"
#include "../utils/ElementType.h"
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

// 输入系统：第 2 步流水线（AttackCooldownSystem 之后，冷却已被递减）
//   读 g_input → 写玩家 Velocity/FacingDirection → 查玩家 AttackCooldown → fire() 生成子弹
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

    // 发射一颗子弹：从 BulletPool 拿实体 → 装配 7 个组件
    //   elem     = 子弹携带的元素（决定 ElementPayload + 子弹颜色）
    //   strength = 元素强度档（Weak / Medium / Strong），默认 Weak 保持左键兼容
    //   gs       = 全局游戏状态（读 base.bullet_base_damage），可为 nullptr
    //   ps       = 玩家运行时属性（读 atk_dmg_mult 伤害倍率），可为 nullptr
    void fire(World& world, float from_x, float from_y, float dir_x, float dir_y,
              ElementType elem, ElementStrength strength = ElementStrength::Weak,
              struct GameState* gs = nullptr, const struct PlayerStats* ps = nullptr);
};
