// 渲染器：消费 C++ 导出的渲染命令与特效通道，逐帧绘制实体、血条、飘字及调试层。
// 只维护客户端动画缓存（渐隐/上浮/拖尾），游戏状态与数据以 C++ 为准。
import {
  RenderCommand, EntityType, ElementType,
  ELEMENT_COLORS, ELEMENT_NAMES, REACTION_NAMES, REACTION_MAX_ID, unpackGauge,
  HealthBarInfo, DamageNumber, WallRenderInfo, HitFx,
} from './types.js';

// 寻路网格参数：必须与 C++ 侧 GameConfig 的 PATH_CELL_SIZE / PATH_GRID_W / PATH_GRID_H 保持一致，
// 网格白线、寻路热力图、后端 A* 三者共用同一套格子，便于观察对齐。
const PATH_CELL_SIZE = 25;
const PATH_GRID_W = 64;
const PATH_GRID_H = 36;

// ReactionType::ElectroCharged 的整数值（与 C++ 枚举一致），用于触发感电闪电特效
const REACTION_ELECTRO_CHARGED = 6;

// 像素史莱姆本体在帧内的竖直中心（帧内坐标，用于把身体对齐到实体中心）
const SLIME_BODY_CENTER_Y = 58;
// 冰冻定格的帧号（0 = 落地静立姿势，可改成其他落地帧调整冻结观感）
const SLIME_FROZEN_FRAME = 0;

// 玩家行走精灵图参数（4 方向 × 3 帧，单元格 48×48；行序 下/左/右/上）
const PLAYER_WALK_CELL = 48;
const PLAYER_WALK_FRAMES = 3;
const PLAYER_WALK_FPS = 8;
const PLAYER_WALK_IDLE_FRAME = 1;  // 三帧中的中间帧作为站立姿势
// 绘制尺寸：只放大视觉，不影响 C++ 侧的碰撞半径；72 = 48×1.5，整数倍（48/96）像素最锐利
const PLAYER_WALK_DRAW_SIZE = 72;
// 元素 → 像素史莱姆染色滤镜：原图基色为绿色（hue≈130），按目标色相旋转并微调饱和/亮度
const SLIME_TINT_FILTER: Record<number, string> = {
  [ElementType.Pyro]:    'hue-rotate(-105deg) saturate(1.35) brightness(1.05)',  // 火：橙红
  [ElementType.Hydro]:   'hue-rotate(70deg) saturate(1.2)',                      // 水：青蓝
  [ElementType.Electro]: 'hue-rotate(145deg) saturate(1.15) brightness(1.05)',   // 雷：紫
  [ElementType.Cryo]:    'hue-rotate(60deg) saturate(0.6) brightness(1.25)',     // 冰：淡蓝（降饱和提亮）
  [ElementType.Anemo]:   'hue-rotate(30deg) saturate(0.85) brightness(1.1)',     // 风：青绿
  [ElementType.Geo]:     'hue-rotate(-85deg) saturate(0.95)',                    // 岩：金黄
};

// 函数功能：取像素史莱姆的元素染色滤镜
// 参数：elementType — 敌人本体元素类型
// 返回值：Canvas 2D filter 字符串，未知元素返回 'none'
function slimeTintFilter(elementType: number): string {
  return SLIME_TINT_FILTER[elementType] ?? 'none';
}
// ReactionType::Frozen 的整数值（与 C++ 枚举一致），用于触发冻结霜爆特效
const REACTION_FROZEN = 7;

// pixelfx 精灵特效的原始主色偏黄橙，以该色相为基准向元素色相旋转
const FX_BASE_HUE = 35;

// 单个元素的特效色调参数
interface FxTint {
  // 目标色相角（0~360°）：决定特效呈现什么颜色
  // 参考：0=红、52=金黄、150=青绿、185=冰青、222=蓝、275=紫
  hue: number;
  // 饱和度倍率（1=原样）：越大颜色越纯越浓艳，越小越灰白，接近 1 以下会失去元素辨识度
  saturate: number;
  // 亮度倍率（1=原样）：越大越亮越泛白（冰晶感），越小越暗越厚重（深色元素）
  brightness: number;
}

// 逐元素特效色调：实际滤镜角度 = hue - FX_BASE_HUE（原始精灵偏黄橙）
// 火/岩靠色相 + 亮度差区分；水/冰靠色相 + 饱和度/亮度差区分
const FX_TINTS: Record<number, FxTint> = {
  [ElementType.Pyro]:    { hue: 0,   saturate: 1.55, brightness: 0.95 },  // 火：纯红 + 高饱和 + 略压暗
  [ElementType.Geo]:     { hue: 52,  saturate: 1.45, brightness: 1.10 },  // 岩：金黄 + 提亮，与火拉开明度差
  [ElementType.Hydro]:   { hue: 222, saturate: 1.60, brightness: 0.90 },  // 水：深蓝 + 最高饱和 + 压暗
  [ElementType.Cryo]:    { hue: 195, saturate: 0.45, brightness: 1.55 },  // 冰：接近白色 + 极低饱和 + 大幅提亮，只留一点冰蓝
  [ElementType.Anemo]:   { hue: 150, saturate: 1.35, brightness: 1.08 },  // 风：青绿 + 略提亮，和冰的蓝色分开
  [ElementType.Electro]: { hue: 275, saturate: 1.50, brightness: 1.00 },  // 雷：紫
};

// 未知元素时的兜底色调
const FX_DEFAULT_TINT: FxTint = { hue: FX_BASE_HUE, saturate: 1.20, brightness: 1.00 };

// pixelfx 精灵特效元数据（来自 assets/fx/*.json 的 meta.pixelfx）
interface FxSheetMeta {
  frameW: number;
  frameH: number;
  frames: number;
  columns: number;
  pivotX: number;
  pivotY: number;
  fps: number;
}

// pixelfx 精灵图资源：图片 + 帧元数据（JSON 未返回前 meta 为 null）
interface FxSheet {
  img: HTMLImageElement;
  loaded: boolean;
  meta: FxSheetMeta | null;
}

// 单条精灵特效实例：记录锚点/朝向/缩放/色调滤镜/起播帧/已播放时长/归属实体
interface SpriteFx {
  sheet: FxSheet;
  x: number;
  y: number;
  angle: number;
  scale: number;
  filter: string;
  t: number;
  startFrame: number;
  endFrame: number;
  ownerId: number;   // 归属实体 ID（0=独立特效，随场景保留；非 0=附着特效，实体消失即停止）
}

// Canvas 渲染器：持有 2D 上下文与各动画缓存，按层顺序绘制一帧
export class Renderer {
  private ctx: CanvasRenderingContext2D;
  private width: number;
  private height: number;

  // 反应飘字全局缓存（客户端管理渐隐 + 上浮动画）
  // 每项 { x, y, radius, type, t, slot }：记录飘字生成时的位置，独立于敌人移动
  // slot = 同一目标同一帧内的第几条反应（同帧多反应时按 slot 向上错开，避免文字重叠）
  private reactionTexts: Array<{ x: number; y: number; radius: number; type: number; t: number; slot: number }> = [];

  // 伤害飘字缓存（客户端管理渐隐 + 上浮动画）
  // 每项 { x, y, amount, r, g, b, t, is_transformative }：t 为剩余显示时长
  private damageNumbers: Array<{ x: number; y: number; amount: number; r: number; g: number; b: number; t: number; is_transformative: number }> = [];

  // 命中特效缓存（客户端管理三层动画生命周期）
  // 闪光：径向渐变快速放大淡出
  private hitFlashes: Array<{ x: number; y: number; r: number; g: number; b: number; t: number; maxT: number; scale: number }> = [];
  // 扩散光环：圆环从中心向外扩散，alpha 渐隐
  private hitRings: Array<{ x: number; y: number; r: number; g: number; b: number; t: number; maxT: number; scale: number }> = [];
  // 迸溅粒子：小颗粒向四周发散，减速+淡出
  private hitParticles: Array<{ x: number; y: number; vx: number; vy: number; r: number; g: number; b: number; t: number; maxT: number; size: number }> = [];
  // 扩散范围环：像素块圆环从中心向外扩，外圈=伤害半径，内圈=元素传播半径
  private swirlRings: Array<{ x: number; y: number; r: number; g: number; b: number; t: number; maxT: number; outerR: number; innerR: number }> = [];

