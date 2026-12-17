// Web 侧共享类型：定义 C++ → wasm 线性内存 → Canvas 的协议结构与枚举映射。
// 所有结构体字节布局须与 C++ 侧（OutputSystem.h 等）逐字节对齐，任一侧改动必须同步。
// 元素类型，取值与 C++ ElementType 一致（0=None）
export enum ElementType {
  None = 0,
  Pyro,
  Hydro,
  Electro,
  Cryo,
  Anemo,
  Geo,
}

// 实体类型，取值与 C++ Identity 一致（3=AoEZone、4=Wall 未声明；Wall 走独立矩形通道）
export enum EntityType {
  Player = 0,
  Enemy = 1,
  Bullet = 2,
  Pickup = 5,  // 可拾取道具（结晶晶片等）
}

// 与 C++ 侧 RenderCommand 严格对齐（40 字节 stride）
//   [0,8)    x, y                 (f32 × 2)
//   [8,12)   radius               (f32)
//   [12,16)  r, g, b, a           (u8 × 4)
//   [16]     entity_type          (u8, Identity 枚举)
//   [17]     element1_type        (u8, 内圈附着元素, ElementType, 0=None)
//   [18]     reaction_mask_lo     (u8, 反应位掩码 byte0；bit i = ReactionType#i 本帧发生)
//   [19]     element2_type        (u8, 外圈共存元素, ElementType, 0=None)
//   [20]     element1_gauge       (u8, 当前量/初始量比例, 0-255)
//   [21]     element2_gauge       (u8, 当前量/初始量比例, 0-255)
//   [22]     bullet_strength      (u8, 子弹强度档；玩家复用为护盾层数，敌人复用为冻结标志)
//   [23]     reaction_mask_hi     (u8, 反应位掩码 byte1)
//   [24,28)  facing_dx            (f32, 玩家朝向X / 子弹速度方向X)
//   [28,32)  facing_dy            (f32, 玩家朝向Y / 子弹速度方向Y)
//   [32]     element_type         (u8, 敌人本体元素类型, 非敌人填 0)
//   [33]     anim_seed            (u8, 循环动画相位种子，客户端用于错开史莱姆蹦跳)
//   [34,36)  entity_id            (u16, 实体 ID 低 16 位，供客户端追踪特效归属)
//   [36]     reaction_mask_2      (u8, 反应位掩码 byte2)
//   [37]     reaction_mask_3      (u8, 反应位掩码 byte3)
//   [38,40)  reserved             (u16, 对齐填充)
export interface RenderCommand {
  x: number;
  y: number;
  radius: number;
  r: number;
  g: number;
  b: number;
  a: number;
  entity_type: number;
  element1_type: number;   // 内圈附着元素
  reaction_mask_lo: number; // 本帧反应位掩码：byte0
  element2_type: number;   // 外圈共存元素
  element1_gauge: number;  // 内圈量条比例（0-255 = 当前量/初始量）
  element2_gauge: number;  // 外圈量条比例（0-255 = 当前量/初始量）
  bullet_strength: number; // 子弹强度档 0Weak/1Medium/2Strong/3Extra；玩家复用为护盾层数，敌人复用为冻结标志
  reaction_mask_hi: number; // 本帧反应位掩码：byte1
  facing_dx: number;
  facing_dy: number;
  element_type: number;    // 敌人本体元素类型（ElementType enum）
  anim_seed: number;       // 循环动画相位种子（错开同屏史莱姆蹦跳）
  entity_id: number;       // 实体 ID 低 16 位（追踪附着特效归属）
  reaction_mask_2: number; // 本帧反应位掩码：byte2
  reaction_mask_3: number; // 本帧反应位掩码：byte3
}

export interface InputState {
  moveUp: boolean;
  moveDown: boolean;
  moveLeft: boolean;
  moveRight: boolean;
  mouseX: number;
  mouseY: number;
  mouseClick: boolean;       // 左键 → Weak 子弹
  mouseRightClick: boolean;  // 右键 → Strong 子弹
  elemKey: number;           // 数字键 1-6 切玩家元素（0=没按，1=火…6=岩）
}

// ElementType → 画布颜色
export const ELEMENT_COLORS: Record<number, string> = {
  [ElementType.None]:    '#888888',
  [ElementType.Pyro]:    '#EF7938',
  [ElementType.Hydro]:   '#4CC2F1',
  [ElementType.Electro]: '#AF8CF0',
  [ElementType.Cryo]:    '#9FD6E0',
  [ElementType.Anemo]:   '#75D2B2',
  [ElementType.Geo]:     '#FAB632',
};

