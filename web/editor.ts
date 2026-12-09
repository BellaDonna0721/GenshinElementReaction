// 关卡编辑器：独立页面，不加载 wasm，负责编辑并导入/导出 levels/levels.json。
// 数据格式：level_id、is_getbuff、player_spawn{x,y}、walls[{x,y,w,h}]、waves[{delay,spawns:[{preset_id,x,y}]}]；坐标均为 0~1 归一化。

const WORLD_W = 1600;
const WORLD_H = 900;

// 寻路网格参数：必须与 C++ 侧 GameConfig（PATH_CELL_SIZE / PATH_GRID_W / PATH_GRID_H / PATH_AGENT_CLEARANCE）
// 保持一致。编辑器据此复刻 build_grid 实时预览膨胀效果；网格辅助线也复用同一尺寸，与寻路格对齐。
const PATH_CELL_SIZE = 25;
const PATH_GRID_W = 64;
const PATH_GRID_H = 36;
const PATH_AGENT_CLEARANCE = 36;
const GRID_SIZE = PATH_CELL_SIZE; // 网格辅助线间距（像素）

// preset_id → 颜色（与 SpawnPreset 中 EnemyPreset.element 对应）
const PRESET_COLORS: Record<number, string> = {
  0: '#EF7938', // 火史莱姆 Pyro
  1: '#4CC2F1', // 水史莱姆 Hydro
  2: '#9FD6E0', // 冰史莱姆 Cryo
  3: '#AF8CF0', // 大型雷史莱姆 Boss Electro
  4: '#AF8CF0', // 雷史莱姆 Electro
  5: '#75D2B2', // 风史莱姆 Anemo
  6: '#FAB632', // 岩史莱姆 Geo
};
const PRESET_NAMES: Record<number, string> = {
  0: '火史莱姆',
  1: '水史莱姆',
  2: '冰史莱姆',
  3: '大型雷史莱姆',
  4: '雷史莱姆',
  5: '风史莱姆',
  6: '岩史莱姆',
};
const PRESET_RADIUS: Record<number, number> = {
  0: 20, 1: 20, 2: 22, 3: 36, 4: 20, 5: 20, 6: 20,
};

// 数据类型（与 levels.json 对齐）
interface Wall { x: number; y: number; w: number; h: number; }
interface EnemySpawn { preset_id: number; x: number; y: number; }
interface Wave { delay: number; spawns: EnemySpawn[]; }
interface Level {
  level_id: number;
  is_getbuff: boolean;
  player_spawn: { x: number; y: number };
  walls: Wall[];
  waves: Wave[];
}

// 选中目标
type Selection =
  | { kind: 'wall'; index: number }
  | { kind: 'enemy'; waveIndex: number; spawnIndex: number }
  | { kind: 'spawn' }
  | null;

type Tool = 'select' | 'wall' | 'enemy' | 'spawn' | 'delete';

// 墙体缩放手柄：4 条边（单方向拉伸）+ 4 个角（等比例缩放）
type ResizeHandle = 'n' | 's' | 'e' | 'w' | 'ne' | 'nw' | 'se' | 'sw';

// 全局状态
let levels: Level[] = [];
let currentLevelIndex = 0;
let currentTool: Tool = 'select';
let currentPreset = 0;
let activeWaveIndex = 0;
let selection: Selection = null;
let showExpand = true;  // 膨胀预览开关（顶部栏「膨胀预览」复选框）

let isDragging = false;
let dragStart: { x: number; y: number } | null = null;
let dragCurrent: { x: number; y: number } | null = null;
let dragMoved = false;

// 缩放状态
let resizeHandle: ResizeHandle | null = null;
let resizeStartWall: Wall | null = null;  // 缩放开始时墙体快照（归一化坐标）

// DOM 引用
const canvas = document.getElementById('editorCanvas') as HTMLCanvasElement;
const ctx = canvas.getContext('2d')!;
const statusBar = document.getElementById('statusBar')!;

// 函数功能：画布像素 → 归一化坐标（游戏端 Y 向下为正，无需翻转）
// 参数：px — 画布 X
// 参数：py — 画布 Y
// 返回值：{x,y} 归一化坐标
function pixelToNorm(px: number, py: number): { x: number; y: number } {
  return { x: px / WORLD_W, y: py / WORLD_H };
}
// 函数功能：归一化坐标 → 画布像素
// 参数：nx — 归一化 X
// 参数：ny — 归一化 Y
// 返回值：{x,y} 画布像素坐标
function normToPixel(nx: number, ny: number): { x: number; y: number } {
  return { x: nx * WORLD_W, y: ny * WORLD_H };
}

// 函数功能：判断点是否落在以 (cx,cy) 为中心、w×h 的矩形内
// 参数：px — 点 X
// 参数：py — 点 Y
// 参数：cx — 矩形中心 X
// 参数：cy — 矩形中心 Y
// 参数：w — 宽
// 参数：h — 高
// 返回值：命中返回 true
function pointInRect(px: number, py: number, cx: number, cy: number, w: number, h: number): boolean {
  return px >= cx - w / 2 && px <= cx + w / 2 && py >= cy - h / 2 && py <= cy + h / 2;
}
// 函数功能：判断点是否落在圆内
// 参数：px — 点 X
// 参数：py — 点 Y
// 参数：cx — 圆心 X
// 参数：cy — 圆心 Y
// 参数：r — 半径
// 返回值：命中返回 true
function pointInCircle(px: number, py: number, cx: number, cy: number, r: number): boolean {
  const dx = px - cx, dy = py - cy;
  return dx * dx + dy * dy <= r * r;
}

// 函数功能：取当前编辑的关卡
// 参数：无
// 返回值：当前关卡对象
function curLevel(): Level {
  return levels[currentLevelIndex];
}

