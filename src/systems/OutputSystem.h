#pragma once
#include "../core/World.h"
#include "../components/singletonComponents/DamageNumberQueue.h"
#include "../components/singletonComponents/HitFxQueue.h"
#include <cstdint>
#include <vector>

// 渲染命令：C++ → WASM 线性内存 → TS Canvas 的 40 字节协议，字段顺序/大小必须两端同步。
struct RenderCommand {
    float   x, y;           //[0,8)    圆心坐标（像素）
    float   radius;         //[8,12)   渲染半径（像素）
    uint8_t r, g, b, a;     //[12,16)  RGBA 颜色
    uint8_t entity_type;    //[16]     实体类型 Identity 枚举值(0=Player/1=Enemy/2=Bullet)
    uint8_t element1_type;  //[17]     附着元素1（内圈，ElementType，0=None）
    uint8_t reaction_mask_lo;  //[18]  本帧触发反应位掩码 byte0（index = static_cast<int>(ReactionType)）
    uint8_t element2_type;  //[19]     附着元素2（外圈，共存专用，ElementType，0=None）
    uint8_t element1_gauge; //[20]     元素1剩余量归一化：0-255 线性对应 0-100% 进度
    uint8_t element2_gauge; //[21]     元素2剩余量归一化（同上）
    uint8_t bullet_strength;//[22]     子弹强度档（ElementStrength：0Weak/1Medium/2Strong/3Extra；敌人玩家填0）
    uint8_t reaction_mask_hi;  //[23]  反应位掩码 byte1（与 [18] 拼成低 16 位）
    float   facing_dx;      //[24,28)  玩家朝向X / 子弹速度方向X
    float   facing_dy;      //[28,32)  玩家朝向Y / 子弹速度方向Y
    uint8_t element_type;   //[32]     敌人本体元素类型（ElementType 值，非敌人填 0）
    uint8_t anim_seed;      //[33]     循环动画相位种子（每实体稳定，客户端用于错开史莱姆蹦跳）
    uint16_t entity_id;     //[34,36)  实体 ID 低 16 位（供客户端追踪附着特效归属）
    uint8_t reaction_mask_2;   //[36]  反应位掩码 byte2（bit16~23）
    uint8_t reaction_mask_3;   //[37]  反应位掩码 byte3（bit24~31）
    uint16_t reserved;      //[38,40)  对齐填充，保持 40 字节
};
static_assert(sizeof(RenderCommand) == 40, "RenderCommand 必须保持 40 字节");

extern std::vector<RenderCommand> g_render_commands;

// 血条通道（独立于 RenderCommand）：OutputSystem 填充，TS 在实体头顶绘制。
struct HealthBarInfo {
    float   x, y;       // 血条中心坐标（TS 侧据此定位，通常在实体头顶）
    float   width;      // 血条总宽度（像素）
    uint8_t ratio;      // 当前血量比例 0~255 线性对应 0%~100%
    uint8_t preset_id;  // 敌人预设 ID（EnemyPreset::preset_id，临时用于血条显示类型名）
};

extern std::vector<HealthBarInfo> g_health_bars;

// 伤害飘字：DamageSystem 写 DamageNumberQueue 单例组件，wasm_api 直接读取，
// TS 负责渐隐 + 上浮；结构体见 DamageNumberQueue.h。

// 墙体通道（20 字节，不占用 RenderCommand）：x/y/width/height 为 f32，后接 RGBA 各一字节。
struct WallRenderInfo {
    float   x, y;
    float   width, height;
    uint8_t r, g, b, a;
};

extern std::vector<WallRenderInfo> g_walls;

// 命中特效通道（28 字节）：x/y/scale/dir_x/dir_y 为 f32，r/g/b/hit_type/element 各一字节（hit_type 0=实体 1=墙）；
// 由 OutputSystem 写 HitFxQueue，wasm_api 直接读取，结构体见 HitFxQueue.h。

// OutputSystem：流水线最后一步，把本帧实体打包成渲染/血条/墙体通道，
// 并消费 HitEventQueue 生成特效、归池子弹。
class OutputSystem : public System {
public:
    // 构建本帧全部渲染数据。
    void update(World& world, float dt) override;
};
