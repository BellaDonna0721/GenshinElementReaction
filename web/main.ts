import {
  InputState, ElementType, HealthBarInfo, DamageNumber, WallRenderInfo, HitFx,
  RenderCommand, REACTION_NAMES,
} from './types.js';
import { Renderer } from './render.js';

interface GameModule {
  _wasm_init: () => void;
  _wasm_update: (dt: number) => void;
  _wasm_set_input: (
    up: number, down: number, left: number, right: number,
    mouse_x: number, mouse_y: number, mouse_click: number,
    mouse_right_click: number, element_key: number
  ) => void;
  _wasm_get_render_data: () => number;
  _wasm_get_render_count: () => number;
  _wasm_get_health_data: () => number;
  _wasm_get_health_count: () => number;
  _wasm_get_damage_numbers: () => number;
  _wasm_get_damage_number_count: () => number;
  _wasm_get_wall_data: () => number;
  _wasm_get_wall_count: () => number;
  _wasm_get_hit_fx_data: () => number;
  _wasm_get_hit_fx_count: () => number;
  _wasm_get_boss_path_data: () => number;
  _wasm_get_boss_path_count: () => number;
  _wasm_get_costmap_data: () => number;
  _wasm_spawn_enemy: (preset_id: number, x: number, y: number) => number;
  _wasm_remove_enemy: (entity_id: number) => void;
  _wasm_clear_enemies: () => void;
  _wasm_get_alive_enemy_count: () => number;
  _wasm_reset: () => void;
  _wasm_start_game: () => void;
  _wasm_get_game_phase: () => number;
  _wasm_get_score: () => number;
  _wasm_get_level: () => number;
  _wasm_get_player_hp_ratio: () => number;
  _wasm_get_buff_choices: (out_ptr: number) => number;
  _wasm_select_buff: (buff_id: number) => void;
  _wasm_get_active_buff_count: () => number;
  _wasm_get_active_buff: (idx: number) => number;
  _wasm_get_buff_count: () => number;
  _wasm_get_buff_name: (id: number, buf: number, len: number) => number;
  _wasm_get_buff_desc: (id: number, buf: number, len: number) => number;
  _wasm_get_world_size: () => number;
  _wasm_load_levels: (ptr: number, len: number) => void;
  _malloc: (size: number) => number;
  _free: (ptr: number) => void;
  HEAPF32: Float32Array;
  HEAPU8: Uint8Array;
  HEAP32: Int32Array;
}

// 增益信息表：wasm 初始化后由 C++ BuffRegistry 运行时拉取填充
// C++ 是唯一数据源，避免 TS 维护副本与枚举/注册表漂移导致出现 ???
let BUFF_INFO: Array<{ name: string; desc: string }> = [];

// 函数功能：从 wasm 拉取全部增益的名称与描述（UTF-8），填充 BUFF_INFO（wasm 初始化后调用一次）
// 参数：无
// 返回值：无
function loadBuffInfoFromWasm(): void {
  BUFF_INFO = [];
  const count = wasmModule._wasm_get_buff_count();
  const BUF_LEN = 128;
  const ptr = wasmModule._malloc(BUF_LEN);
  const decoder = new TextDecoder('utf-8');
  for (let i = 0; i < count; i++) {
    wasmModule._wasm_get_buff_name(i, ptr, BUF_LEN);
    // 拷贝到非 resizable 的新 ArrayBuffer，否则新版浏览器 TextDecoder.decode 会抛 TypeError
    const name = decoder.decode(new Uint8Array(wasmModule.HEAPU8.subarray(ptr, ptr + BUF_LEN))).split('\0')[0];
    wasmModule._wasm_get_buff_desc(i, ptr, BUF_LEN);
    const desc = decoder.decode(new Uint8Array(wasmModule.HEAPU8.subarray(ptr, ptr + BUF_LEN))).split('\0')[0];
    BUFF_INFO.push({ name, desc });
  }
  wasmModule._free(ptr);
}