// ElementType → 中文名
export const ELEMENT_NAMES: Record<number, string> = {
  [ElementType.None]:    '',
  [ElementType.Pyro]:    '火',
  [ElementType.Hydro]:   '水',
  [ElementType.Electro]: '雷',
  [ElementType.Cryo]:    '冰',
  [ElementType.Anemo]:   '风',
  [ElementType.Geo]:     '岩',
};

// ReactionType 整数值 → 中文名（与 C++ 枚举一一对应，1~16）
export const REACTION_NAMES: Record<number, string> = {
  0: '',
  1: '蒸发',
  2: '蒸发',
  3: '融化',
  4: '融化',
  5: '超载',
  6: '感电',
  7: '冻结',
  8: '超导',
  9: '火扩散',
  10: '水扩散',
  11: '雷扩散',
  12: '冰扩散',
  13: '火结晶',
  14: '水结晶',
  15: '雷结晶',
  16: '冰结晶',
};

// 反应枚举最大有效 ID（与 C++ ReactionType 的 CrystallizeCryo 对齐，遍历位掩码时使用）
export const REACTION_MAX_ID = 16;

// 函数功能：把 u8 量条解码为 0~1 比例（0-255 对应 当前量/初始量 的 0%~100%）
// 参数：u8 — C++ 打包的量条字节
// 返回值：0~1 之间的比例
export function unpackGauge(u8: number): number {
  return Math.max(0, Math.min(1, u8 / 255));
}

// 血条数据：独立于 RenderCommand 的单独通道，与 C++ HealthBarInfo 对齐（16 字节 stride）
//   [0,4)  x       (f32)  血条中心 X
//   [4,8)  y       (f32)  血条中心 Y
//   [8,12) width   (f32)  血条总宽度
//   [12]   ratio   (u8)   血量比例 0-255 → 0-100%
//   [13]   preset_id (u8) 敌人预设 ID（与 EnemyPreset::preset_id 对齐，临时用于显示类型名）
export interface HealthBarInfo {
  x: number;
  y: number;
  width: number;
  ratio: number;
  preset_id: number;
}

// 伤害飘字数据：独立通道，与 C++ DamageNumber 对齐（16 字节 stride）
//   [0,4)  x       (f32)
//   [4,8)  y       (f32)
//   [8,12) amount  (i32)  整数伤害
//   [12]   r       (u8)
//   [13]   g       (u8)
//   [14]   b       (u8)
//   [15]   is_transformative (u8)  1=剧变（小字右侧），0=直伤/增幅（大字）
export interface DamageNumber {
  x: number;
  y: number;
  amount: number;
  r: number;
  g: number;
  b: number;
  is_transformative: number;
}

// 墙体渲染数据：矩形通道，与 C++ WallRenderInfo 对齐（20 字节 stride）
//   [0,4)   x       (f32)  矩形中心 X
//   [4,8)   y       (f32)  矩形中心 Y
//   [8,12)  width   (f32)  矩形宽
//   [12,16) height  (f32)  矩形高
//   [16]    r       (u8)
//   [17]    g       (u8)
//   [18]    b       (u8)
//   [19]    a       (u8)
export interface WallRenderInfo {
  x: number;
  y: number;
  width: number;
  height: number;
  r: number;
  g: number;
  b: number;
  a: number;
}

// 命中特效数据：独立通道，与 C++ HitFx 对齐（28 字节 stride）
//   [0,4)   x          (f32)  命中点 X
//   [4,8)   y          (f32)  命中点 Y
//   [8]     r          (u8)
//   [9]     g          (u8)
//   [10]    b          (u8)
//   [11]    hit_type   (u8)   0=命中敌人  1=命中墙体  2=扩散范围环
//   [12,16) scale      (f32)  尺寸系数；hit_type=2 时为伤害半径（px / 20）
//   [16,20) dir_x      (f32)  子弹飞行方向 X；hit_type=2 时为传播半径（px / 20）
//   [20,24) dir_y      (f32)  子弹飞行方向 Y；hit_type=2 时恒为 0
//   [24]    element    (u8)   子弹元素类型（ElementType）
//   [25,28) _pad       (u8 × 3, 显式补齐)
export interface HitFx {
  x: number;
  y: number;
  r: number;
  g: number;
  b: number;
  hit_type: number;
  scale: number;
  dir_x: number;
  dir_y: number;
  element: number;
}