  // 子弹拖尾点池（跨帧渐隐，形成流体状拖尾）
  private bulletTrailDots: Array<{ x: number; y: number; r: number; g: number; b: number; t: number; maxT: number; size: number }> = [];

  // 像素精灵特效表（pixelfx PNG + JSON 帧数据），按特效键名索引
  private fxSheets: Record<string, FxSheet> = {};
  // 活跃的精灵特效实例（客户端按 fps 推进帧并回收）
  private spriteFxs: SpriteFx[] = [];

  // 循环动画时钟（秒），驱动像素史莱姆帧推进
  private animClock = 0;

  // UI：左侧元素面板高亮的当前选中元素（默认 Pyro，和初始 spawn_player 一致）
  private currentElem: ElementType = ElementType.Pyro;

  // 玩家贴图（派蒙），圆形裁剪后绘制（行走图未就绪时的回退）
  private playerSprite: HTMLImageElement | null = null;
  private playerSpriteLoaded: boolean = false;

  // 玩家行走贴图（派蒙四方向行走图，48×48 单元格，行序 下/左/右/上）
  private playerWalkSprite: HTMLImageElement | null = null;
  private playerWalkLoaded: boolean = false;
  // 上一帧玩家位置：用于判断是否在移动（移动才播放行走帧，静止定格）
  private playerPrevX = Number.NaN;
  private playerPrevY = Number.NaN;

  // 函数功能：设置当前选中的元素，立即更新左侧面板高亮
  // 参数：elem — 目标元素
  // 返回值：无
  setCurrentElement(elem: ElementType): void {
    this.currentElem = elem;
  }

  // 函数功能：初始化 2D 上下文并预加载敌人/玩家贴图
  // 参数：canvas — 游戏画布
  // 返回值：无
  constructor(canvas: HTMLCanvasElement) {
    this.ctx = canvas.getContext('2d')!;
    this.width = canvas.width;
    this.height = canvas.height;

    // 预加载玩家贴图（高清算派蒙，保留作回退）
    this.playerSprite = new Image();
    this.playerSprite.onload = () => { this.playerSpriteLoaded = true; };
    this.playerSprite.src = 'assets/paimon.png';

    // 预加载玩家行走贴图（派蒙四方向行走图，遵守原神二次创作指南）
    this.playerWalkSprite = new Image();
    this.playerWalkSprite.onload = () => { this.playerWalkLoaded = true; };
    this.playerWalkSprite.src = 'assets/paimon-walk.png';

    // 预加载像素风命中特效（pixelfx，MIT）：精灵图 + Aseprite 帧数据
    this.loadFxSheet('bullet-impact', 'assets/fx/bullet-impact');
    this.loadFxSheet('hit-spark',     'assets/fx/hit-spark');
    this.loadFxSheet('zap-hit',       'assets/fx/zap-hit');
    this.loadFxSheet('frost-nova',    'assets/fx/frost-nova');
    // 敌人身体：像素史莱姆（按元素染色循环播放）
    this.loadFxSheet('slime',         'assets/fx/slime');
  }

  // 函数功能：绘制一帧：背景/网格/墙体→实体分层→血条→特效→飘字→HUD→调试层
  // 参数：commands — 本帧渲染命令
  // 参数：healthBars — 敌人血条
  // 参数：damageNumbers — 本帧伤害飘字
  // 参数：walls — 墙体矩形
  // 参数：hitFx — 本帧命中特效
  // 参数：playerHpRatio — 玩家血量比例 0~1
  // 参数：dt — 帧间隔（秒）
  // 参数：bossPath — Boss A* 调试路径（可选）
  // 参数：costmap — 寻路网格掩码（可选）
  // 返回值：无
  draw(commands: RenderCommand[], healthBars: HealthBarInfo[], damageNumbers: DamageNumber[], walls: WallRenderInfo[], hitFx: HitFx[], playerHpRatio: number, dt: number,
       bossPath?: Array<{ x: number; y: number }>,
       costmap?: Float32Array | null): void {
    const ctx = this.ctx;
    this.animClock += dt;  // 循环动画时钟（像素史莱姆帧推进）

    // 背景
    ctx.fillStyle = '#1a1a2e';
    ctx.fillRect(0, 0, this.width, this.height);

    // 网格
    ctx.strokeStyle = 'rgba(255,255,255,0.04)';
    ctx.lineWidth = 1;
    for (let x = 0; x < this.width; x += PATH_CELL_SIZE) {
      ctx.beginPath();
      ctx.moveTo(x, 0); ctx.lineTo(x, this.height);
      ctx.stroke();
    }
    for (let y = 0; y < this.height; y += PATH_CELL_SIZE) {
      ctx.beginPath();
      ctx.moveTo(0, y); ctx.lineTo(this.width, y);
      ctx.stroke();
    }

    // Costmap 热力图（调试用，很淡的半透明色块叠在网格上）
    if (costmap && costmap.length > 0) {
      this.drawCostmap(ctx, costmap);
    }

    // 墙体（在实体之下绘制，作为场景障碍物）
    this.drawWalls(ctx, walls);

    // 子弹（底层）+ 道具 + 敌人 + 玩家（顶层）分层画，防止遮挡
    const bullets: RenderCommand[] = [];
    const pickups: RenderCommand[] = [];
    const enemies: RenderCommand[] = [];
    const player: RenderCommand[] = [];
    for (const c of commands) {
      if (c.entity_type === EntityType.Bullet)        bullets.push(c);
      else if (c.entity_type === EntityType.Pickup)   pickups.push(c);
      else if (c.entity_type === EntityType.Enemy)    enemies.push(c);
      else                                            player.push(c);
    }
    // 子弹拖尾（在子弹本体之下绘制，形成身后流体光带）
    this.drawBulletTrails(ctx, bullets, dt);

    for (const c of bullets)   this.drawBullet(ctx, c);
    for (const c of pickups)    this.drawPickup(ctx, c);
    for (const c of enemies)     this.drawEnemy(ctx, c, dt);
    for (const c of player)      this.drawPlayer(ctx, c, playerHpRatio);

    // 血条（在实体之上绘制）
    this.drawHealthBars(ctx, healthBars);

    // 命中特效（闪光+扩散光环+迸溅粒子，在血条之上、伤害飘字之下）
    this.drawHitFx(ctx, hitFx, dt);

    // 像素精灵命中特效（叠在程序化特效之上、飘字之下）
    this.drawSpriteFx(ctx, dt, enemies);

    // 伤害飘字（最顶层）
    this.drawDamageNumbers(ctx, damageNumbers, dt);

    // 反应飘字（渐隐 + 上浮，独立于敌人位置）
    this.drawReactionTexts(ctx, dt);

    // 玩家血条（HUD，左下角）
    this.drawPlayerHpBar(ctx, playerHpRatio);

    // Boss A* 规划路径（调试可视化，黄色虚线 +  waypoint 圆点）
    if (bossPath && bossPath.length >= 2) {
      this.drawBossPath(ctx, bossPath);
    }

    this.drawUI(ctx);
  }

  // 函数功能：绘制墙体矩形填充与描边
  // 参数：ctx — 画布上下文
  // 参数：walls — 墙体数据
  // 返回值：无
  private drawWalls(ctx: CanvasRenderingContext2D, walls: WallRenderInfo[]): void {
    for (const w of walls) {
      const x = w.x - w.width / 2;
      const y = w.y - w.height / 2;

      // 填充
      ctx.fillStyle = `rgba(${w.r},${w.g},${w.b},${w.a / 255})`;
      ctx.fillRect(x, y, w.width, w.height);

      // 描边（略亮的边缘）
      ctx.strokeStyle = 'rgba(255,255,255,0.25)';
      ctx.lineWidth = 1.5;
      ctx.strokeRect(x, y, w.width, w.height);
    }
  }