let wasmModule: GameModule;
let renderer: Renderer;
let canvas: HTMLCanvasElement;
let lastTime: number = 0;
let running: boolean = false;
let paused: boolean = false;  // 暂停标志：true 时模拟冻结、显示暂停面板

// 场景状态：menu 主菜单 / help 帮助 / training 训练模式 / playing 关卡模式
type Scene = 'menu' | 'help' | 'training' | 'playing';
let currentScene: Scene = 'menu';
let wasmInited: boolean = false;  // wasm 是否已初始化

// ===== 训练模式：元素反应记录 =====
// 从进入训练模式开始累计的游戏时间（秒），用于给每条反应打时间戳（精确到 0.01s）
let trainingElapsed: number = 0;
// 反应记录：{ 发生时间(秒), 反应类型ID }，按发生顺序追加
interface ReactionLogEntry { time: number; reactionId: number; }
let reactionLog: ReactionLogEntry[] = [];
// 单条记录上限（防止长时间训练导致 DOM 无限增长），超出丢弃最旧的
const MAX_REACTION_LOG = 500;
// 面板 DOM 引用
let reactionLogEl: HTMLElement | null = null;
let reactionLogListEl: HTMLElement | null = null;
let reactionLogTimerEl: HTMLElement | null = null;

const input: InputState = {
  moveUp: false,
  moveDown: false,
  moveLeft: false,
  moveRight: false,
  mouseX: 0,
  mouseY: 0,
  mouseClick: false,
  mouseRightClick: false,
  elemKey: 0,
};

function onKeyDown(e: KeyboardEvent): void {
  switch (e.key.toLowerCase()) {
    case 'escape':
      if (paused) resumeGame();
      else pauseGame();
      break;
    case 'w': case 'arrowup':    input.moveUp = true; break;
    case 's': case 'arrowdown':  input.moveDown = true; break;
    case 'a': case 'arrowleft':  input.moveLeft = true; break;
    case 'd': case 'arrowright': input.moveRight = true; break;
    case '1': input.elemKey = 1; renderer.setCurrentElement(ElementType.Pyro);    break; // 火
    case '2': input.elemKey = 2; renderer.setCurrentElement(ElementType.Hydro);   break; // 水
    case '3': input.elemKey = 3; renderer.setCurrentElement(ElementType.Electro); break; // 雷
    case '4': input.elemKey = 4; renderer.setCurrentElement(ElementType.Cryo);    break; // 冰
    case '5': input.elemKey = 5; renderer.setCurrentElement(ElementType.Anemo);   break; // 风
    case '6': input.elemKey = 6; renderer.setCurrentElement(ElementType.Geo);     break; // 岩
  }
}

function onKeyUp(e: KeyboardEvent): void {
  switch (e.key.toLowerCase()) {
    case 'w': case 'arrowup':    input.moveUp = false; break;
    case 's': case 'arrowdown':  input.moveDown = false; break;
    case 'a': case 'arrowleft':  input.moveLeft = false; break;
    case 'd': case 'arrowright': input.moveRight = false; break;
  }
}

function onMouseMove(e: MouseEvent): void {
  const rect = canvas.getBoundingClientRect();
  const scaleX = canvas.width / rect.width;
  const scaleY = canvas.height / rect.height;
  input.mouseX = (e.clientX - rect.left) * scaleX;
  input.mouseY = (e.clientY - rect.top) * scaleY;
}

function onMouseDown(e: MouseEvent): void {
  if (e.button === 0) input.mouseClick = true;
  if (e.button === 2) input.mouseRightClick = true;
}
function onMouseUp(e: MouseEvent): void {
  if (e.button === 0) input.mouseClick = false;
  if (e.button === 2) input.mouseRightClick = false;
}