// 函数功能：点到轴对齐矩形的最近距离平方（膨胀预览用）
// 参数：px — 点 X
// 参数：py — 点 Y
// 参数：rx — 矩形中心 X
// 参数：ry — 矩形中心 Y
// 参数：hw — 半宽
// 参数：hh — 半高
// 返回值：距离平方（像素²）
function pointRectDistSq(px: number, py: number, rx: number, ry: number, hw: number, hh: number): number {
  const cx = px < rx - hw ? rx - hw : (px > rx + hw ? rx + hw : px);
  const cy = py < ry - hh ? ry - hh : (py > ry + hh ? ry + hh : py);
  const dx = px - cx, dy = py - cy;
  return dx * dx + dy * dy;
}

// 函数功能：按 PATH_AGENT_CLEARANCE 几何膨胀，复刻 C++ PathFinder::build_grid
// 参数：walls — 墙体列表（归一化坐标）
// 返回值：blocked[y][x]，true 表示不可通行（墙+膨胀带+边界）
function buildExpandMask(walls: Wall[]): boolean[][] {
  const clearSq = PATH_AGENT_CLEARANCE * PATH_AGENT_CLEARANCE;
  const blocked: boolean[][] = [];
  for (let cy = 0; cy < PATH_GRID_H; cy++) {
    const row: boolean[] = [];
    for (let cx = 0; cx < PATH_GRID_W; cx++) {
      const wx = cx * PATH_CELL_SIZE + PATH_CELL_SIZE / 2;
      const wy = cy * PATH_CELL_SIZE + PATH_CELL_SIZE / 2;
      let blk = false;
      for (const w of walls) {
        const rx = w.x * WORLD_W, ry = w.y * WORLD_H;
        const hw = (w.w * WORLD_W) / 2, hh = (w.h * WORLD_H) / 2;
        if (pointRectDistSq(wx, wy, rx, ry, hw, hh) < clearSq) { blk = true; break; }
      }
      row.push(blk);
    }
    blocked.push(row);
  }
  // 边界一圈标记不可通行（与 C++ build_grid 一致）
  for (let cx = 0; cx < PATH_GRID_W; cx++) { blocked[0][cx] = true; blocked[PATH_GRID_H - 1][cx] = true; }
  for (let cy = 0; cy < PATH_GRID_H; cy++) { blocked[cy][0] = true; blocked[cy][PATH_GRID_W - 1] = true; }
  return blocked;
}

// 函数功能：把不可通行格标红（墙体随后覆盖自身格，红色只显现在膨胀带与边界）
// 参数：ctx — 画布上下文
// 参数：blocked — 膨胀掩码
// 返回值：无
function drawExpandMask(ctx: CanvasRenderingContext2D, blocked: boolean[][]): void {
  ctx.fillStyle = 'rgba(255, 60, 60, 0.32)';
  for (let cy = 0; cy < PATH_GRID_H; cy++) {
    for (let cx = 0; cx < PATH_GRID_W; cx++) {
      if (blocked[cy][cx]) {
        ctx.fillRect(cx * PATH_CELL_SIZE, cy * PATH_CELL_SIZE, PATH_CELL_SIZE, PATH_CELL_SIZE);
      }
    }
  }
}