  // 函数功能：按血量比例取血条颜色（绿 → 黄 → 红）
  // 参数：ratio — 血量比例 0~1
  // 返回值：CSS 颜色字符串
  private hpBarColor(ratio: number): string {
    if (ratio > 0.5)  return '#4ade80';  // 绿
    if (ratio > 0.25) return '#facc15';  // 黄
    return '#ef4444';                    // 红
  }

  // 函数功能：绘制敌人血条（颜色随比例绿→黄→红）
  // 参数：ctx — 画布上下文
  // 参数：bars — 血条数据
  // 返回值：无
  private drawHealthBars(ctx: CanvasRenderingContext2D, bars: HealthBarInfo[]): void {
    const barH = 5;
    for (const bar of bars) {
      const ratio = unpackGauge(bar.ratio);
      const bx = bar.x - bar.width / 2;
      const by = bar.y;

      // 背景
      ctx.fillStyle = '#333';
      ctx.fillRect(bx, by, bar.width, barH);

      // 前景（血量）
      // 颜色随血量变化：绿 → 黄 → 红
      ctx.fillStyle = this.hpBarColor(ratio);
      ctx.fillRect(bx, by, bar.width * ratio, barH);

      // 边框
      ctx.strokeStyle = 'rgba(0,0,0,0.6)';
      ctx.lineWidth = 1;
      ctx.strokeRect(bx, by, bar.width, barH);

      // 临时：血条上方显示敌人类型名（后续替换素材后移除）
      const typeName = this.getEnemyTypeName(bar.preset_id);
      if (typeName) {
        ctx.font = '11px sans-serif';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'bottom';
        ctx.fillStyle = '#fff';
        ctx.strokeStyle = 'rgba(0,0,0,0.8)';
        ctx.lineWidth = 3;
        ctx.strokeText(typeName, bar.x, by - 2);
        ctx.fillText(typeName, bar.x, by - 2);
      }
    }
  }

  // 函数功能：敌人预设 ID → 中文名（临时，替换素材后移除）
  // 参数：presetId — EnemyPreset::preset_id
  // 返回值：中文名，未知预设返回空串
  private getEnemyTypeName(presetId: number): string {
    switch (presetId) {
      case 0: return '火史莱姆';
      case 1: return '水史莱姆';
      case 2: return '冰史莱姆';
      case 3: return '大型雷史莱姆';
      case 4: return '雷史莱姆';
      case 5: return '风史莱姆';
      case 6: return '岩史莱姆';
      default: return '';
    }
  }

  // 函数功能：绘制左下角玩家血条（HUD）
  // 参数：ctx — 画布上下文
  // 参数：ratio — 玩家血量比例 0~1
  // 返回值：无
  private drawPlayerHpBar(ctx: CanvasRenderingContext2D, ratio: number): void {
    const barW = 180;
    const barH = 14;
    const bx = 16;
    const by = this.height - 30;

    // 背景
    ctx.fillStyle = 'rgba(0,0,0,0.6)';
    ctx.fillRect(bx - 2, by - 2, barW + 4, barH + 4);

    // 血条底色
    ctx.fillStyle = '#333';
    ctx.fillRect(bx, by, barW, barH);

    // 血条前景（颜色随血量变化）
    ctx.fillStyle = this.hpBarColor(ratio);
    ctx.fillRect(bx, by, barW * Math.max(0, ratio), barH);

    // 边框
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1;
    ctx.strokeRect(bx, by, barW, barH);

    // 文字：HP 百分比
    ctx.font = 'bold 11px sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillStyle = '#fff';
    ctx.strokeStyle = 'rgba(0,0,0,0.8)';
    ctx.lineWidth = 3;
    const text = `HP ${Math.round(ratio * 100)}%`;
    ctx.strokeText(text, bx + barW / 2, by + barH / 2);
    ctx.fillText(text, bx + barW / 2, by + barH / 2);
  }

  // 函数功能：追加并绘制伤害飘字（上浮 + 渐隐，同位置剧变伤害右移）
  // 参数：ctx — 画布上下文
  // 参数：newNumbers — 本帧新增飘字
  // 参数：dt — 帧间隔（秒）
  // 返回值：无
  private drawDamageNumbers(ctx: CanvasRenderingContext2D, newNumbers: DamageNumber[], dt: number): void {
    const dtFrame = dt;

    // 1) 按位置分组：同帧同位置的直伤居中大字，剧变在直伤右侧小字
    const posGroups = new Map<string, DamageNumber[]>();
    for (const dn of newNumbers) {
      const key = `${dn.x.toFixed(0)},${dn.y.toFixed(0)}`;
      if (!posGroups.has(key)) posGroups.set(key, []);
      posGroups.get(key)!.push(dn);
    }

    for (const [, group] of posGroups) {
      const hasDirect = group.some(d => d.is_transformative === 0);
      let directIdx = 0;  // 同帧同位置的第几条直伤（多条时逐条向上错开）
      let transIdx  = 0;  // 同帧同位置的第几条剧变伤害（多条时逐条向上错开）
      for (const dn of group) {
        let offsetX = 0;
        let offsetY = 0;
        if (dn.is_transformative === 1) {
          // 剧变伤害：若同位置有直伤，偏移到右侧；否则居中
          offsetX = hasDirect ? 26 : 0;
          offsetY = -transIdx * 13;  // 小字行高 13px（如两段超导/双扩散）
          transIdx++;
        } else {
          offsetY = -directIdx * 17;  // 大字行高 17px
          directIdx++;
        }
        this.damageNumbers.push({
          x: dn.x + offsetX, y: dn.y + offsetY,
          amount: dn.amount,
          r: dn.r, g: dn.g, b: dn.b,
          t: 1.0,
          is_transformative: dn.is_transformative,
        });
      }
    }

    // 2) 每帧扣减剩余时长，过滤已过期
    this.damageNumbers = this.damageNumbers
      .map(d => ({ ...d, t: d.t - dtFrame }))
      .filter(d => d.t > 0);

    // 3) 绘制：上浮 + 渐隐；直伤大字居中，剧变小字
    ctx.textAlign = 'center';
    for (const d of this.damageNumbers) {
      const rise = (1.0 - d.t) * 30;  // 向上飘 30px
      ctx.globalAlpha = Math.min(1, d.t);
      ctx.fillStyle = `rgb(${d.r},${d.g},${d.b})`;
      if (d.is_transformative === 1) {
        ctx.font = 'bold 11px monospace';  // 剧变：小字号
      } else {
        ctx.font = 'bold 16px monospace';  // 直伤/增幅：大字号
      }
      ctx.fillText(String(d.amount), d.x, d.y - 20 - rise);
    }
    ctx.globalAlpha = 1.0;
  }

  // 函数功能：绘制反应名飘字（在生成位置右侧上浮渐隐，不跟随敌人移动）
  // 参数：ctx — 画布上下文
  // 参数：dt — 帧间隔（秒）
  // 返回值：无
  private drawReactionTexts(ctx: CanvasRenderingContext2D, dt: number): void {
    // 1) 每帧扣减剩余时长，过滤已过期
    this.reactionTexts = this.reactionTexts
      .map(it => ({ ...it, t: it.t - dt }))
      .filter(it => it.t > 0);

    // 2) 绘制：统一显示在生成位置的右侧，向上浮动 + 渐隐
    if (this.reactionTexts.length === 0) return;

    ctx.font = 'bold 14px monospace';
    ctx.textAlign = 'left';
    ctx.fillStyle = '#ffdd33';

    for (const it of this.reactionTexts) {
      const name = REACTION_NAMES[it.type] || '';
      if (!name) continue;
      const rise = (1.5 - it.t) * 20;  // 向上飘 20px
      const stackY = it.slot * 17;     // 同帧多反应逐条向上错开，避免文字重叠
      ctx.globalAlpha = Math.min(1, it.t);
      ctx.fillText(name, it.x + it.radius + 8, it.y - rise - stackY);
    }
    ctx.globalAlpha = 1.0;
  }