function syncInput(): void {
  wasmModule._wasm_set_input(
    input.moveUp ? 1 : 0,
    input.moveDown ? 1 : 0,
    input.moveLeft ? 1 : 0,
    input.moveRight ? 1 : 0,
    input.mouseX,
    input.mouseY,
    input.mouseClick ? 1 : 0,
    input.mouseRightClick ? 1 : 0,
    input.elemKey,
  );
  // element_key 只触发一次（脉冲式）：处理完这帧就归零，避免每秒切 60 次
  input.elemKey = 0;
}

// 读取 RenderCommand（严格 36 字节 stride）
// C++ ↔ TS 统一协议（必须与 OutputSystem.h 的 struct RenderCommand 逐字节对齐）:
//  [0,8)    x, y                        (f32 × 2)
//  [8,12)   radius                      (f32)
//  [12,16)  r, g, b, a                  (u8 × 4)
//  [16]     entity_type                 (u8)
//  [17]     element1_type (内圈附着元素) (u8, ElementType enum, 0=None)
//  [18]     reaction_mask_lo            (u8, 位掩码低 8 位，bit i → ReactionType#i)
//  [19]     element2_type (外圈共存元素) (u8, ElementType enum, 0=None)
//  [20]     element1_gauge              (u8, 0-255 线性 → 进度 0-100%)
//  [21]     element2_gauge              (u8, 0-255 线性 → 进度 0-100%)
//  [22]     bullet_strength             (u8, ElementStrength: 0Weak 1Medium 2Strong 3Extra; 敌人玩家填0)
//  [23]     reaction_mask_hi            (u8, 位掩码高 8 位，与 [18] 合并)
//  [24,28)  facing_dx                   (f32)  玩家朝向X / 子弹速度方向X
//  [28,32)  facing_dy                   (f32)  玩家朝向Y / 子弹速度方向Y
//  [32]     enemy_type                  (u8)  敌人本体元素类型（ElementType enum，非敌人填 0）
//  [33,36)  _pad                        (u8 × 3) 显式补齐到 36 字节
const STRIDE = 36;
function readRenderCommands(): import('./types.js').RenderCommand[] {
  const count = wasmModule._wasm_get_render_count();
  if (count <= 0) return [];

  const ptr = wasmModule._wasm_get_render_data();
  const heap = wasmModule.HEAPU8;
  const f32  = new Float32Array(heap.buffer);
  const result: import('./types.js').RenderCommand[] = [];

  for (let i = 0; i < count; i++) {
    const base = ptr + i * STRIDE;
    result.push({
      x:              f32[ base          / 4],
      y:              f32[(base + 4)    / 4],
      radius:         f32[(base + 8)    / 4],
      r:              heap[base + 12],
      g:              heap[base + 13],
      b:              heap[base + 14],
      a:              heap[base + 15],
      entity_type:    heap[base + 16],
      element1_type:  heap[base + 17],
      reaction_mask_lo: heap[base + 18],
      element2_type:  heap[base + 19],
      element1_gauge: heap[base + 20],
      element2_gauge: heap[base + 21],
      bullet_strength:heap[base + 22],
      reaction_mask_hi: heap[base + 23],
      facing_dx:      f32[(base + 24)   / 4],
      facing_dy:      f32[(base + 28)   / 4],
      enemy_type:     heap[base + 32],
    });
  }
  return result;
}

// 读取血条数据（HealthBarInfo，16 字节 stride）
//   [0,4)  x       (f32)
//   [4,8)  y       (f32)
//   [8,12) width   (f32)
//   [12]   ratio   (u8, 0-255 → 0-100%)
const HEALTH_STRIDE = 16;
function readHealthBars(): HealthBarInfo[] {
  const count = wasmModule._wasm_get_health_count();
  if (count <= 0) return [];

  const ptr = wasmModule._wasm_get_health_data();
  const heap = wasmModule.HEAPU8;
  const f32  = new Float32Array(heap.buffer);
  const result: HealthBarInfo[] = [];

  for (let i = 0; i < count; i++) {
    const base = ptr + i * HEALTH_STRIDE;
    result.push({
      x:     f32[ base        / 4],
      y:     f32[(base + 4)  / 4],
      width: f32[(base + 8)  / 4],
      ratio: heap[base + 12],
      enemy_type: heap[base + 13],
    });
  }
  return result;
}