// 函数功能：重绘编辑器画布（网格、膨胀预览、墙体、敌人、出生点、拖拽预览）
// 参数：无
// 返回值：无
function render(): void {
  ctx.clearRect(0, 0, WORLD_W, WORLD_H);

  // 背景
  ctx.fillStyle = '#1a1a2e';
  ctx.fillRect(0, 0, WORLD_W, WORLD_H);

  // 网格
  ctx.strokeStyle = 'rgba(255,255,255,0.06)';
  ctx.lineWidth = 1;
  for (let x = 0; x <= WORLD_W; x += GRID_SIZE) {
    ctx.beginPath();
    ctx.moveTo(x + 0.5, 0);
    ctx.lineTo(x + 0.5, WORLD_H);
    ctx.stroke();
  }
  for (let y = 0; y <= WORLD_H; y += GRID_SIZE) {
    ctx.beginPath();
    ctx.moveTo(0, y + 0.5);
    ctx.lineTo(WORLD_W, y + 0.5);
    ctx.stroke();
  }

  // 边界
  ctx.strokeStyle = 'rgba(255,255,255,0.15)';
  ctx.lineWidth = 2;
  ctx.strokeRect(1, 1, WORLD_W - 2, WORLD_H - 2);

  const lvl = curLevel();

  // 膨胀预览：把不可通行格标红（画在墙体之前，墙体会覆盖自身所占格的红色）
  if (showExpand) drawExpandMask(ctx, buildExpandMask(lvl.walls));

  // 墙体
  lvl.walls.forEach((w, i) => {
    const c = normToPixel(w.x, w.y);
    const pw = w.w * WORLD_W;
    const ph = w.h * WORLD_H;
    const isSel = selection?.kind === 'wall' && selection.index === i;
    ctx.fillStyle = isSel ? 'rgba(136,204,255,0.4)' : 'rgba(120,120,130,0.6)';
    ctx.fillRect(c.x - pw / 2, c.y - ph / 2, pw, ph);
    ctx.strokeStyle = isSel ? '#88ccff' : '#888';
    ctx.lineWidth = isSel ? 2 : 1;
    ctx.strokeRect(c.x - pw / 2, c.y - ph / 2, pw, ph);
  });

  // 选中墙时绘制 8 个缩放手柄
  if (selection?.kind === 'wall') {
    const w = lvl.walls[selection.index];
    for (const h of getWallHandles(w)) {
      ctx.fillStyle = '#fff';
      ctx.fillRect(h.x - HANDLE_HALF, h.y - HANDLE_HALF, HANDLE_HALF * 2, HANDLE_HALF * 2);
      ctx.strokeStyle = '#3366cc';
      ctx.lineWidth = 1;
      ctx.strokeRect(h.x - HANDLE_HALF, h.y - HANDLE_HALF, HANDLE_HALF * 2, HANDLE_HALF * 2);
    }
  }

  // 敌人（按波次着色外圈）
  lvl.waves.forEach((wave, wi) => {
    const active = wi === activeWaveIndex;
    wave.spawns.forEach((sp, si) => {
      const c = normToPixel(sp.x, sp.y);
      const r = PRESET_RADIUS[sp.preset_id] ?? 20;
      const isSel = selection?.kind === 'enemy' && selection.waveIndex === wi && selection.spawnIndex === si;

      // 波次外圈（非当前波次淡显）
      ctx.globalAlpha = active ? 1 : 0.45;
      ctx.beginPath();
      ctx.arc(c.x, c.y, r + 4, 0, Math.PI * 2);
      ctx.strokeStyle = isSel ? '#88ccff' : `hsl(${(wi * 60) % 360}, 50%, 55%)`;
      ctx.lineWidth = isSel ? 3 : 2;
      ctx.stroke();

      // 敌人本体
      ctx.beginPath();
      ctx.arc(c.x, c.y, r, 0, Math.PI * 2);
      ctx.fillStyle = PRESET_COLORS[sp.preset_id] ?? '#888';
      ctx.fill();
      ctx.strokeStyle = isSel ? '#fff' : 'rgba(255,255,255,0.3)';
      ctx.lineWidth = isSel ? 2 : 1;
      ctx.stroke();

      // preset 名
      ctx.fillStyle = '#fff';
      ctx.font = '10px sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(PRESET_NAMES[sp.preset_id] ?? '?', c.x, c.y - r - 10);

      ctx.globalAlpha = 1;
    });
  });

  // 玩家出生点
  const sc = normToPixel(lvl.player_spawn.x, lvl.player_spawn.y);
  const isSpawnSel = selection?.kind === 'spawn';
  drawStar(sc.x, sc.y, 16, 7, isSpawnSel ? '#88ccff' : '#ffd700');
  ctx.fillStyle = '#000';
  ctx.font = 'bold 11px sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText('P', sc.x, sc.y);

  // 画墙预览（拖拽中）
  if (currentTool === 'wall' && isDragging && dragStart && dragCurrent) {
    const x1 = Math.min(dragStart.x, dragCurrent.x);
    const y1 = Math.min(dragStart.y, dragCurrent.y);
    const w = Math.abs(dragCurrent.x - dragStart.x);
    const h = Math.abs(dragCurrent.y - dragStart.y);
    ctx.fillStyle = 'rgba(136,204,255,0.2)';
    ctx.fillRect(x1, y1, w, h);
    ctx.strokeStyle = '#88ccff';
    ctx.lineWidth = 1.5;
    ctx.strokeRect(x1, y1, w, h);
  }
}

// 函数功能：绘制五角星标记
// 参数：cx — 中心 X
// 参数：cy — 中心 Y
// 参数：outerR — 外半径
// 参数：innerR — 内半径
// 参数：color — 填充色
// 返回值：无
function drawStar(cx: number, cy: number, outerR: number, innerR: number, color: string): void {
  ctx.beginPath();
  for (let i = 0; i < 10; i++) {
    const r = i % 2 === 0 ? outerR : innerR;
    const ang = (Math.PI / 5) * i - Math.PI / 2;
    const x = cx + Math.cos(ang) * r;
    const y = cy + Math.sin(ang) * r;
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }
  ctx.closePath();
  ctx.fillStyle = color;
  ctx.fill();
  ctx.strokeStyle = '#fff';
  ctx.lineWidth = 1.5;
  ctx.stroke();
}

// 函数功能：命中检测，按敌人→墙体→出生点的优先级返回点击目标
// 参数：px — 画布 X
// 参数：py — 画布 Y
// 返回值：命中的选中目标，未命中为 null
function hitTest(px: number, py: number): Selection {
  const lvl = curLevel();
  // 优先检测敌人（小目标放前面）
  for (let wi = lvl.waves.length - 1; wi >= 0; wi--) {
    const wave = lvl.waves[wi];
    for (let si = wave.spawns.length - 1; si >= 0; si--) {
      const sp = wave.spawns[si];
      const c = normToPixel(sp.x, sp.y);
      const r = PRESET_RADIUS[sp.preset_id] ?? 20;
      if (pointInCircle(px, py, c.x, c.y, r + 6)) {
        return { kind: 'enemy', waveIndex: wi, spawnIndex: si };
      }
    }
  }
  // 墙体
  for (let i = lvl.walls.length - 1; i >= 0; i--) {
    const w = lvl.walls[i];
    const c = normToPixel(w.x, w.y);
    if (pointInRect(px, py, c.x, c.y, w.w * WORLD_W, w.h * WORLD_H)) {
      return { kind: 'wall', index: i };
    }
  }
  // 出生点
  const sc = normToPixel(lvl.player_spawn.x, lvl.player_spawn.y);
  if (pointInCircle(px, py, sc.x, sc.y, 20)) {
    return { kind: 'spawn' };
  }
  return null;
}

// 墙体缩放手柄
const HANDLE_HALF = 5;  // 手柄正方形的半边长（像素），同时也是命中半径

