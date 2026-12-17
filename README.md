# GenshinElementReaction

仿《原神》元素反应机制的 ECS 游戏原型：C++20 负责游戏逻辑并编译为 WebAssembly，TypeScript + Canvas 2D 负责输入、渲染与界面。

## 功能概览

- **元素反应**：蒸发 / 融化 / 超载 / 感电 / 冻结 / 超导 / 扩散 / 结晶，含元素量衰减、附着 ICD、水雷共存、冻结藏元素与多反应同帧显示。
- **训练模式**：固定木桩 + 反应记录面板，适合练习元素附着与反应顺序。
- **关卡模式**：波次刷怪、Boss AI（A* 寻路 / 三态状态机 / 远程射击）、击杀计分、通关选增益、死亡或全关完成结算。
- **关卡编辑器**：`web/editor.html` 可视化编辑墙体、出生点、敌人波次，导入导出 `levels.json`，并实时预览寻路膨胀格。

## 技术栈

| 层级 | 技术 | 说明 |
|------|------|------|
| 游戏逻辑 | C++20 + Emscripten → WebAssembly | ECS 世界、组件池、系统流水线、元素反应、碰撞、AI、关卡、渲染数据打包 |
| 交互/渲染 | TypeScript + HTML5 Canvas 2D | 键鼠输入、实体与元素光环绘制、飘字/特效、菜单/HUD/增益界面 |
| 构建 | CMake + emcmake / esbuild | 清理并重编 WASM，打包 `main.ts` 与 `editor.ts` |
| 关卡数据 | JSON + 可视化编辑器 | 归一化坐标，运行时通过 `wasm_load_levels` 传入 C++ |

## 前置条件