// 读取伤害飘字数据（DamageNumber，16 字节 stride）
//   [0,4)  x       (f32)
//   [4,8)  y       (f32)
//   [8,12) amount  (i32)
//   [12]   r       (u8)
//   [13]   g       (u8)
//   [14]   b       (u8)
const DAMAGE_STRIDE = 16;
function readDamageNumbers(): DamageNumber[] {
  const count = wasmModule._wasm_get_damage_number_count();
  if (count <= 0) return [];

  const ptr = wasmModule._wasm_get_damage_numbers();
  const heap = wasmModule.HEAPU8;
  const f32  = new Float32Array(heap.buffer);
  const i32  = new Int32Array(heap.buffer);
  const result: DamageNumber[] = [];

  for (let i = 0; i < count; i++) {
    const base = ptr + i * DAMAGE_STRIDE;
    result.push({
      x:      f32[ base        / 4],
      y:      f32[(base + 4)  / 4],
      amount: i32[(base + 8)  / 4],
      r:      heap[base + 12],
      g:      heap[base + 13],
      b:      heap[base + 14],
      is_transformative: heap[base + 15],
    });
  }
  return result;
}

// 读取墙体数据（WallRenderInfo，20 字节 stride）
//   [0,4)   x       (f32)
//   [4,8)   y       (f32)
//   [8,12)  width   (f32)
//   [12,16) height  (f32)
//   [16]    r       (u8)
//   [17]    g       (u8)
//   [18]    b       (u8)
//   [19]    a       (u8)
const WALL_STRIDE = 20;
function readWalls(): WallRenderInfo[] {
  const count = wasmModule._wasm_get_wall_count();
  if (count <= 0) return [];

  const ptr = wasmModule._wasm_get_wall_data();
  const heap = wasmModule.HEAPU8;
  const f32  = new Float32Array(heap.buffer);
  const result: WallRenderInfo[] = [];

  for (let i = 0; i < count; i++) {
    const base = ptr + i * WALL_STRIDE;
    result.push({
      x:      f32[ base        / 4],
      y:      f32[(base + 4)  / 4],
      width:  f32[(base + 8)  / 4],
      height: f32[(base + 12) / 4],
      r:      heap[base + 16],
      g:      heap[base + 17],
      b:      heap[base + 18],
      a:      heap[base + 19],
    });
  }
  return result;
}

// 读取命中特效数据（HitFx，16 字节 stride）
//   [0,4)   x          (f32)
//   [4,8)   y          (f32)
//   [8]     r          (u8)
//   [9]     g          (u8)
//   [10]    b          (u8)
//   [11]    hit_type   (u8)   0=敌人  1=墙体
//   [12,16) scale      (f32)
const HIT_FX_STRIDE = 16;
function readHitFx(): HitFx[] {
  const count = wasmModule._wasm_get_hit_fx_count();
  if (count <= 0) return [];

  const ptr = wasmModule._wasm_get_hit_fx_data();
  const heap = wasmModule.HEAPU8;
  const f32  = new Float32Array(heap.buffer);
  const result: HitFx[] = [];

  for (let i = 0; i < count; i++) {
    const base = ptr + i * HIT_FX_STRIDE;
    result.push({
      x:        f32[ base        / 4],
      y:        f32[(base + 4)  / 4],
      r:        heap[base + 8],
      g:        heap[base + 9],
      b:        heap[base + 10],
      hit_type: heap[base + 11],
      scale:    f32[(base + 12) / 4],
    });
  }
  return result;
}

// 读取 Boss A* 路径调试数据（世界坐标点序列）
function readBossPath(): Array<{ x: number; y: number }> {
  const ptr = wasmModule._wasm_get_boss_path_data();  // 先填充缓存
  const count = wasmModule._wasm_get_boss_path_count();
  if (count <= 0) return [];

  const f32 = new Float32Array(wasmModule.HEAPF32.buffer);
  const base = ptr >> 2;  // float 索引 = byte ptr / 4
  const result: Array<{ x: number; y: number }> = [];
  for (let i = 0; i < count; i++) {
    result.push({ x: f32[base + i * 2], y: f32[base + i * 2 + 1] });
  }
  return result;
}