// 函数功能：计算墙体 8 个缩放手柄的画布像素坐标
// 参数：w — 墙体（归一化坐标）
// 返回值：8 个手柄的标识与坐标
function getWallHandles(w: Wall): { handle: ResizeHandle; x: number; y: number }[] {
  const c = normToPixel(w.x, w.y);
  const hw = (w.w * WORLD_W) / 2;
  const hh = (w.h * WORLD_H) / 2;
  return [
    { handle: 'nw', x: c.x - hw, y: c.y - hh },
    { handle: 'n',  x: c.x,      y: c.y - hh },
    { handle: 'ne', x: c.x + hw, y: c.y - hh },
    { handle: 'e',  x: c.x + hw, y: c.y      },
    { handle: 'se', x: c.x + hw, y: c.y + hh },
    { handle: 's',  x: c.x,      y: c.y + hh },
    { handle: 'sw', x: c.x - hw, y: c.y + hh },
    { handle: 'w',  x: c.x - hw, y: c.y      },
  ];
}

// 函数功能：判断鼠标是否落在某个缩放手柄上（仅在选中墙时有效）
// 参数：px — 画布 X
// 参数：py — 画布 Y
// 返回值：命中的手柄标识，未命中为 null
function hitTestHandle(px: number, py: number): ResizeHandle | null {
  if (selection?.kind !== 'wall') return null;
  const w = curLevel().walls[selection.index];
  for (const h of getWallHandles(w)) {
    if (Math.abs(px - h.x) <= HANDLE_HALF && Math.abs(py - h.y) <= HANDLE_HALF) {
      return h.handle;
    }
  }
  return null;
}

// 手柄对应的鼠标光标样式
const HANDLE_CURSOR: Record<ResizeHandle, string> = {
  n:  'ns-resize',   s:  'ns-resize',
  e:  'ew-resize',   w:  'ew-resize',
  ne: 'nesw-resize', sw: 'nesw-resize',
  nw: 'nwse-resize', se: 'nwse-resize',
};

// 函数功能：把鼠标事件坐标换算为画布像素坐标
// 参数：e — 鼠标事件
// 返回值：{x,y} 画布像素坐标
function getCanvasPos(e: MouseEvent): { x: number; y: number } {
  const rect = canvas.getBoundingClientRect();
  return {
    x: (e.clientX - rect.left) * (canvas.width / rect.width),
    y: (e.clientY - rect.top) * (canvas.height / rect.height),
  };
}

// 函数功能：画布按下：按当前工具处理选择/删除/放敌人/放出生点，或进入拖拽
// 参数：e — 鼠标事件
// 返回值：无
canvas.addEventListener('mousedown', (e) => {
  if (e.button !== 0) return; // 仅左键
  const pos = getCanvasPos(e);
  dragStart = pos;
  dragCurrent = pos;
  dragMoved = false;
  isDragging = true;

  if (currentTool === 'select') {
    // 优先检测缩放手柄（仅当已选中墙时）
    const handle = hitTestHandle(pos.x, pos.y);
    if (handle) {
      resizeHandle = handle;
      resizeStartWall = { ...curLevel().walls[selection.index] };
      render();
      return;
    }
    selection = hitTest(pos.x, pos.y);
    updateSelProps();
    render();
  } else if (currentTool === 'delete') {
    const hit = hitTest(pos.x, pos.y);
    if (hit) deleteSelection(hit);
  } else if (currentTool === 'enemy') {
    placeEnemy(pos.x, pos.y);
  } else if (currentTool === 'spawn') {
    const n = pixelToNorm(pos.x, pos.y);
    curLevel().player_spawn = { x: round4(n.x), y: round4(n.y) };
    selection = { kind: 'spawn' };
    updateSelProps();
    render();
  }
  // wall 工具在 mousemove/mouseup 处理
});

// 函数功能：画布移动：优先处理缩放拖拽，否则更新光标或拖动选中目标
// 参数：e — 鼠标事件
// 返回值：无
canvas.addEventListener('mousemove', (e) => {
  const pos = getCanvasPos(e);

  // 缩放拖拽（优先于普通拖拽）
  if (resizeHandle && resizeStartWall) {
    resizeWall(pos.x, pos.y);
    return;
  }

  // 非拖拽状态：更新鼠标光标（select 模式下悬停手柄时显示对应方向光标）
  if (!isDragging) {
    if (currentTool === 'select') {
      const handle = hitTestHandle(pos.x, pos.y);
      canvas.style.cursor = handle ? HANDLE_CURSOR[handle] : 'default';
    } else {
      canvas.style.cursor = 'default';
    }
    return;
  }

  dragCurrent = pos;
  if (Math.abs(pos.x - dragStart!.x) > 3 || Math.abs(pos.y - dragStart!.y) > 3) {
    dragMoved = true;
  }

  if (currentTool === 'select' && selection && dragMoved) {
    moveSelection(pos.x, pos.y);
  }
  if (currentTool === 'wall') render();
});

// 函数功能：画布抬起：结束缩放拖拽，或在画墙模式下完成创建
// 参数：e — 鼠标事件
// 返回值：无
canvas.addEventListener('mouseup', (e) => {
  if (!isDragging) return;
  const pos = getCanvasPos(e);

  // 结束缩放
  if (resizeHandle) {
    resizeHandle = null;
    resizeStartWall = null;
    isDragging = false;
    dragStart = null;
    dragCurrent = null;
    dragMoved = false;
    render();
    return;
  }

  if (currentTool === 'wall' && dragMoved && dragStart) {
    createWall(dragStart.x, dragStart.y, pos.x, pos.y);
  }

  isDragging = false;
  dragStart = null;
  dragCurrent = null;
  dragMoved = false;
  render();
});