  // 函数功能：生成并绘制命中特效（像素精灵优先，资源缺失时回退到闪光 + 扩散光环 + 迸溅粒子）
  // 参数：ctx — 画布上下文
  // 参数：newFx — 本帧新增命中事件
  // 参数：dt — 帧间隔（秒）
  // 返回值：无
  private drawHitFx(ctx: CanvasRenderingContext2D, newFx: HitFx[], dt: number): void {
    const dtFrame = dt;

    // 1) 从本帧新命中数据生成特效对象
    for (const fx of newFx) {
      const { x, y, r, g, b, hit_type, scale } = fx;

      // 扩散范围环：不生成普通命中闪光/粒子，只登记一个向外扩张的像素圆环
      if (hit_type === 2) {
        this.swirlRings.push({
          x, y, r, g, b,
          t: 0.55, maxT: 0.55,
          outerR: scale * 20,      // 伤害半径（水扩散为 0）
          innerR: fx.dir_x * 20,   // 元素传播半径
        });
        continue;
      }

      // 闪光：保留元素色作为打击确认（0.2s），精灵资源未就绪时也负责兜底观感
      this.hitFlashes.push({ x, y, r, g, b, t: 0.20, maxT: 0.20, scale });

      // 像素精灵：命中敌人用子弹冲击（按弹道方向旋转），撞墙用火花，色相跟随子弹元素
      const spriteOk = hit_type === 0
        ? this.spawnSpriteFx('bullet-impact', x, y, Math.atan2(fx.dir_y, fx.dir_x), scale * 0.62, fx.element, 30)
        : this.spawnSpriteFx('hit-spark', x, y, 0, scale * 0.60, fx.element);

      // 精灵可用时不叠加旧的光环与粒子，避免双重特效
      if (spriteOk) continue;

      // 回退：扩散光环（0.35s）
      this.hitRings.push({ x, y, r, g, b, t: 0.35, maxT: 0.35, scale });

      // 回退：迸溅粒子（0.4s），命中敌人多、撞墙少
      const count = hit_type === 0 ? 10 : 7;
      for (let i = 0; i < count; i++) {
        const ang = (Math.PI * 2 * i) / count + (Math.random() - 0.5) * 0.6;
        const speed = 70 + Math.random() * 70;  // 70~140 px/s
        this.hitParticles.push({
          x, y,
          vx: Math.cos(ang) * speed,
          vy: Math.sin(ang) * speed,
          r, g, b,
          t: 0.40, maxT: 0.40,
          size: 2 + Math.random() * 2,  // 2~4 px
        });
      }
    }

    // 2) 更新所有活跃特效（扣减寿命、粒子位移+减速）
    this.hitFlashes = this.hitFlashes.map(f => ({ ...f, t: f.t - dtFrame })).filter(f => f.t > 0);
    this.hitRings   = this.hitRings.map(f => ({ ...f, t: f.t - dtFrame })).filter(f => f.t > 0);
    this.swirlRings = this.swirlRings.map(f => ({ ...f, t: f.t - dtFrame })).filter(f => f.t > 0);
    this.hitParticles = this.hitParticles
      .map(p => ({
        ...p,
        t: p.t - dtFrame,
        x: p.x + p.vx * dtFrame,
        y: p.y + p.vy * dtFrame,
        vx: p.vx * 0.92,  // 摩擦减速
        vy: p.vy * 0.92,
      }))
      .filter(p => p.t > 0);

    // 敌人实际半径 = scale * 20（scale 由 radius/20 传入）
    // 闪光与光环均以敌人半径为基准放大，确保扩散到身体之外清晰可见
    ctx.save();
    ctx.globalCompositeOperation = 'lighter';  // 叠加发光，避免被敌人贴图吃掉

    // 3) 绘制：闪光（底层）→ 光环 → 粒子（顶层）
    // 闪光：径向渐变快速放大淡出（0.2s），从敌人半径0.3倍扩散到1.6倍
    for (const f of this.hitFlashes) {
      const prog = 1 - f.t / f.maxT;  // 0→1
      const baseR = f.scale * 20;  // 敌人半径
      const radius = baseR * (0.3 + prog * 1.3);  // 0.3R → 1.6R
      const alpha = (1 - prog) * 0.85;
      const grad = ctx.createRadialGradient(f.x, f.y, 0, f.x, f.y, radius);
      grad.addColorStop(0,   `rgba(255,255,255,${alpha})`);          // 中心白亮
      grad.addColorStop(0.3, `rgba(${f.r},${f.g},${f.b},${alpha})`);  // 中段元素色
      grad.addColorStop(1,   `rgba(${f.r},${f.g},${f.b},0)`);         // 边缘透明
      ctx.fillStyle = grad;
      ctx.beginPath();
      ctx.arc(f.x, f.y, radius, 0, Math.PI * 2);
      ctx.fill();
    }

    // 扩散光环：圆环从敌人半径0.6倍扩散到2.0倍（0.35s）
    for (const f of this.hitRings) {
      const prog = 1 - f.t / f.maxT;  // 0→1
      const baseR = f.scale * 20;  // 敌人半径
      const radius = baseR * (0.6 + prog * 1.4);  // 0.6R → 2.0R
      const alpha = (1 - prog) * 0.9;
      const lineW = 4 - prog * 2.5;  // 4 → 1.5
      ctx.beginPath();
      ctx.arc(f.x, f.y, radius, 0, Math.PI * 2);
      ctx.strokeStyle = `rgba(${f.r},${f.g},${f.b},${alpha})`;
      ctx.lineWidth = lineW;
      ctx.stroke();
    }

    // 扩散范围环：像素块圆环从中心向外扩；外圈=伤害范围，内圈=元素传播范围
    for (const f of this.swirlRings) {
      const prog = 1 - f.t / f.maxT;              // 0→1
      const ease = 1 - Math.pow(1 - prog, 3);     // 先快后慢
      const alpha = Math.min(1, (1 - prog) * 1.8) * 0.9;
      if (f.outerR > 0) this.drawPixelRing(ctx, f.x, f.y, ease * f.outerR, f.r, f.g, f.b, alpha, 3);
      if (f.innerR > 0) this.drawPixelRing(ctx, f.x, f.y, ease * f.innerR, f.r, f.g, f.b, alpha * 0.5, 2);
    }

    // 迸溅粒子：小圆点，随寿命淡出
    for (const p of this.hitParticles) {
      const alpha = Math.min(1, p.t / p.maxT * 1.5);
      ctx.beginPath();
      ctx.arc(p.x, p.y, p.size, 0, Math.PI * 2);
      ctx.fillStyle = `rgba(${p.r},${p.g},${p.b},${alpha})`;
      ctx.fill();
    }

    ctx.restore();
  }

  // 函数功能：用像素方块拼出圆环，半径量化到 4px 以保持像素风硬边。
  // 参数：ctx — 画布上下文
  // 参数：cx, cy — 圆心坐标
  // 参数：radius — 当前半径
  // 参数：r, g, b — 元素颜色
  // 参数：alpha — 整体透明度
  // 参数：size — 单个像素块边长
  // 返回值：无
  private drawPixelRing(ctx: CanvasRenderingContext2D, cx: number, cy: number, radius: number,
                        r: number, g: number, b: number, alpha: number, size: number): void {
    if (radius <= 2 || alpha <= 0) return;
    const rr = Math.max(4, Math.floor(radius / 4) * 4);   // 阶梯式外扩
    const seg = Math.max(24, Math.floor((Math.PI * 2 * rr) / 4));
    ctx.fillStyle = `rgba(${r},${g},${b},${alpha})`;
    for (let i = 0; i < seg; i++) {
      const a = (Math.PI * 2 * i) / seg;
      const px = Math.round(cx + Math.cos(a) * rr);
      const py = Math.round(cy + Math.sin(a) * rr);
      ctx.fillRect(px - (size >> 1), py - (size >> 1), size, size);
    }
  }