// 读取 Path grid 掩码（每格一个 float，-1=不可通行（墙+膨胀带+边界），0=可通行），供膨胀格标红用
const PATH_GRID_W = 40;
const PATH_GRID_H = 28;
function readCostmap(): Float32Array | null {
  const ptr = wasmModule._wasm_get_costmap_data();
  const total = PATH_GRID_W * PATH_GRID_H;
  if (ptr === 0 || total <= 0) return null;
  const f32 = new Float32Array(wasmModule.HEAPF32.buffer, ptr, total);
  return f32;
}

// ===== 训练模式：元素反应记录 =====

// 函数功能：扫描本帧渲染命令，把所有新触发的元素反应按当前累计时间记入日志
// 参数：commands —— 本帧所有渲染命令（敌人命令的 reaction_mask 携带本帧反应脉冲）
// 返回值：无
function collectReactions(commands: RenderCommand[]): void {
  for (const c of commands) {
    // 反应位掩码：低 8 位 + 高 8 位拼成 uint16，bit i = ReactionType#i 本帧发生
    const mask = (c.reaction_mask_lo & 0xFF) | ((c.reaction_mask_hi & 0xFF) << 8);
    if (mask === 0) continue;
    for (let i = 1; i <= 15; i++) {
      if ((mask & (1 << i)) !== 0) {
        // 仅记录有名称的反应（REACTION_NAMES 已定义 1~13）
        if (REACTION_NAMES[i]) {
          reactionLog.push({ time: trainingElapsed, reactionId: i });
        }
      }
    }
  }
}

// 函数功能：把日志中的新增条目追加到面板 DOM，更新计时器，仅在有新内容且用户停留在底部时自动跟随到底
// 参数：无
// 返回值：无
function flushReactionLogDOM(): void {
  const list = reactionLogListEl;
  if (!list) return;

  // 追加前判断用户是否停留在底部附近（用于决定是否自动跟随新内容）
  const wasAtBottom = list.scrollHeight - list.scrollTop - list.clientHeight < 40;

  // 以 DOM 现有子节点数为已渲染基准，仅追加尾部新增条目（避免每帧重建）
  let appended = 0;
  while (list.childElementCount < reactionLog.length) {
    const entry = reactionLog[list.childElementCount];
    const name = REACTION_NAMES[entry.reactionId] || '';
    const div = document.createElement('div');
    div.className = 'reaction-log-item';
    div.innerHTML = `<span class="rt-time">[${entry.time.toFixed(2)}s]</span> <span class="rt-name">${name}</span>`;
    list.appendChild(div);
    appended++;
  }

  // 超过上限：丢弃最旧的记录（数组 + DOM 同步移除头部）
  while (reactionLog.length > MAX_REACTION_LOG) {
    reactionLog.shift();
    if (list.firstElementChild) list.removeChild(list.firstElementChild);
  }

  // 更新头部计时器
  if (reactionLogTimerEl) {
    reactionLogTimerEl.textContent = trainingElapsed.toFixed(2) + 's';
  }

  // 仅当本帧有新记录追加、且用户追加前已停留在底部附近时才自动跟随；
  // 空闲帧绝不触碰 scrollTop，避免与用户滚轮上滑竞争导致“拖不上去”
  if (appended > 0 && wasAtBottom) {
    list.scrollTop = list.scrollHeight;
  }
}

// 函数功能：清空反应记录并把计时器归零（进入训练模式 / 重置场景时调用）
// 参数：无
// 返回值：无
function resetReactionLog(): void {
  reactionLog.length = 0;
  trainingElapsed = 0;
  if (reactionLogListEl) reactionLogListEl.innerHTML = '';
  if (reactionLogTimerEl) reactionLogTimerEl.textContent = '0.00s';
}