// 函数功能：右键菜单：屏蔽默认菜单并删除命中的元素
// 参数：e — 鼠标事件
// 返回值：无
canvas.addEventListener('contextmenu', (e) => {
  e.preventDefault();
  // 右键删除
  const pos = getCanvasPos(e);
  const hit = hitTest(pos.x, pos.y);
  if (hit) {
    deleteSelection(hit);
  }
});

// 函数功能：在当前波次的点击位置放置敌人（无波次时先建一波）
// 参数：px — 画布 X
// 参数：py — 画布 Y
// 返回值：无
function placeEnemy(px: number, py: number): void {
  const lvl = curLevel();
  if (lvl.waves.length === 0) {
    lvl.waves.push({ delay: 1.0, spawns: [] });
    activeWaveIndex = 0;
    refreshWaveList();
  }
  const n = pixelToNorm(px, py);
  const sp: EnemySpawn = {
    preset_id: currentPreset,
    x: round4(n.x),
    y: round4(n.y),
  };
  lvl.waves[activeWaveIndex].spawns.push(sp);
  selection = { kind: 'enemy', waveIndex: activeWaveIndex, spawnIndex: lvl.waves[activeWaveIndex].spawns.length - 1 };
  updateSelProps();
  render();
}

// 函数功能：由拖拽起止点创建墙体（过小则忽略）
// 参数：x1 — 起点 X
// 参数：y1 — 起点 Y
// 参数：x2 — 终点 X
// 参数：y2 — 终点 Y
// 返回值：无
function createWall(x1: number, y1: number, x2: number, y2: number): void {
  const cx = (x1 + x2) / 2;
  const cy = (y1 + y2) / 2;
  const w = Math.abs(x2 - x1);
  const h = Math.abs(y2 - y1);
  if (w < 5 || h < 5) return; // 忽略过小的墙
  const n = pixelToNorm(cx, cy);
  const wall: Wall = {
    x: round4(n.x),
    y: round4(n.y),
    w: round4(w / WORLD_W),
    h: round4(h / WORLD_H),
  };
  curLevel().walls.push(wall);
  selection = { kind: 'wall', index: curLevel().walls.length - 1 };
  updateSelProps();
  render();
}

// 函数功能：把选中的墙/敌人/出生点移动到指定画布位置
// 参数：px — 画布 X
// 参数：py — 画布 Y
// 返回值：无
function moveSelection(px: number, py: number): void {
  const lvl = curLevel();
  const n = pixelToNorm(px, py);
  if (selection?.kind === 'wall') {
    lvl.walls[selection.index].x = round4(n.x);
    lvl.walls[selection.index].y = round4(n.y);
  } else if (selection?.kind === 'enemy') {
    lvl.waves[selection.waveIndex].spawns[selection.spawnIndex].x = round4(n.x);
    lvl.waves[selection.waveIndex].spawns[selection.spawnIndex].y = round4(n.y);
  } else if (selection?.kind === 'spawn') {
    lvl.player_spawn = { x: round4(n.x), y: round4(n.y) };
  }
  updateSelProps();
  render();
}

// 函数功能：按手柄方向缩放墙体（边手柄单向拉伸，角手柄等比缩放）
// 参数：mx — 鼠标画布 X
// 参数：my — 鼠标画布 Y
// 返回值：无
function resizeWall(mx: number, my: number): void {
  if (!resizeHandle || !resizeStartWall) return;
  const MIN_SIZE = 6;  // 最小边长（像素），防止缩成负值

  // 基于原始墙体快照计算四条边的画布像素坐标
  const w = resizeStartWall;
  const c = normToPixel(w.x, w.y);
  const hw = (w.w * WORLD_W) / 2;
  const hh = (w.h * WORLD_H) / 2;
  let L = c.x - hw, R = c.x + hw, T = c.y - hh, B = c.y + hh;

  const h = resizeHandle;

  if (h === 'n' || h === 's') {
    // 上下边：只改 y，对边固定
    if (h === 'n') T = Math.min(my, B - MIN_SIZE);
    else           B = Math.max(my, T + MIN_SIZE);
  } else if (h === 'e' || h === 'w') {
    // 左右边：只改 x，对边固定
    if (h === 'e') R = Math.max(mx, L + MIN_SIZE);
    else           L = Math.min(mx, R - MIN_SIZE);
  } else {
    // 四个角：等比例缩放，对角固定
    let fixedX: number, fixedY: number;
    if (h === 'nw')      { fixedX = R; fixedY = B; }
    else if (h === 'ne') { fixedX = L; fixedY = B; }
    else if (h === 'sw') { fixedX = R; fixedY = T; }
    else                 { fixedX = L; fixedY = T; }  // 'se'

    const origW = R - L;
    const origH = B - T;
    const desiredW = Math.abs(mx - fixedX);
    const desiredH = Math.abs(my - fixedY);
    // 取两个方向缩放比例的较小值，保证等比且不超出鼠标范围
    let scale = Math.min(desiredW / origW, desiredH / origH);
    const minScale = MIN_SIZE / Math.min(origW, origH);
    scale = Math.max(scale, minScale);

    const newW = origW * scale;
    const newH = origH * scale;

    if (h === 'nw')      { L = fixedX - newW; T = fixedY - newH; R = fixedX; B = fixedY; }
    else if (h === 'ne') { R = fixedX + newW; T = fixedY - newH; L = fixedX; B = fixedY; }
    else if (h === 'sw') { L = fixedX - newW; B = fixedY + newH; R = fixedX; T = fixedY; }
    else                 { R = fixedX + newW; B = fixedY + newH; L = fixedX; T = fixedY; }
  }

  // 转回中心 + 尺寸（归一化）
  const newCx = (L + R) / 2;
  const newCy = (T + B) / 2;
  const newW = R - L;
  const newH = B - T;
  const n = pixelToNorm(newCx, newCy);

  const target = curLevel().walls[(selection as { kind: 'wall'; index: number }).index];
  target.x = round4(n.x);
  target.y = round4(n.y);
  target.w = round4(newW / WORLD_W);
  target.h = round4(newH / WORLD_H);
  updateSelProps();
  render();
}