- **Emscripten SDK（emsdk）**：默认路径 `D:\emsdk` 且已激活。若安装在其他位置，修改 [build.bat](file:///d:/study/GenshinElementReaction/build.bat) 第 8 行的 `PATH`（涉及 `upstream\bin`、`upstream\emscripten`、`node\...\bin`、`python\...` 四个子路径）。
- **CMake ≥ 3.10**
- **Node.js + esbuild**（`build.bat` 直接调用 `esbuild`，需在 PATH 中）
- **Windows 10/11**（批处理脚本）；运行需支持 WebAssembly 的现代浏览器

## 快速开始

### 1. 构建

```powershell
.\build.bat
```

脚本会：

1. 删除旧 `build/`，避免 CMake 缓存导致改配置不生效；
2. 用 `emcmake` 生成 Release 构建并编译链接 `game.wasm` / `game.js`；
3. 将 WASM 产物拷贝到 `dist/`；
4. 用 esbuild 打包 `web/main.ts` 与 `web/editor.ts`。

构建完成后 `dist/` 应包含 `game.js`、`game.wasm`、`main.js`、`editor.js`。

### 2. 启动本地服务器

```powershell
.\serve.bat
```

- 游戏：<http://localhost:3000/web/index.html>
- 编辑器：<http://localhost:3000/web/editor.html>

`serve.py` 会禁用缓存；若仍加载旧代码，请按 **Shift + F5** 强制刷新。

## 操作说明

| 按键 / 操作 | 功能 |
|-------------|------|
| `W` `A` `S` `D` / 方向键 | 玩家四向移动 |
| 鼠标移动 | 改变玩家朝向（角色旁白色三角指示） |
| 鼠标左键 | 发射当前元素的 **弱** 元素子弹 |
| 鼠标右键 | 发射当前元素的 **强** 元素子弹 |
| 数字键 `1`~`6` | 切换元素：火 / 水 / 雷 / 冰 / 风 / 岩 |
| `Esc` | 暂停 / 恢复 |
| 右上角暂停面板 | 继续、重新开始、返回主菜单 |

元素颜色：火红、水蓝、雷紫、冰蓝白、风浅绿、岩土黄。左侧面板高亮当前元素。

## 元素反应系统

### 元素强度

所有附着与子弹载荷按「理论 GU → 实际初始量 ×0.8 → 非线性持续时间 + 线性衰减」统一查表：

| 档位 | 理论 GU | 实际初始量 | 持续时间 | 衰减速率（/s） |
|------|---------|------------|----------|----------------|
| Weak | 1.0 | 0.8 | 9.5 s | ≈0.0842 |
| Medium | 1.5 | 1.2 | 10.75 s | ≈0.1116 |
| Strong | 2.0 | 1.6 | 12.0 s | ≈0.1333 |
| ExtraStrong | 4.0 | 3.2 | 17.0 s | ≈0.1882 |

### 同元素刷新

命中元素与目标已有附着相同时刷新而非新增：

- 元素量取较大者（弱命中不稀释光环）；
- 衰减速率保持首次附着的值；
- 按 `duration = gauge / decay_rate` 反算持续时间；
- `initial_gauge` 同步刷新，量条始终从 100% 开始。

### 元素消耗比（目标量 / 触发量）

- **1:2**：水→火、火→冰；
- **1:1**：其余普通反应；
- **1:0.5**：扩散与结晶（触发:目标 = 2:1）。

消耗后目标量 ≤ 0 则清除附着，否则保留余量。大多数反应后手元素不残留；**扩散例外**：风不被扣减，可链式消耗多个共存槽，但风本身仍不可附着。

### 水雷共存与感电

Hydro + Electro 进入双槽共存：
- 每 1 秒结算一次感电 DoT，双方各扣 0.4 gauge，并产生一段剧变伤害；
- 第三元素命中时按 **雷优先 → 水其次** 的顺序链式消耗；
- 任一槽清空后退出共存并重置 DoT 计时。

**后手元素残留规则**：
- 后手元素参与反应后不残留（`remaining` 扣完即丢弃）。
- **扩散**：风与目标按 2:1 消耗，因此一次风命中能扩散的元素总量取决于**风的剩余量**——1U 风只能消耗 0.5U 目标元素，通常只够扩散第一个元素；只有剩余风量仍能消耗第二个元素时才会出现「双扩散」。Anemo 本身不可附着，最终不残留。

### 冻结

Cryo + Hydro 按 1:1 消耗并生成冻元素：

- 冻元素量 = 2 × 消耗量；未消耗完的水/冰作为**藏元素**保留；
- 冻结中衰减速率从 0.4/s 起步，每秒 +0.1/s；解除后每秒 -0.2/s 回归 0.4/s；
- 渲染上冻元素为亮淡蓝 `#BFFFFF`，敌人身体叠加淡蓝覆盖层。

| 第三元素 | 行为 |
|----------|------|
| 水/冰 | 有对立藏元素时 1:1 反应生成冻元素（2× 量），余量不残留；无对立藏元素则附着为藏元素 |
| 火/雷 | 优先消耗藏冰，再消耗冻元素 |
| 风 | 优先扩散藏元素，再扩散冻元素（消耗比 2:1） |
| 岩 | 不与冻元素反应；仅当存在藏元素时按 2:1 结晶并产出藏元素晶片 |

### 附着 ICD
每个目标实体独立维护 **6 种可附着元素 × 2 档位 = 12 组** 有效冷却计数器（计数数组按枚举下标开 7×2=14 槽，`None` 行仅占位、不参与判定）：

- 分组 key = 触发元素 × 攻击档位，2 档独立计时；
- 周期 2.5 s；首次命中启动计时；
- 放行条件 `counter % 3 == 1`（第 1、4、7… 次命中），其余命中不挂元素也不触发反应；
- 周期到点后 `counter` 归零，下次命中重新开始。


### 反应表
`ReactionType` 枚举值同时作为位掩码 index：

| 反应名（ID=位索引） | 元素组合（后手 → 先手） | 消耗比 | 备注 |
|--------------|--------------------------|--------|------|
| 蒸发 Vaporize（1） | Hydro → Pyro | 1 : 2.0 | 水克火，目标火元素被双倍消耗 |
| 蒸发 ReverseVaporize（2） | Pyro → Hydro | 1 : 0.5 | 火被水克，半效率消耗水 |
| 融化 Melt（3） | Pyro → Cryo | 1 : 2.0 | 火克冰 |
| 融化 ReverseMelt（4） | Cryo → Pyro | 1 : 0.5 | 冰被火克 |
| 超载 Overload（5） | Pyro ↔ Electro | 1 : 1.0 | 双向对等 |
| 感电 ElectroCharged（6） | Electro ↔ Hydro | 共存 | 双元素共存，每 1s 各扣 0.4 DoT |
| 冻结 Frozen（7） | Cryo ↔ Hydro | 1 : 1.0 | 双向对等 |
| 超导 Superconduct（8） | Cryo ↔ Electro | 1 : 1.0 | 双向对等 |
| 火扩散 SwirlPyro（9） | Anemo → Pyro | 1 : 0.5 | 风:目标=2:1，风量不足时只扩散一个元素 |
| 水扩散 SwirlHydro（10） | Anemo → Hydro | 1 : 0.5 | 同上 |
| 雷扩散 SwirlElectro（11） | Anemo → Electro | 1 : 0.5 | 同上 |
| 冰扩散 SwirlCryo（12） | Anemo → Cryo | 1 : 0.5 | 同上 |
| 火结晶 CrystallizePyro（13） | Geo → Pyro | 1 : 0.5 | 单向（Geo 不可附着） |
| 水结晶 CrystallizeHydro（14） | Geo → Hydro | 1 : 0.5 | 同上 |
| 雷结晶 CrystallizeElectro（15） | Geo → Electro | 1 : 0.5 | 同上 |
| 冰结晶 CrystallizeCryo（16） | Geo → Cryo | 1 : 0.5 | 同上 |

> 扩散拆成 4 个类型，使风命中水雷共存目标时可同时显示「雷扩散 + 水扩散」。
> 结晶同样拆成 4 个类型，便于按元素独立扩展（如各元素晶片厚度、护盾强度）。

### 剧变反应伤害

剧变伤害**与子弹基础伤害无关**，只取决于反应类型与触发方元素精通：

```
剧变伤害 = base(反应类型) × (1 + EM / (EM + 45))
```

| 反应 | base | 说明 |
|------|------|------|
| 超载 Overload | 8.0 | 基准锚点（约 0.8 发直伤） |
| 感电 ElectroCharged | 5.5 | 每次结算（1s 一跳） |
| 超导 Superconduct | 5.0 | 本项目无物理伤害、减物抗无法兑现，用伤害补偿 |
| 扩散 Swirl | 3.0 | 本项目无 AoE/传播，相对上调 |

- 精通曲线是饱和曲线而非线性：EM=2 时 +4.3%，EM=52 时 +53.6%，避免堆精通后数值爆炸。
- 系数比参考原神（超载 2.75 : 感电 2.0 : 超导 1.5 : 扩散 0.6）整体压缩，并对缺失机制做补偿。

### 剧变反应伤害 ICD（TransformativeReactionICDStatus）

每个目标实体独立维护一个 **0.5s 窗口**，限制剧变伤害的结算次数：

- **低频组（上限 1 次）**：超载、感电
- **高频组（上限 2 次）**：超导、扩散
- 被拦截时**反应照常发生**（照常扣附着量、照常写反应事件），只是不产生伤害与伤害飘字。

### 多反应同时显示

同一帧可发生多个反应（如感电 DoT + 超载 + 蒸发），通过 **ReactionEventQueue → uint32 位掩码** 传递：

- `ElementReactionSystem` 每产生一次反应就向 `ReactionEventQueue`（单例，挂 Entity 0）写一条事件（目标 / 类型 / 伤害元素 / 伤害值 / 晶片元素）。
- `OutputSystem` 按目标把本帧事件折叠成位掩码，用 `reaction_mask_lo`（byte[18]）+ `reaction_mask_hi`（byte[23]）+ `reaction_mask_2`（byte[36]）+ `reaction_mask_3`（byte[37]）写 `RenderCommand`，随后清空队列。
- TS 侧解码位掩码，每个反应生成一条独立飘字，同帧多反应**上下堆叠**并各自渐隐。

### 不可附着元素（仅后手触发）
- **Anemo（风）、Geo（岩）**：永远不会作为附着状态挂在敌人身上，命中反应后不残留。扩散/结晶只在它们作后手子弹时触发。
- 其余 **Pyro / Hydro / Electro / Cryo** 皆为可附着元素，命中无反应的目标会按元素强度表标准附着。

## 关卡、增益与敌人

- 关卡数据位于 `web/levels/levels.json`，可在编辑器中修改后导出覆盖；坐标均为 0~1 归一化值。
- 通关后（`is_getbuff = true`）随机给出 3 个增益候选：

| 增益 | 效果 |
|------|------|
| 攻击强化 | 子弹伤害 +20% |
| 疾速射击 | 攻击冷却 -15% |
| 疾风步 | 移动速度 +15% |
| 强健体魄 | 生命上限 +30 |
| 治愈之光 | 立即回复 50% 生命 |
| 元素强化 | 元素伤害加成 +25% |
| 护盾扩容 | 护盾层数上限 +1 |
| 元素精通 | 元素精通 +5 |

### 敌人预设（preset_id）
- `0` 火史莱姆（Pyro/Weak）、`1` 水史莱姆（Hydro/Weak）、`2` 冰史莱姆（Cryo/Medium）、`3` 大型雷史莱姆（Boss，Electro/Medium，A* 追击 + 远程射击）、`4` 雷史莱姆（Electro/Weak）、`5` 风史莱姆（Anemo/Weak，无自附着元素）、`6` 岩史莱姆（Geo/Weak，无自附着元素）。

- 岩结晶会掉落护盾晶片，拾取后增加护盾层数；护盾优先抵挡伤害。

## 目录结构

```
GenshinElementReaction/
├── build.bat / serve.bat / serve.py   # 构建与本地服务器
├── CMakeLists.txt                     # Emscripten 构建配置
├── dist/                              # 构建产物（game.js/wasm、main.js、editor.js）
├── build/                             # CMake 构建缓存（不入库）
├── benchmark/                         # 独立基准测试
├── src/                               # C++ 游戏逻辑
│   ├── core/                          # ECS：Entity、组件注册/稀疏集、World 调度
│   ├── components/                    # 纯数据组件（含 singletonComponents 全局单例）
│   ├── systems/                       # 无状态系统：输入/移动/碰撞/反应/伤害/AI/关卡/输出…
│   ├── gameplay/                      # 生成预设、子弹池、敌人管理、关卡加载、增益、WASM API
│   ├── utils/                         # 元素类型/颜色、随机数、A*、世界常量
│   └── importFiles/                   # nlohmann/json 与自定义哈希表
└── web/                               # TypeScript 交互与渲染
    ├── index.html / main.ts / render.ts / types.ts
    ├── editor.html / editor.ts        # 可视化关卡编辑器
    ├── levels/                        # 关卡 JSON
    └── assets/                        # 玩家行走图/备用立绘 + fx/（pixelfx 像素史莱姆与命中特效精灵图）
```

## 设计约定

- 组件只存数据，业务逻辑集中在 System；组件之间不互相 include，共享类型放在 `utils/`。
- 实体差异用 `IdentityTag` + 组件组合表达，不用继承。
- 组件池为 Sparse Set；实体 ID 从空闲栈复用。
- 子弹使用对象池（40 个），生成统一走 `spawn_bullet`，归还统一走 `release_bullet_entity`。
- `RenderCommand` 固定 40 字节，与 TS 逐字节对齐；其他渲染数据走独立通道，字段变更需两端同步。
- 世界坐标 `1000 × 700`，原点在左上角，Y 轴向下。
- 系统顺序固定：AttackCooldown → Input → Lifetime → EnemyAI → Movement → Collision → Pickup → ElementReaction → Damage → Level → Output。
- 元素色统一来自 `get_element_color()`；元素枚举与强度参数统一来自 `utils/ElementType.h`。

## TODO

- [✔] 玩家/敌人血量、伤害结算与伤害飘字
- [✔] 冻结、扩散、结晶、感电等反应与控制
- [✔] 敌人 AI（三态状态机、巡逻、A* 追击、逃跑、远程攻击）
- [✔] 波次关卡、增益选择、计分与胜负结算
- [✔] 可视化关卡编辑器
- [ ] 超载范围爆炸、超导减物抗等剧变反应的具体效果
- [ ] 扩散 AoE、草原核、结晶护盾的实体化表现
- [ ] 肉鸽关卡与更多敌人类型

## License

学习项目，MIT。

### 素材来源与授权

本项目运行时使用的第三方素材如下，版权归各原作者 / 米哈游所有，仅用于学习与非商业演示；用于其他用途前请自行确认并遵守对应授权。

- **像素史莱姆、命中 / 撞击 / 闪电 / 霜爆特效**：来自 [pixelfx](https://pixelfx.io/)（MIT，可商用），位于 `web/assets/fx/`，许可证见 `web/assets/fx/LICENSE-pixelfx.txt`。
- **玩家行走图（派蒙）**：裁切自 B 站 UP 主「流云影羽」的《原神》像素素材无偿分享系列，原素材见其 [B 站个人空间](https://space.bilibili.com/252940862)（系列示例：[《原神》像素素材 第三弹 稻妻篇](https://www.bilibili.com/video/BV1kwWd6QEKU/)）。使用需遵守作者的使用说明与《原神》同人创作指南；本项目仅取用派蒙的四方向行走帧，位于 `web/assets/paimon-walk.png`。

游戏内元素符号、UI 文本、关卡数据等均为本项目自制。