// 函数功能：显示反应记录面板
// 参数：无
// 返回值：无
function showReactionLog(): void {
  reactionLogEl?.classList.add('active');
}

// 函数功能：隐藏反应记录面板
// 参数：无
// 返回值：无
function hideReactionLog(): void {
  reactionLogEl?.classList.remove('active');
}

function gameLoop(timestamp: number): void {
  if (!running) return;
  if (currentScene !== 'training' && currentScene !== 'playing') return;

  const dt = Math.min((timestamp - lastTime) / 1000, 0.1);
  lastTime = timestamp;

  syncInput();
  wasmModule._wasm_update(dt);

  // 获取玩家血量比例（0~100）
  const playerHpRatio = wasmModule._wasm_get_player_hp_ratio() / 100;

  const commands = readRenderCommands();
  renderer.draw(
    commands, readHealthBars(), readDamageNumbers(),
    readWalls(), readHitFx(), playerHpRatio, dt,
    readBossPath(), readCostmap(),
  );

  // 训练模式：累计计时 + 采集本帧发生的元素反应并刷新记录面板
  if (currentScene === 'training') {
    trainingElapsed += dt;
    collectReactions(commands);
    flushReactionLogDOM();
  }

  // 关卡模式：检查游戏阶段
  if (currentScene === 'playing') {
    const phase = wasmModule._wasm_get_game_phase();
    if (phase === 1) {
      // LevelComplete → 弹增益选择
      running = false;
      showBuffSelect();
      return;
    } else if (phase === 2) {
      // GameOver → 失败结算
      running = false;
      showResult(false);
      return;
    } else if (phase === 3) {
      // Victory → 全部关卡完成，显示胜利结算
      running = false;
      showResult(true);
      return;
    }
  }

  requestAnimationFrame(gameLoop);
}

// ===== 场景切换 =====
function showScreen(scene: Scene): void {
  currentScene = scene;
  document.querySelectorAll('.screen').forEach(el => el.classList.remove('active'));
  if (scene === 'menu')      document.getElementById('menuScreen')?.classList.add('active');
  if (scene === 'help')      document.getElementById('helpScreen')?.classList.add('active');
  if (scene === 'training' || scene === 'playing') {
    document.getElementById('gameScreen')?.classList.add('active');
  }
}

// 进入训练模式：懒初始化 wasm，启动游戏循环
async function enterTraining(): Promise<void> {
  paused = false;
  showScreen('training');
  // 进入训练模式即开始计时 + 清空旧记录 + 显示面板
  resetReactionLog();
  showReactionLog();

  if (!wasmInited) {
    // @ts-ignore
    wasmModule = await (window as any).GameModule();
    wasmModule._wasm_init();
    loadBuffInfoFromWasm();
    renderer.setCurrentElement(ElementType.Pyro);
    wasmInited = true;
  } else {
    wasmModule._wasm_reset();
    renderer.setCurrentElement(ElementType.Pyro);
  }

  input.moveUp = input.moveDown = input.moveLeft = input.moveRight = false;
  input.mouseClick = input.mouseRightClick = false;

  running = true;
  lastTime = performance.now();
  requestAnimationFrame(gameLoop);
}

// 从 levels.json 加载关卡数据并传入 wasm
async function loadLevels(): Promise<void> {
  try {
    const resp = await fetch('levels/levels.json');
    if (!resp.ok) throw new Error('关卡文件加载失败');
    const text = await resp.text();
    const bytes = new TextEncoder().encode(text);
    const ptr = wasmModule._malloc(bytes.length + 1);
    wasmModule.HEAPU8.set(bytes, ptr);
    wasmModule.HEAPU8[ptr + bytes.length] = 0;
    wasmModule._wasm_load_levels(ptr, bytes.length);
    wasmModule._free(ptr);
  } catch (e) {
    console.error('关卡加载失败:', e);
  }
}