// 函数功能：删除选中的墙/敌人；出生点不可删除，重置为默认位置
// 参数：sel — 要删除的选中目标
// 返回值：无
function deleteSelection(sel: Selection): void {
  if (!sel) return;
  const lvl = curLevel();
  if (sel.kind === 'wall') {
    lvl.walls.splice(sel.index, 1);
  } else if (sel.kind === 'enemy') {
    lvl.waves[sel.waveIndex].spawns.splice(sel.spawnIndex, 1);
  } else if (sel.kind === 'spawn') {
    // 出生点不能真正删除，重置到默认
    lvl.player_spawn = { x: 0.15, y: 0.5 };
  }
  if (selection === sel) selection = null;
  updateSelProps();
  render();
}

// 函数功能：把数值四舍五入到 4 位小数（归一化坐标取整）
// 参数：v — 原始数值
// 返回值：保留 4 位小数的数值
function round4(v: number): number {
  return Math.round(v * 10000) / 10000;
}

// 函数功能：重绘右侧属性面板并绑定字段修改事件
// 参数：无
// 返回值：无
function updateSelProps(): void {
  const div = document.getElementById('selProps')!;
  if (!selection) {
    div.innerHTML = '<div class="hint">未选中任何元素<br>点击画布中的墙/敌人/出生点进行编辑</div>';
    return;
  }
  const lvl = curLevel();
  let html = '';

  if (selection.kind === 'wall') {
    const w = lvl.walls[selection.index];
    html = `
      <div class="prop-row"><label>x（中心）</label><input type="number" step="0.01" min="0" max="1" data-field="x" value="${w.x}"></div>
      <div class="prop-row"><label>y（中心）</label><input type="number" step="0.01" min="0" max="1" data-field="y" value="${w.y}"></div>
      <div class="prop-row"><label>宽 w</label><input type="number" step="0.01" min="0" max="1" data-field="w" value="${w.w}"></div>
      <div class="prop-row"><label>高 h</label><input type="number" step="0.01" min="0" max="1" data-field="h" value="${w.h}"></div>
      <button class="btn btn-danger btn-sm" id="btnDelSel" style="margin-top:8px;">删除此墙</button>
    `;
  } else if (selection.kind === 'enemy') {
    const sp = lvl.waves[selection.waveIndex].spawns[selection.spawnIndex];
    html = `
      <div class="prop-row"><label>preset_id</label>
        <select data-field="preset_id">
          <option value="0" ${sp.preset_id === 0 ? 'selected' : ''}>火史莱姆</option>
          <option value="1" ${sp.preset_id === 1 ? 'selected' : ''}>水史莱姆</option>
          <option value="2" ${sp.preset_id === 2 ? 'selected' : ''}>冰史莱姆</option>
          <option value="4" ${sp.preset_id === 4 ? 'selected' : ''}>雷史莱姆</option>
          <option value="5" ${sp.preset_id === 5 ? 'selected' : ''}>风史莱姆</option>
          <option value="6" ${sp.preset_id === 6 ? 'selected' : ''}>岩史莱姆</option>
          <option value="3" ${sp.preset_id === 3 ? 'selected' : ''}>大型雷史莱姆</option>
        </select>
      </div>
      <div class="prop-row"><label>x</label><input type="number" step="0.01" min="0" max="1" data-field="x" value="${sp.x}"></div>
      <div class="prop-row"><label>y</label><input type="number" step="0.01" min="0" max="1" data-field="y" value="${sp.y}"></div>
      <div class="hint" style="margin-top:6px;">所属波次：第 ${selection.waveIndex + 1} 波</div>
      <button class="btn btn-danger btn-sm" id="btnDelSel" style="margin-top:8px;">删除此敌人</button>
    `;
  } else if (selection.kind === 'spawn') {
    const ps = lvl.player_spawn;
    html = `
      <div class="prop-row"><label>x</label><input type="number" step="0.01" min="0" max="1" data-field="x" value="${ps.x}"></div>
      <div class="prop-row"><label>y</label><input type="number" step="0.01" min="0" max="1" data-field="y" value="${ps.y}"></div>
      <div class="hint" style="margin-top:6px;">每关唯一，重置将回到 (0.15, 0.5)</div>
      <button class="btn btn-danger btn-sm" id="btnDelSel" style="margin-top:8px;">重置出生点</button>
    `;
  }

  div.innerHTML = html;

  // 绑定字段修改
  div.querySelectorAll<HTMLInputElement | HTMLSelectElement>('[data-field]').forEach(inp => {
    inp.addEventListener('input', () => {
      if (selection!.kind === 'wall') {
        const w = lvl.walls[(selection as any).index];
        const f = inp.dataset.field!;
        (w as any)[f] = parseFloat(inp.value) || 0;
      } else if (selection!.kind === 'enemy') {
        const sp = lvl.waves[(selection as any).waveIndex].spawns[(selection as any).spawnIndex];
        const f = inp.dataset.field!;
        (sp as any)[f] = f === 'preset_id' ? parseInt(inp.value, 10) : parseFloat(inp.value) || 0;
      } else if (selection!.kind === 'spawn') {
        const f = inp.dataset.field!;
        (lvl.player_spawn as any)[f] = parseFloat(inp.value) || 0;
      }
      render();
    });
  });

  const delBtn = document.getElementById('btnDelSel');
  if (delBtn) delBtn.addEventListener('click', () => deleteSelection(selection));
}