  // 函数功能：绘制像素史莱姆循环动画（按元素染色、底部锚定、身体中心对齐实体中心，冰冻时定格）
  // 参数：ctx — 画布上下文
  // 参数：x — 实体中心 X
  // 参数：y — 实体中心 Y
  // 参数：radius — 实体碰撞半径
  // 参数：elementType — 敌人本体元素类型（决定染色）
  // 参数：frozen — 是否处于冻结状态（true 时暂停动画、定格在落地帧）
  // 参数：phaseSeed — 逐实体稳定的相位种子（错开同屏史莱姆的蹦跳节奏）
  // 返回值：true 已绘制，false 资源未就绪
  private drawPixelSlime(ctx: CanvasRenderingContext2D, x: number, y: number, radius: number, elementType: number, frozen: boolean, phaseSeed: number): boolean {
    const sheet = this.fxSheets['slime'];
    if (!sheet || !sheet.loaded || !sheet.meta) return false;
    const meta = sheet.meta;

    const scale = (radius / 20) * 0.70;                       // 体型自适应缩放
    // 冰冻时定格在落地帧，表现为被冻住的姿态；否则按动画时钟循环，并按实体种子错开相位
    const frame = frozen
      ? Math.min(SLIME_FROZEN_FRAME, meta.frames - 1)
      : (Math.floor(this.animClock * meta.fps) + phaseSeed) % meta.frames;
    const sx = (frame % meta.columns) * meta.frameW;
    const sy = Math.floor(frame / meta.columns) * meta.frameH;

    ctx.save();
    ctx.imageSmoothingEnabled = false;                        // 像素图保持硬边
    ctx.filter = slimeTintFilter(elementType);
    ctx.drawImage(
      sheet.img,
      sx, sy, meta.frameW, meta.frameH,
      x - meta.pivotX * scale, y - SLIME_BODY_CENTER_Y * scale,
      meta.frameW * scale, meta.frameH * scale,
    );
    ctx.restore();
    return true;
  }

  // 函数功能：加载 pixelfx 精灵图与 Aseprite 帧数据（失败时保持未就绪，特效自动回退）
  // 参数：name — 特效键名
  // 参数：url — 不带扩展名的资源路径（同目录下有 .png 与 .json）
  // 返回值：无
  private loadFxSheet(name: string, url: string): void {
    const sheet: FxSheet = { img: new Image(), loaded: false, meta: null };
    this.fxSheets[name] = sheet;
    sheet.img.onload = () => { sheet.loaded = true; };
    sheet.img.src = `${url}.png`;

    fetch(`${url}.json`)
      .then(res => res.json())
      .then((data: any) => {
        const pf = data?.meta?.pixelfx;
        if (!pf || !Array.isArray(pf.frameSize) || !Array.isArray(pf.pivot)) return;
        sheet.meta = {
          frameW: pf.frameSize[0],
          frameH: pf.frameSize[1],
          frames: pf.frames,
          columns: pf.columns,
          pivotX: pf.pivot[0],
          pivotY: pf.pivot[1],
          fps: pf.fps,
        };
      })
      .catch(() => { /* 资源缺失时静默回退到程序化特效 */ });
  }

  // 函数功能：生成一条精灵特效实例（资源未就绪时不生成）
  // 参数：name — 特效键名
  // 参数：x — 锚点世界坐标 X
  // 参数：y — 锚点世界坐标 Y
  // 参数：angle — 旋转弧度（0 为精灵原始朝向）
  // 参数：scale — 缩放系数
  // 参数：element — 子弹元素类型（查 FX_TINTS 取色调）
  // 参数：maxFrames — 播放结束帧（不含，截断过长尾帧，默认播完）
  // 参数：startFrame — 起播帧（跳过前摇，默认从第 0 帧开始）
  // 参数：ownerId — 归属实体 ID（0=独立特效；非 0 时实体消失立即停止）
  // 返回值：true 已生成，false 资源未就绪
  private spawnSpriteFx(name: string, x: number, y: number, angle: number, scale: number,
                        element: number, maxFrames?: number, startFrame: number = 0,
                        ownerId: number = 0): boolean {
    const sheet = this.fxSheets[name];
    if (!sheet || !sheet.loaded || !sheet.meta) return false;
    const tint = FX_TINTS[element] ?? FX_DEFAULT_TINT;
    const hueShift = tint.hue - FX_BASE_HUE;
    this.spriteFxs.push({
      sheet, x, y, angle, scale,
      filter: `hue-rotate(${hueShift.toFixed(1)}deg) saturate(${tint.saturate.toFixed(2)}) brightness(${tint.brightness.toFixed(2)})`,
      t: 0,
      startFrame,
      endFrame: Math.min(maxFrames ?? sheet.meta.frames, sheet.meta.frames),
      ownerId,
    });
    return true;
  }

  // 函数功能：推进并绘制所有活跃精灵特效（按 JSON 的 fps 取帧，旋转以 pivot 为轴）
  // 参数：ctx — 画布上下文
  // 参数：dt — 帧间隔（秒）
  // 参数：enemies — 本帧存活的敌人渲染命令（用于剔除已死亡敌人的附着特效）
  // 返回值：无
  private drawSpriteFx(ctx: CanvasRenderingContext2D, dt: number, enemies: RenderCommand[]): void {
    if (this.spriteFxs.length === 0) return;

    // 存活敌人 ID 集合：附着特效的归属实体不存在时立即停止
    const aliveEnemyIds = new Set<number>();
    for (const e of enemies) aliveEnemyIds.add(e.entity_id);

    // 1) 剔除归属实体已消失的实例，再推进播放时间、剔除播完的实例
    this.spriteFxs = this.spriteFxs.filter(fx => {
      const meta = fx.sheet.meta;
      if (!meta) return false;
      if (fx.ownerId !== 0 && !aliveEnemyIds.has(fx.ownerId)) return false;
      fx.t += dt;
      return fx.startFrame + fx.t * meta.fps < fx.endFrame;
    });

    // 2) 按当前时间取帧绘制（关闭平滑，保持像素锐利）
    ctx.save();
    ctx.imageSmoothingEnabled = false;
    for (const fx of this.spriteFxs) {
      const meta = fx.sheet.meta!;
      const frame = Math.min(meta.frames - 1, fx.startFrame + Math.floor(fx.t * meta.fps));
      const sx = (frame % meta.columns) * meta.frameW;
      const sy = Math.floor(frame / meta.columns) * meta.frameH;
      ctx.save();
      ctx.filter = fx.filter;
      ctx.translate(fx.x, fx.y);
      ctx.rotate(fx.angle);
      ctx.scale(fx.scale, fx.scale);
      ctx.drawImage(
        fx.sheet.img,
        sx, sy, meta.frameW, meta.frameH,
        -meta.pivotX, -meta.pivotY, meta.frameW, meta.frameH,
      );
      ctx.restore();
    }
    ctx.restore();
  }

  // 函数功能：绘制可拾取道具（外发光 + 实心圆 + 高光点）
  // 参数：ctx — 画布上下文
  // 参数：cmd — 道具渲染命令
  // 返回值：无
  private drawPickup(ctx: CanvasRenderingContext2D, cmd: RenderCommand): void {
    const { x, y, radius, r, g, b, a } = cmd;

    // 外发光光晕
    const glow = ctx.createRadialGradient(x, y, 0, x, y, radius + 8);
    glow.addColorStop(0,   `rgba(${r},${g},${b},0.5)`);
    glow.addColorStop(1,   `rgba(${r},${g},${b},0)`);
    ctx.fillStyle = glow;
    ctx.beginPath();
    ctx.arc(x, y, radius + 8, 0, Math.PI * 2);
    ctx.fill();

    // 本体：实心圆 + 白色描边
    ctx.beginPath();
    ctx.arc(x, y, radius, 0, Math.PI * 2);
    ctx.fillStyle = `rgba(${r},${g},${b},${a / 255})`;
    ctx.fill();
    ctx.strokeStyle = 'rgba(255,255,255,0.7)';
    ctx.lineWidth = 1.5;
    ctx.stroke();

    // 中心高光点
    ctx.beginPath();
    ctx.arc(x, y, radius * 0.35, 0, Math.PI * 2);
    ctx.fillStyle = 'rgba(255,255,255,0.6)';
    ctx.fill();
  }