// 开始游戏：关卡模式
async function enterGame(): Promise<void> {
  paused = false;
  showScreen('playing');
  // 反应记录面板仅训练模式显示，关卡模式隐藏
  hideReactionLog();

  if (!wasmInited) {
    // @ts-ignore
    wasmModule = await (window as any).GameModule();
    wasmModule._wasm_init();
    loadBuffInfoFromWasm();
    wasmInited = true;
  }
  await loadLevels();  // 加载关卡 JSON
  // 重置到第 1 关
  wasmModule._wasm_start_game();
  renderer.setCurrentElement(ElementType.Pyro);

  input.moveUp = input.moveDown = input.moveLeft = input.moveRight = false;
  input.mouseClick = input.mouseRightClick = false;

  running = true;
  lastTime = performance.now();
  requestAnimationFrame(gameLoop);
}

// 退出到主菜单
function exitToMenu(): void {
  running = false;
  paused = false;
  hideReactionLog();
  showScreen('menu');
}

// 函数功能：按当前场景重置游戏（关卡模式从第1关重开，训练模式重置木桩与反应记录），供"重置"按钮与暂停面板"重新开始"共用
// 参数：无
// 返回值：无
function restartCurrentScene(): void {
  if (!wasmInited) return;
  if (currentScene === 'playing') {
    wasmModule._wasm_start_game();  // 关卡模式：重开
  } else {
    wasmModule._wasm_reset();       // 训练模式：重置
    resetReactionLog();             // 重置场景 → 重新开始计时 + 清空记录
  }
  renderer.setCurrentElement(ElementType.Pyro);
}

// 函数功能：暂停游戏：冻结模拟并弹出暂停面板（仅游戏场景且运行中生效，与其他弹层天然互斥）
// 参数：无
// 返回值：无
function pauseGame(): void {
  if (currentScene !== 'training' && currentScene !== 'playing') return;
  if (!running || paused) return;
  paused = true;
  running = false;
  document.getElementById('overlay')?.classList.add('active');
  document.getElementById('pausePanel')?.classList.add('active');
}

// 函数功能：从暂停恢复：关闭弹层并重启游戏循环，重置 lastTime 避免暂停期间累积的 dt 造成一帧跳变
// 参数：无
// 返回值：无
function resumeGame(): void {
  if (!paused) return;
  hideOverlay();
  paused = false;
  running = true;
  lastTime = performance.now();
  requestAnimationFrame(gameLoop);
}

// ===== 增益选择弹层 =====
function showBuffSelect(): void {
  // 从 wasm 读取 3 个候选增益
  const ptr = wasmModule._malloc(12);  // 3 个 int
  const n = wasmModule._wasm_get_buff_choices(ptr);
  const choices: number[] = [];
  for (let i = 0; i < n; i++) {
    choices.push(wasmModule.HEAP32[(ptr >> 2) + i]);
  }
  wasmModule._free(ptr);

  const overlay = document.getElementById('overlay')!;
  const panel = document.getElementById('buffPanel')!;
  const cards = document.getElementById('buffCards')!;
  cards.innerHTML = '';

  choices.forEach(id => {
    const info = BUFF_INFO[id] || { name: `???(#${id})`, desc: '' };
    const card = document.createElement('div');
    card.className = 'buff-card';
    card.innerHTML = `<div class="buff-name">${info.name}</div><div class="buff-desc">${info.desc}</div>`;
    card.addEventListener('click', () => {
      wasmModule._wasm_select_buff(id);
      hideOverlay();
      // 继续游戏循环
      running = true;
      lastTime = performance.now();
      requestAnimationFrame(gameLoop);
    });
    cards.appendChild(card);
  });

  overlay.classList.add('active');
  panel.classList.add('active');
}