// 函数功能：重建波次列表及 delay 输入、删除按钮的交互
// 参数：无
// 返回值：无
function refreshWaveList(): void {
  const list = document.getElementById('waveList')!;
  const lvl = curLevel();
  list.innerHTML = '';
  lvl.waves.forEach((w, i) => {
    const item = document.createElement('div');
    item.className = 'wave-item' + (i === activeWaveIndex ? ' active' : '');
    item.innerHTML = `
      <span class="wave-name">第 ${i + 1} 波（${w.spawns.length} 怪）</span>
      <input type="number" step="0.1" min="0" value="${w.delay}" style="width:50px;background:#141428;color:#ddd;border:1px solid #444;border-radius:3px;padding:2px 4px;font-size:11px;" data-wave-delay="${i}">
      <span class="wave-del" data-wave-del="${i}">✕</span>
    `;
    item.addEventListener('click', (e) => {
      if ((e.target as HTMLElement).dataset.waveDel !== undefined) return;
      if ((e.target as HTMLElement).dataset.waveDelay !== undefined) return;
      activeWaveIndex = i;
      refreshWaveList();
      render();
    });
    list.appendChild(item);
  });

  // delay 输入
  list.querySelectorAll<HTMLInputElement>('[data-wave-delay]').forEach(inp => {
    inp.addEventListener('input', () => {
      const idx = parseInt(inp.dataset.waveDelay!, 10);
      lvl.waves[idx].delay = parseFloat(inp.value) || 0;
    });
  });
  // 删除波次
  list.querySelectorAll('[data-wave-del]').forEach(el => {
    el.addEventListener('click', (e) => {
      e.stopPropagation();
      const idx = parseInt((el as HTMLElement).dataset.waveDel!, 10);
      lvl.waves.splice(idx, 1);
      if (activeWaveIndex >= lvl.waves.length) activeWaveIndex = Math.max(0, lvl.waves.length - 1);
      refreshWaveList();
      render();
    });
  });
}

// 函数功能：重建关卡下拉列表并选中当前关卡
// 参数：无
// 返回值：无
function refreshLevelSelect(): void {
  const sel = document.getElementById('levelSelect') as HTMLSelectElement;
  sel.innerHTML = '';
  levels.forEach((l, i) => {
    const opt = document.createElement('option');
    opt.value = String(i);
    opt.textContent = `第 ${l.level_id} 关${l.is_getbuff ? '（通关获得增益）' : ''}`;
    sel.appendChild(opt);
  });
  sel.value = String(currentLevelIndex);
}

// 函数功能：切换当前编辑关卡并刷新全部面板
// 参数：idx — 目标关卡下标
// 返回值：无
function switchLevel(idx: number): void {
  currentLevelIndex = idx;
  activeWaveIndex = 0;
  selection = null;
  refreshLevelSelect();
  refreshWaveList();
  updateLevelProps();
  updateSelProps();
  render();
}

// 函数功能：把关卡级属性（level_id、is_getbuff）同步到输入控件
// 参数：无
// 返回值：无
function updateLevelProps(): void {
  const lvl = curLevel();
  (document.getElementById('propLevelId') as HTMLInputElement).value = String(lvl.level_id);
  (document.getElementById('propIsGetbuff') as HTMLInputElement).checked = lvl.is_getbuff;
}