  // 函数功能：绘制玩家头顶跟随血条（暗底 + 血量前景 + 细边框）
  // 参数：ctx — 画布上下文
  // 参数：x — 玩家中心 X
  // 参数：y — 玩家中心 Y
  // 参数：ratio — 玩家血量比例 0~1
  // 返回值：无
  private drawPlayerHeadHpBar(ctx: CanvasRenderingContext2D, x: number, y: number, ratio: number): void {
    const barW = 48;
    const barH = 5;
    const bx = x - barW / 2;
    // 立绘顶部 = 玩家中心上方半个绘制尺寸（72/2），再留 10px 间隙
    const by = y - PLAYER_WALK_DRAW_SIZE / 2 - 10;

    ctx.fillStyle = 'rgba(0,0,0,0.55)';
    ctx.fillRect(bx - 1, by - 1, barW + 2, barH + 2);
    ctx.fillStyle = '#333';
    ctx.fillRect(bx, by, barW, barH);
    ctx.fillStyle = this.hpBarColor(ratio);
    ctx.fillRect(bx, by, barW * Math.max(0, Math.min(1, ratio)), barH);
    ctx.strokeStyle = 'rgba(0,0,0,0.6)';
    ctx.lineWidth = 1;
    ctx.strokeRect(bx, by, barW, barH);
  }