// ===== 游戏结算弹层 =====
// 函数功能：显示失败或胜利结算面板，并填取得分、关卡与已获增益
// 参数：victory - true 为全部关卡完成的胜利结算，false 为玩家死亡的失败结算
// 返回值：无
function showResult(victory: boolean): void {
  const score = wasmModule._wasm_get_score();
  const level = wasmModule._wasm_get_level();

  // 读取已选增益
  const buffCount = wasmModule._wasm_get_active_buff_count();
  const buffNames: string[] = [];
  for (let i = 0; i < buffCount; i++) {
    const id = wasmModule._wasm_get_active_buff(i);
    if (id >= 0 && BUFF_INFO[id]) buffNames.push(BUFF_INFO[id].name);
  }

  const overlay = document.getElementById('overlay')!;
  const panel = document.getElementById('gameOverPanel')!;
  const title = document.getElementById('resultTitle')!;
  title.textContent = victory ? '游戏胜利' : '游戏结束';
  title.style.color = victory ? '#e0c080' : '#ff6666';
  document.getElementById('goLevelLabel')!.textContent = victory ? '完成关卡：' : '到达关卡：';
  document.getElementById('goScore')!.textContent = String(score);
  document.getElementById('goLevel')!.textContent = String(level);
  const buffList = document.getElementById('goBuffs')!;
  buffList.innerHTML = buffNames.length > 0
    ? buffNames.map(n => `<span class="buff-tag">${n}</span>`).join('')
    : '<span style="color:#666;">无</span>';

  overlay.classList.add('active');
  panel.classList.add('active');
}

function hideOverlay(): void {
  document.getElementById('overlay')?.classList.remove('active');
  document.querySelectorAll('.overlay-panel').forEach(p => p.classList.remove('active'));
}

async function init(): Promise<void> {
  canvas = document.getElementById('gameCanvas') as HTMLCanvasElement;
  if (!canvas) throw new Error('Canvas not found');
  canvas.width = 1000;
  canvas.height = 700;
  renderer = new Renderer(canvas);

  // 训练模式反应记录面板 DOM 引用
  reactionLogEl = document.getElementById('reactionLog');
  reactionLogListEl = document.getElementById('reactionLogList');
  reactionLogTimerEl = document.getElementById('reactionLogTimer');

  window.addEventListener('keydown', onKeyDown);
  window.addEventListener('keyup',   onKeyUp);
  canvas.addEventListener('mousemove', onMouseMove);
  canvas.addEventListener('mousedown', onMouseDown);
  window.addEventListener('mouseup',   onMouseUp);
  canvas.addEventListener('contextmenu', (e) => e.preventDefault());

  // ===== 主菜单按钮 =====
  document.getElementById('btnStart')?.addEventListener('click', () => {
    enterGame().catch(err => console.error('开始游戏失败:', err));
  });
  document.getElementById('btnTraining')?.addEventListener('click', () => {
    enterTraining().catch(err => console.error('进入训练模式失败:', err));
  });
  document.getElementById('btnHelp')?.addEventListener('click', () => {
    showScreen('help');
  });
  document.getElementById('btnEditor')?.addEventListener('click', () => {
    window.location.href = 'editor.html';
  });

  // ===== 帮助界面返回 =====
  document.getElementById('btnHelpBack')?.addEventListener('click', () => {
    showScreen('menu');
  });

  // ===== 暂停功能：Esc 键或右上角暂停按钮触发 =====
  document.getElementById('btnPause')?.addEventListener('click', () => {
    pauseGame();
  });
  document.getElementById('btnPauseResume')?.addEventListener('click', () => {
    resumeGame();
  });
  document.getElementById('btnPauseRestart')?.addEventListener('click', () => {
    restartCurrentScene();
    resumeGame();
  });
  document.getElementById('btnPauseMenu')?.addEventListener('click', () => {
    hideOverlay();
    exitToMenu();
  });

  // ===== 结算界面返回主菜单 =====
  document.getElementById('btnGameOverMenu')?.addEventListener('click', () => {
    hideOverlay();
    exitToMenu();
  });

  // 默认停留在主菜单
  showScreen('menu');
  console.log('[GenshinElementReaction] 初始化完成');
}

init().catch(err => console.error('Init failed:', err));