// 函数功能：把 levels 序列化为 levels.json 并触发下载
// 参数：无
// 返回值：无
function exportJSON(): void {
  const text = JSON.stringify(levels, null, 2);
  const blob = new Blob([text], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = 'levels.json';
  document.body.appendChild(a);
  a.click();
  document.body.removeChild(a);
  URL.revokeObjectURL(url);
  setStatus('已导出 levels.json，请覆盖到 web/levels/ 目录后刷新游戏');
}

// 函数功能：解析 JSON 文本并替换关卡数据，字段缺失时填默认值
// 参数：text — levels.json 文本
// 返回值：无
function importJSON(text: string): void {
  try {
    const data = JSON.parse(text);
    if (!Array.isArray(data)) throw new Error('根节点必须是数组');
    if (data.length === 0) throw new Error('根节点必须是非空数组');
    // 先构建到临时变量，全部校验通过后再整体替换，避免导入失败时破坏旧关卡数据
    const next: Level[] = data.map((l: any) => ({
      level_id: l.level_id ?? 1,
      is_getbuff: !!l.is_getbuff,
      player_spawn: { x: l.player_spawn?.x ?? 0.15, y: l.player_spawn?.y ?? 0.5 },
      walls: (l.walls ?? []).map((w: any) => ({
        x: w.x ?? 0, y: w.y ?? 0, w: w.w ?? 0, h: w.h ?? 0,
      })),
      waves: (l.waves ?? []).map((wv: any) => ({
        delay: wv.delay ?? 0,
        spawns: (wv.spawns ?? []).map((s: any) => ({
          preset_id: s.preset_id ?? 0,
          x: s.x ?? 0, y: s.y ?? 0,
        })),
      })),
    }));
    levels = next;  // 校验通过后整体原子替换
    currentLevelIndex = 0;
    activeWaveIndex = 0;
    selection = null;
    refreshLevelSelect();
    refreshWaveList();
    updateLevelProps();
    updateSelProps();
    render();
    setStatus(`导入成功，共 ${levels.length} 关`);
  } catch (e) {
    alert('JSON 解析失败：' + (e as Error).message);
  }
}

// 函数功能：切换当前工具、刷新按钮高亮并显示对应操作提示
// 参数：t — 目标工具
// 返回值：无
function setTool(t: Tool): void {
  currentTool = t;
  document.querySelectorAll('.tool-btn').forEach(b => {
    b.classList.toggle('active', (b as HTMLElement).dataset.tool === t);
  });
  const hints: Record<Tool, string> = {
    select: '选择模式：点击选中元素，拖动移动；Delete/右键删除',
    wall: '画墙模式：按住鼠标拖出矩形，松开创建',
    enemy: `放敌人模式：当前预设=${PRESET_NAMES[currentPreset]}，点击放置到第 ${activeWaveIndex + 1} 波`,
    spawn: '出生点模式：点击放置玩家出生点（每关唯一）',
    delete: '删除模式：点击元素直接删除',
  };
  setStatus(hints[t]);
}

// 函数功能：在底部状态栏显示提示文本
// 参数：s — 提示文本
// 返回值：无
function setStatus(s: string): void {
  statusBar.textContent = s;
}

// 函数功能：绑定工具/关卡/波次/导入导出与快捷键事件，并加载 levels.json
// 参数：无
// 返回值：无
async function init(): Promise<void> {
  // 绑定工具按钮
  document.querySelectorAll('.tool-btn').forEach(b => {
    b.addEventListener('click', () => setTool((b as HTMLElement).dataset.tool as Tool));
  });

  // 敌人预设切换
  (document.getElementById('presetSelect') as HTMLSelectElement).addEventListener('change', (e) => {
    currentPreset = parseInt((e.target as HTMLSelectElement).value, 10);
    if (currentTool === 'enemy') setTool('enemy');
  });

  // 膨胀预览开关
  (document.getElementById('chkExpand') as HTMLInputElement).addEventListener('change', (e) => {
    showExpand = (e.target as HTMLInputElement).checked;
    render();
  });

  // 关卡选择
  (document.getElementById('levelSelect') as HTMLSelectElement).addEventListener('change', (e) => {
    switchLevel(parseInt((e.target as HTMLSelectElement).value, 10));
  });

  // 关卡属性
  (document.getElementById('propLevelId') as HTMLInputElement).addEventListener('input', (e) => {
    curLevel().level_id = parseInt((e.target as HTMLInputElement).value, 10) || 1;
    refreshLevelSelect();
  });
  (document.getElementById('propIsGetbuff') as HTMLInputElement).addEventListener('change', (e) => {
    curLevel().is_getbuff = (e.target as HTMLInputElement).checked;
    refreshLevelSelect();
  });

  // 波次
  document.getElementById('btnAddWave')!.addEventListener('click', () => {
    curLevel().waves.push({ delay: 1.0, spawns: [] });
    activeWaveIndex = curLevel().waves.length - 1;
    refreshWaveList();
    render();
  });

  // 新建/删除关卡
  document.getElementById('btnAddLevel')!.addEventListener('click', () => {
    const newId = levels.length > 0 ? Math.max(...levels.map(l => l.level_id)) + 1 : 1;
    levels.push({
      level_id: newId,
      is_getbuff: false,
      player_spawn: { x: 0.15, y: 0.5 },
      walls: [],
      waves: [{ delay: 1.0, spawns: [] }],
    });
    currentLevelIndex = levels.length - 1;
    activeWaveIndex = 0;
    selection = null;
    refreshLevelSelect();
    refreshWaveList();
    updateLevelProps();
    updateSelProps();
    render();
  });
  document.getElementById('btnDelLevel')!.addEventListener('click', () => {
    if (levels.length <= 1) { alert('至少保留一个关卡'); return; }
    if (!confirm(`确定删除第 ${curLevel().level_id} 关？`)) return;
    levels.splice(currentLevelIndex, 1);
    currentLevelIndex = Math.min(currentLevelIndex, levels.length - 1);
    activeWaveIndex = 0;
    selection = null;
    refreshLevelSelect();
    refreshWaveList();
    updateLevelProps();
    updateSelProps();
    render();
  });

  // 导入/导出
  document.getElementById('btnExport')!.addEventListener('click', exportJSON);
  document.getElementById('btnImport')!.addEventListener('click', () => {
    (document.getElementById('fileInput') as HTMLInputElement).click();
  });
  (document.getElementById('fileInput') as HTMLInputElement).addEventListener('change', (e) => {
    const file = (e.target as HTMLInputElement).files?.[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = () => importJSON(reader.result as string);
    reader.readAsText(file);
  });

  // 键盘快捷键
  window.addEventListener('keydown', (e) => {
    // 输入框聚焦时不处理
    const tag = (e.target as HTMLElement).tagName;
    if (tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA') return;
    switch (e.key.toLowerCase()) {
      case 'v': setTool('select'); break;
      case 'w': setTool('wall'); break;
      case 'e': setTool('enemy'); break;
      case 'p': setTool('spawn'); break;
      case 'd': setTool('delete'); break;
      case 'delete':
      case 'backspace':
        if (selection) deleteSelection(selection);
        break;
    }
  });

  // 加载现有 levels.json
  try {
    const resp = await fetch('levels/levels.json');
    if (resp.ok) {
      const text = await resp.text();
      importJSON(text);
      setStatus('已加载 levels.json');
      return;
    }
  } catch { /* 忽略，使用默认关卡 */ }

  // 默认关卡
  levels = [{
    level_id: 1,
    is_getbuff: false,
    player_spawn: { x: 0.15, y: 0.5 },
    walls: [],
    waves: [{ delay: 1.0, spawns: [] }],
  }];
  currentLevelIndex = 0;
  activeWaveIndex = 0;
  refreshLevelSelect();
  refreshWaveList();
  updateLevelProps();
  updateSelProps();
  render();
  setStatus('未找到 levels.json，已创建空白关卡');
}

init().catch(e => console.error('编辑器初始化失败:', e));