  // 函数功能：绘制玩家（护盾圈 + 贴图/圆形身体 + 朝向三角）
  // 参数：ctx — 画布上下文
  // 参数：cmd — 玩家渲染命令
  // 参数：hpRatio — 玩家血量比例 0~1（头顶跟随血条使用）
  // 返回值：无
  private drawPlayer(ctx: CanvasRenderingContext2D, cmd: RenderCommand, hpRatio: number): void {
    const { x, y, radius, r, g, b, a, facing_dx, facing_dy, bullet_strength } = cmd;

    // 护盾圆圈：bullet_strength 复用为护盾层数（0=无，1~5=层数）
    // 土黄色半透明圆环，环绕玩家身体外侧
    if (bullet_strength > 0) {
      ctx.save();
      ctx.beginPath();
      ctx.arc(x, y, radius + 6, 0, Math.PI * 2);
      ctx.strokeStyle = 'rgba(200, 170, 80, 0.85)';
      ctx.lineWidth = 3;
      ctx.stroke();
      // 内层淡色填充，体现护盾质感
      ctx.beginPath();
      ctx.arc(x, y, radius + 6, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(200, 170, 80, 0.12)';
      ctx.fill();
      ctx.restore();
    }

    // 朝向小三角：画在身体之下作为地面朝向指示，避免遮挡像素立绘
    if ((facing_dx !== 0 || facing_dy !== 0)) {
      const len = radius + 26;
      const tipX = x + facing_dx * len;
      const tipY = y + facing_dy * len;
      const perpX = -facing_dy;
      const perpY = facing_dx;
      const w = 6;

      ctx.beginPath();
      ctx.moveTo(tipX, tipY);
      ctx.lineTo(
        x + facing_dx * (radius + 14) + perpX * w,
        y + facing_dy * (radius + 14) + perpY * w,
      );
      ctx.lineTo(
        x + facing_dx * (radius + 14) - perpX * w,
        y + facing_dy * (radius + 14) - perpY * w,
      );
      ctx.closePath();
      ctx.fillStyle = '#ffffff';
      ctx.fill();
    }

    // 是否在移动：位移超过阈值才播放行走帧，静止时定格在中间站立帧
    const moving = Math.abs(x - this.playerPrevX) + Math.abs(y - this.playerPrevY) > 0.5;
    this.playerPrevX = x;
    this.playerPrevY = y;

    // 身体：派蒙四方向行走图优先（1:1 像素、关闭平滑）；未就绪时回退高清圆形贴图
    if (this.playerWalkLoaded && this.playerWalkSprite) {
      // 朝向选行：行序 0=下 1=左 2=右 3=上（与素材排布一致）
      let row = 0;
      if (Math.abs(facing_dx) > Math.abs(facing_dy)) row = facing_dx > 0 ? 2 : 1;
      else if (facing_dy < 0) row = 3;
      // 移动时按固定帧率循环 3 帧，静止时定格中间帧
      const frame = moving
        ? Math.floor(this.animClock * PLAYER_WALK_FPS) % PLAYER_WALK_FRAMES
        : PLAYER_WALK_IDLE_FRAME;
      ctx.save();
      ctx.imageSmoothingEnabled = false;
      ctx.drawImage(
        this.playerWalkSprite,
        frame * PLAYER_WALK_CELL, row * PLAYER_WALK_CELL, PLAYER_WALK_CELL, PLAYER_WALK_CELL,
        x - PLAYER_WALK_DRAW_SIZE / 2, y - PLAYER_WALK_DRAW_SIZE / 2,
        PLAYER_WALK_DRAW_SIZE, PLAYER_WALK_DRAW_SIZE,
      );
      ctx.restore();
    } else if (this.playerSpriteLoaded && this.playerSprite) {
      ctx.save();
      ctx.imageSmoothingEnabled = true;
      ctx.imageSmoothingQuality = 'high';
      ctx.beginPath();
      ctx.arc(x, y, radius, 0, Math.PI * 2);
      ctx.closePath();
      ctx.clip();
      const size = radius * 2;
      ctx.drawImage(this.playerSprite, x - radius, y - radius, size, size);
      ctx.restore();
    } else {
      // 回退：纯色圆形 + 白描边
      ctx.beginPath();
      ctx.arc(x, y, radius, 0, Math.PI * 2);
      ctx.fillStyle = `rgba(${r},${g},${b},${a / 255})`;
      ctx.fill();
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = 2;
      ctx.stroke();
    }

    // 头顶跟随血条：坐标取自玩家自身渲染命令，随移动实时跟随
    this.drawPlayerHeadHpBar(ctx, x, y, hpRatio);
  }

  // 函数功能：绘制敌人（身体 + 内外元素光环 + 元素量条 + 反应飘字入队）
  // 参数：ctx — 画布上下文
  // 参数：cmd — 敌人渲染命令
  // 参数：dt — 帧间隔（秒，当前未使用）
  // 返回值：无
  private drawEnemy(ctx: CanvasRenderingContext2D, cmd: RenderCommand, dt: number): void {
    const { x, y, radius, r, g, b, a,
            element1_type, element2_type,
            element1_gauge, element2_gauge,
            reaction_mask_lo, reaction_mask_hi, reaction_mask_2, reaction_mask_3,
            bullet_strength, element_type, anim_seed } = cmd;
    const isFrozen = bullet_strength === 1;  // 冻结标志（复用 bullet_strength 字段）
    const FROZEN_COLOR = '#BFFFFF';          // 冻元素：更亮的淡蓝色，区分普通冰

    // 敌人本体元素类型（独立字段，C++ 端从 EnemyAI.element_type 写入）
    const elementType = element_type;

    // 身体：像素史莱姆按元素染色；资源未就绪时回退纯色圆形
    if (!this.drawPixelSlime(ctx, x, y, radius, elementType, isFrozen, anim_seed)) {
      ctx.beginPath();
      ctx.arc(x, y, radius, 0, Math.PI * 2);
      ctx.fillStyle = `rgba(${r},${g},${b},${a / 255})`;
      ctx.fill();
      const sr = Math.max(0, Math.floor(r * 0.6));
      const sg = Math.max(0, Math.floor(g * 0.6));
      const sb = Math.max(0, Math.floor(b * 0.6));
      ctx.strokeStyle = `rgb(${sr},${sg},${sb})`;
      ctx.lineWidth = 1.5;
      ctx.stroke();
    }

    // 冰冻覆盖：冻结时给身体叠一层淡蓝色半透明（椭圆贴合像素史莱姆体型）
    if (isFrozen) {
      ctx.save();
      ctx.beginPath();
      ctx.ellipse(x, y, radius * 1.2, radius * 1.1, 0, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(180, 240, 255, 0.35)';
      ctx.fill();
      ctx.restore();
    }

    // 元素光环：内圈（slot[0]）+ 外圈（slot[1]，共存态）
    const g1 = unpackGauge(element1_gauge);
    const g2 = unpackGauge(element2_gauge);
    if (element1_type !== 0 && g1 > 0) {
      // 冻结时内圈是冻元素，用更亮的淡蓝色；否则用普通元素色
      const color = isFrozen ? FROZEN_COLOR : (ELEMENT_COLORS[element1_type] || '#888');
      ctx.beginPath();
      ctx.arc(x, y, radius + 5, 0, Math.PI * 2);
      ctx.strokeStyle = color;
      ctx.lineWidth = 2.5;
      ctx.globalAlpha = 0.55 + Math.min(1, g1) * 0.35;
      ctx.stroke();
      ctx.globalAlpha = 1.0;
    }
    // 第二圈（共存元素，画在更外侧）
    if (element2_type !== 0 && g2 > 0) {
      const color = ELEMENT_COLORS[element2_type] || '#888';
      ctx.beginPath();
      ctx.arc(x, y, radius + 11, 0, Math.PI * 2);
      ctx.strokeStyle = color;
      ctx.lineWidth = 2.0;             // 外圈稍薄
      ctx.globalAlpha = 0.50 + Math.min(1, g2) * 0.30;
      ctx.setLineDash([4, 3]);        // 虚线：和内圈实线形成视觉区分
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.globalAlpha = 1.0;
    }

    // 元素量条（显示 1~2 段，两段时并排）
    // 无有效附着（或量条已耗尽）时不绘制，避免残留一条空的黑色底条；
    // 冻结期间照常显示：内圈是冻元素，进度条即冻结剩余时间，条消失即解冻
    const has1 = element1_type !== 0 && g1 > 0;
    const has2 = element2_type !== 0 && g2 > 0;
    if (has1 || has2) {
      const barW = radius * 2.2;
      const barH = 5;
      const barX = x - barW / 2;
      const barY = y + radius + 10;

      ctx.fillStyle = '#222';
      ctx.fillRect(barX, barY, barW, barH);

      if (has1 && !has2) {
        // 单元素 → 完整长度（冻结时内圈是冻元素，用更亮的蓝色）
        const color = isFrozen ? FROZEN_COLOR : (ELEMENT_COLORS[element1_type] || '#888');
        ctx.fillStyle = color;
        ctx.fillRect(barX, barY, barW * g1, barH);
        ctx.fillStyle = color;
        ctx.font = 'bold 10px monospace';
        ctx.textAlign = 'left';
        ctx.fillText(isFrozen ? '冻' : (ELEMENT_NAMES[element1_type] || ''), barX, barY - 1);
      } else if (has1 && has2) {
        // 双元素 → 左半显示 slot0，右半显示 slot1（冻结时 slot0 是冻元素）
        const color1 = isFrozen ? FROZEN_COLOR : (ELEMENT_COLORS[element1_type] || '#888');
        const color2 = ELEMENT_COLORS[element2_type] || '#888';
        ctx.fillStyle = color1;
        ctx.fillRect(barX, barY, (barW / 2) * g1, barH);
        ctx.fillStyle = color2;
        ctx.fillRect(barX + barW / 2, barY, (barW / 2) * g2, barH);
        // 元素名：左名、右名
        ctx.font = 'bold 10px monospace';
        ctx.textAlign = 'left';
        ctx.fillStyle = color1;
        ctx.fillText(isFrozen ? '冻' : (ELEMENT_NAMES[element1_type] || ''), barX, barY - 1);
        ctx.textAlign = 'right';
        ctx.fillStyle = color2;
        ctx.fillText(ELEMENT_NAMES[element2_type] || '', barX + barW, barY - 1);
      } else {
        // has2 && !has1：理论上不会出现（写 slot 时先写 0 再写 1），兜底
        const color = ELEMENT_COLORS[element2_type] || '#888';
        ctx.fillStyle = color;
        ctx.fillRect(barX, barY, barW * g2, barH);
      }
    }

    // 反应文字标签：把本帧新反应 push 到全局数组，记录生成时的位置
    // （不依赖敌人当前位置，避免敌人移动导致飘字丢失）
    const mask: number = ((reaction_mask_lo & 0xFF) |
                          ((reaction_mask_hi & 0xFF) << 8) |
                          ((reaction_mask_2 & 0xFF) << 16) |
                          ((reaction_mask_3 & 0xFF) << 24)) >>> 0;
    let stack = 0;  // 本目标本帧第几条反应飘字（同帧多反应时逐条向上错开）
    for (let i = 1; i <= REACTION_MAX_ID; i++) {
      if ((mask & (1 << i)) !== 0) {
        this.reactionTexts.push({ x, y, radius, type: i, t: 1.5, slot: stack++ });

        // 感电每次 DoT 跳伤害都会标记一次反应，此处同步叠一道闪电特效（绑定敌人，死亡即停）
        if (i === REACTION_ELECTRO_CHARGED) {
          this.spawnSpriteFx(
            'zap-hit', x, y,
            Math.random() * Math.PI * 2,
            Math.max(0.55, radius / 34),
            ElementType.Electro,  // 感电统一按雷色着色
            28, 0, cmd.entity_id,
          );
        }

        // 冻结触发：跳过前 13 帧雪花前摇，从霜爆爆发帧起播
        // 精灵本身已是冰蓝色，用 None 取默认滤镜避免元素色调把蓝色转走
        if (i === REACTION_FROZEN) {
          const novaScale = Math.max(0.45, radius / 46);
          // 精灵可见像素相对 pivot 约 [-88, +16]（px），下边缘压到元素条上方留 2px 间隙
          const novaY = y + radius + 8 - 16 * novaScale;
          this.spawnSpriteFx(
            'frost-nova', x, novaY,
            0,
            novaScale,
            ElementType.None,
            63, 13, cmd.entity_id,
          );
        }
      }
    }
  }

  // 函数功能：更新并绘制子弹拖尾点池（头顶生成、随寿命淡出，形成流体光带）
  // 参数：ctx — 画布上下文
  // 参数：bullets — 本帧子弹命令
  // 参数：dt — 帧间隔（秒）
  // 返回值：无
  private drawBulletTrails(ctx: CanvasRenderingContext2D, bullets: RenderCommand[], dt: number): void {
    const dtFrame = dt;

    // 1) 为本帧每个子弹在头部生成新拖尾点
    for (const bullet of bullets) {
      const { x, y, radius, r, g, b, facing_dx, facing_dy } = bullet;
      if (facing_dx === 0 && facing_dy === 0) continue;

      // 在子弹头部沿反方向生成拖尾点，头部宽、尾部窄（锥形）
      const tx = -facing_dx;
      const ty = -facing_dy;
      for (let k = 0; k < 3; k++) {
        const offset = k * 2;  // 0, 2, 4 px（原 0~8px，现 0~4px，长度减半）
        // 头部点明显大于子弹半径，向尾部线性收窄，确保与子弹本体平滑衔接
        const sizeRatio = 1.6 - k * 0.48;  // 1.6 → 0.64（3个点线性收窄）
        this.bulletTrailDots.push({
          x: x + tx * offset,
          y: y + ty * offset,
          r, g, b,
          t: 0.14, maxT: 0.14,           // 单颗拖尾点寿命 0.14s（减半）
          size: radius * sizeRatio,
        });
      }
    }

    // 2) 更新所有拖尾点：扣减寿命，过滤过期
    this.bulletTrailDots = this.bulletTrailDots
      .map(p => ({ ...p, t: p.t - dtFrame }))
      .filter(p => p.t > 0);

    // 3) 绘制所有拖尾点（lighter 叠加发光，形成连续流体光带）
    ctx.save();
    ctx.globalCompositeOperation = 'lighter';
    for (const p of this.bulletTrailDots) {
      const fade = p.t / p.maxT;          // 1 → 0
      const alpha = fade * 0.55;
      const size  = p.size * (0.3 + fade * 0.7);
      ctx.beginPath();
      ctx.arc(p.x, p.y, size, 0, Math.PI * 2);
      ctx.fillStyle = `rgba(${p.r},${p.g},${p.b},${alpha})`;
      ctx.fill();
    }
    ctx.restore();
  }

  // 函数功能：绘制子弹本体，Strong/Extra 追加火焰环与高光
  // 参数：ctx — 画布上下文
  // 参数：cmd — 子弹渲染命令
  // 返回值：无
  private drawBullet(ctx: CanvasRenderingContext2D, cmd: RenderCommand): void {
    const { x, y, radius, r, g, b, a, bullet_strength } = cmd;

    // Strong(2) / ExtraStrong(3) 专用：外层夸张火焰环
    // 比普通子弹多：1) 更粗的径向渐变光晕  2) 8瓣火焰舌  3) 元素色外描边
    if (bullet_strength >= 2) {
      // 使用加色混合（lighter）让多层火焰叠加后更亮、更有发光感
      const prevComposite = ctx.globalCompositeOperation;
      ctx.globalCompositeOperation = 'lighter';

      // 1) 超大外层光晕（加亮 alpha）
      const bigGlow = ctx.createRadialGradient(x, y, 0, x, y, radius + 20);
      bigGlow.addColorStop(0,    `rgba(${r},${g},${b},0.90)`);
      bigGlow.addColorStop(0.30, `rgba(${r},${g},${b},0.55)`);
      bigGlow.addColorStop(0.65, `rgba(${r},${g},${b},0.25)`);
      bigGlow.addColorStop(1,    `rgba(${r},${g},${b},0)`);
      ctx.fillStyle = bigGlow;
      ctx.beginPath();
      ctx.arc(x, y, radius + 20, 0, Math.PI * 2);
      ctx.fill();

      // 2) 8 瓣火焰舌（锯齿环绕，视觉上像燃烧的火焰星芒）
      const tongues = 8;
      const innerR = radius + 5;
      const outerR = radius + 15;
      const phase = ((x * 0.13 + y * 0.07) % (Math.PI * 2));
      ctx.beginPath();
      for (let i = 0; i < tongues * 2; i++) {
        const ang = phase + (i * Math.PI) / tongues;
        const rr  = (i % 2 === 0) ? outerR : innerR;
        const px  = x + Math.cos(ang) * rr;
        const py  = y + Math.sin(ang) * rr;
        if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.closePath();
      const flameGrad = ctx.createRadialGradient(x, y, radius, x, y, outerR);
      flameGrad.addColorStop(0, `rgba(${r},${g},${b},0.90)`);
      flameGrad.addColorStop(1, `rgba(${r},${g},${b},0)`);
      ctx.fillStyle = flameGrad;
      ctx.fill();

      // 恢复默认混合模式，避免影响核心绘制
      ctx.globalCompositeOperation = prevComposite;

      // 3) 元素色外描边（亮边+加粗，不使用 lighter 以免过曝）
      ctx.beginPath();
      ctx.arc(x, y, radius + 3, 0, Math.PI * 2);
      ctx.strokeStyle = `rgba(${r},${g},${b},1.0)`;
      ctx.lineWidth = 3;
      ctx.stroke();
    }

    // 所有子弹共通：基础光晕 + 核心圆
    const grad = ctx.createRadialGradient(x, y, 0, x, y, radius + 6);
    grad.addColorStop(0,   `rgba(${r},${g},${b},220)`);
    grad.addColorStop(0.6, `rgba(${r},${g},${b},140)`);
    grad.addColorStop(1,   'rgba(100,180,255,0)');
    ctx.fillStyle = grad;
    ctx.beginPath();
    ctx.arc(x, y, radius + 6, 0, Math.PI * 2);
    ctx.fill();

    ctx.beginPath();
    ctx.arc(x, y, radius, 0, Math.PI * 2);
    ctx.fillStyle = `rgba(${r},${g},${b},${a / 255})`;
    ctx.fill();

    // Strong：核心白色高光点（更亮更大）
    if (bullet_strength >= 2) {
      ctx.beginPath();
      ctx.arc(x, y, radius * 0.42, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(255,255,255,0.85)';
      ctx.fill();
    }
  }

  // 函数功能：绘制左侧“数字键 ↔ 元素”映射面板并高亮当前元素
  // 参数：ctx — 画布上下文
  // 返回值：无
  private drawUI(ctx: CanvasRenderingContext2D): void {
    // 左侧：数字键 ↔ 元素映射面板
    const panelX = 18;                // 面板左上 X
    const panelY = 18;                // 面板左上 Y
    const rowH = 28;                  // 每行高度
    const entries: Array<{ key: string; elem: ElementType }> = [
      { key: '1', elem: ElementType.Pyro    },
      { key: '2', elem: ElementType.Hydro   },
      { key: '3', elem: ElementType.Electro },
      { key: '4', elem: ElementType.Cryo    },
      { key: '5', elem: ElementType.Anemo   },
      { key: '6', elem: ElementType.Geo     },
    ];

    ctx.font = '14px monospace';
    ctx.textBaseline = 'middle'; // 统一以行中线为基准，避免数字/横线/文字基线错位
    for (let i = 0; i < entries.length; i++) {
      const { key, elem } = entries[i];
      const centerY = panelY + i * rowH + rowH / 2; // 每行垂直中心
      const rowW = 142;
      const name = ELEMENT_NAMES[elem] || '';
      const color = ELEMENT_COLORS[elem] || '#888';

      if (elem === this.currentElem) {
        const rectH = rowH - 2;
        ctx.fillStyle = 'rgba(255,255,255,0.08)';
        ctx.fillRect(panelX, centerY - rectH / 2, rowW, rectH);
        ctx.strokeStyle = '#ffffff';
        ctx.lineWidth = 2;
        ctx.strokeRect(panelX, centerY - rectH / 2, rowW, rectH);
      }

      ctx.fillStyle = '#ffffff';
      ctx.textAlign = 'left';
      ctx.fillText(key, panelX + 8, centerY);

      ctx.fillStyle = 'rgba(255,255,255,0.4)';
      ctx.fillText('-', panelX + 28, centerY);

      const sqX = panelX + 44;
      const sqSize = 14;
      ctx.fillStyle = color;
      ctx.fillRect(sqX, centerY - sqSize / 2, sqSize, sqSize);
      ctx.strokeStyle = 'rgba(255,255,255,0.5)';
      ctx.lineWidth = 1;
      ctx.strokeRect(sqX, centerY - sqSize / 2, sqSize, sqSize);

      ctx.fillStyle = color;
      ctx.fillText(name, panelX + 68, centerY);
    }
  }

  // 函数功能：把不可通行网格标红（<0=墙/膨胀带/边界，0=可通行；墙体随后自身覆盖）
  // 参数：ctx — 画布上下文
  // 参数：costmap — 长度为 PATH_GRID_W×PATH_GRID_H 的网格掩码
  // 返回值：无
  private drawCostmap(ctx: CanvasRenderingContext2D, costmap: Float32Array): void {
    const cellSize = PATH_CELL_SIZE;
    const W = PATH_GRID_W;

    ctx.fillStyle = 'rgba(255, 60, 60, 0.32)';
    for (let cy = 0; cy < PATH_GRID_H; cy++) {
      for (let cx = 0; cx < W; cx++) {
        if (costmap[cy * W + cx] < 0) {
          ctx.fillRect(cx * cellSize, cy * cellSize, cellSize, cellSize);
        }
      }
    }
  }

  // 函数功能：绘制 Boss A* 调试路径（黄色虚线 + waypoint 圆点 + 终点高亮）
  // 参数：ctx — 画布上下文
  // 参数：path — 世界坐标 waypoint 数组
  // 返回值：无
  private drawBossPath(ctx: CanvasRenderingContext2D, path: Array<{ x: number; y: number }>): void {
    ctx.save();

    // 路径线：黄色虚线
    ctx.strokeStyle = '#ffeb3b';
    ctx.lineWidth = 2;
    ctx.setLineDash([8, 6]);
    ctx.beginPath();
    ctx.moveTo(path[0].x, path[0].y);
    for (let i = 1; i < path.length; i++) {
      ctx.lineTo(path[i].x, path[i].y);
    }
    ctx.stroke();
    ctx.setLineDash([]);

    // waypoint 圆点（跳过起点，只画中间点和终点）
    for (let i = 1; i < path.length; i++) {
      const p = path[i];
      ctx.beginPath();
      ctx.arc(p.x, p.y, 4, 0, Math.PI * 2);
      ctx.fillStyle = i === path.length - 1 ? '#4ade80' : '#ffeb3b';
      ctx.fill();
      ctx.strokeStyle = 'rgba(0,0,0,0.7)';
      ctx.lineWidth = 1;
      ctx.stroke();
    }

    ctx.restore();
  }
}