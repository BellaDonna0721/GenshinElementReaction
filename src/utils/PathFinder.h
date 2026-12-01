#pragma once
#include "../gameplay/LevelConfig.h"
#include "GameConfig.h"
#include <vector>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <queue>

// =====================================================================
//  PathFinder —— A* 路径规划
//
//  核心设计：
//    · 几何膨胀建网格：cell 中心到任一墙体 AABB 的距离 < PATH_AGENT_CLEARANCE
//      即标记不可通行。等价于把墙体按 agent 半径做 Minkowski 膨胀后再栅格化，
//      路径中心线恒有 radius 净空，直线段可贴墙且不穿模，运行时无需碰撞兜底。
//    · 对角规则：No corner cut（两侧正交都可通行才允许）。
//    · 路径简化：LOS 拉直可直达的中间点，保留方向变化的拐角。
//      LOS 用连续几何净空校验（点到墙 AABB / 边界的真实距离 ≥ clearance），
//      而非离散 cell 采样，避免拉直线段切墙穿墙。
//    · 起点/终点若落在不可通行格，取周围 8 邻域欧式最近的可通行格，
//      避免重算时航点指到身后造成前进-回拉抖动。
// =====================================================================

namespace PathFinder {

// === 网格 ===
// true = 可通行，false = 墙 / 边界
inline std::vector<std::vector<bool>> grid;

// 墙体 AABB 列表（build_grid 时保存，供几何净空校验复用，避免只依赖离散 grid）
inline std::vector<WallDef> g_walls;

// 几何辅助函数前向声明
inline float point_rect_dist_sq(float px, float py, float rx, float ry, float hw, float hh);
inline bool  point_in_world(float px, float py);
inline bool  point_inside_wall(float px, float py);
inline float point_clearance_sq(float px, float py);

inline void ensure_size() {
    grid.resize(GameConfig::PATH_GRID_H);
    for (auto& row : grid) row.assign(GameConfig::PATH_GRID_W, false);
}

// 世界坐标 → cell 坐标
inline int world_to_cell(float v) {
    int c = static_cast<int>(v / GameConfig::PATH_CELL_SIZE);
    if (c < 0) c = 0;
    if (c >= GameConfig::PATH_GRID_W) c = GameConfig::PATH_GRID_W - 1;
    return c;
}

// cell 坐标 → 该 cell 中心的世界像素坐标（x/y 同公式）
inline float cell_center(int c) {
    return c * GameConfig::PATH_CELL_SIZE + GameConfig::PATH_CELL_SIZE * 0.5f;
}

// 线段连线是否全程拥有足够几何净空（连续采样，1px 步长）。
// 用点到墙体 AABB / 世界边界的真实最近距离判定，替代离散 cell 采样——
// 离散采样会把"穿入墙实体"和"落在膨胀带"混为一谈（grid 中都是 false），
// 导致 find_reachable 误选墙对面的起点、路径简化拉直穿墙。几何版显式区分：
//   · 穿入墙实体 / 出界 —— 任何情况都不可走；
//   · 膨胀带（墙外 0~clearance）—— allow_blocked_start 时起点侧容忍。
// 参数：
//   x0, y0             — 输入：线段起点世界坐标（通常是实体当前位置，可能落在膨胀带内）。
//   x1, y1             — 输入：线段终点世界坐标（通常是候选 cell 的中心）。
//   allow_blocked_start — 输入：是否容忍起点侧连续处于膨胀带。
//                          true = 跳过起点侧的膨胀带采样，进入净空充足区后才开始严格校验；
//                          false（默认）= 起点就必须净空充足，全程严格校验。
// 返回：线段从进入净空充足区起全程可走返回 true；全程没进入过或中途被挡返回 false。
inline bool segment_walkable(float x0, float y0, float x1, float y1,
                             bool allow_blocked_start = false) {
    const float clear_sq = GameConfig::PATH_AGENT_CLEARANCE * GameConfig::PATH_AGENT_CLEARANCE;
    const float step = 1.0f;  // 1px 采样，保证几何精度
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    int n = std::max(1, static_cast<int>(len / step));
    bool enforcing = !allow_blocked_start;  // 是否已进入净空充足区（开始严格校验）
    for (int i = 0; i <= n; i++) {
        float t = static_cast<float>(i) / static_cast<float>(n);
        float px = x0 + dx * t;
        float py = y0 + dy * t;
        // 出界或穿入墙实体：任何情况都不可走（区别于膨胀带）
        if (!point_in_world(px, py) || point_inside_wall(px, py)) return false;
        if (point_clearance_sq(px, py) < clear_sq) {
            if (!enforcing) continue;  // 仍在起点侧的膨胀带，跳过
            return false;
        }
        enforcing = true;  // 进入净空充足区
    }
    return enforcing;  // 全程未进入净空充足区视为失败
}

// 点到轴对齐矩形（中心 rx,ry，半宽 hw，半高 hh）的最近距离平方
inline float point_rect_dist_sq(float px, float py, float rx, float ry, float hw, float hh) {
    float cx = px < rx - hw ? rx - hw : (px > rx + hw ? rx + hw : px);
    float cy = py < ry - hh ? ry - hh : (py > ry + hh ? ry + hh : py);
    float dx = px - cx;
    float dy = py - cy;
    return dx * dx + dy * dy;
}

// 函数功能：判断点是否在世界矩形范围内
// 参数：px — 输入：点的世界 x 坐标；py — 输入：点的世界 y 坐标
// 返回值：在 [0,WORLD_W]×[0,WORLD_H] 内返回 true，否则 false
inline bool point_in_world(float px, float py) {
    return px >= 0.0f && px <= GameConfig::WORLD_W &&
           py >= 0.0f && py <= GameConfig::WORLD_H;
}

// 函数功能：判断点是否穿入任一墙体实体内部
// 参数：px — 输入：点的世界 x 坐标；py — 输入：点的世界 y 坐标
// 返回值：落在某堵墙 AABB 内部返回 true，否则 false
inline bool point_inside_wall(float px, float py) {
    for (const auto& wd : g_walls) {
        float hw = wd.w * 0.5f, hh = wd.h * 0.5f;
        if (px >= wd.x - hw && px <= wd.x + hw &&
            py >= wd.y - hh && py <= wd.y + hh) return true;
    }
    return false;
}

// 函数功能：计算点到最近墙体 AABB 表面或世界边界的净空距离平方
// 参数：px — 输入：点的世界 x 坐标；py — 输入：点的世界 y 坐标
// 返回值：到最近障碍（墙表面或世界边界）的距离平方；点在墙内时返回到表面的距离平方（是否穿入由 point_inside_wall 判定）
inline float point_clearance_sq(float px, float py) {
    float min_sq = 1e18f;
    for (const auto& wd : g_walls) {
        float d2 = point_rect_dist_sq(px, py, wd.x, wd.y, wd.w * 0.5f, wd.h * 0.5f);
        if (d2 < min_sq) min_sq = d2;
    }
    float bd;
    bd = px;                       if (bd * bd < min_sq) min_sq = bd * bd;
    bd = GameConfig::WORLD_W - px; if (bd * bd < min_sq) min_sq = bd * bd;
    bd = py;                       if (bd * bd < min_sq) min_sq = bd * bd;
    bd = GameConfig::WORLD_H - py; if (bd * bd < min_sq) min_sq = bd * bd;
    return min_sq;
}

// 构建 grid：按 agent 净空做几何膨胀
//   cell 中心到任一墙体 AABB 的距离 < clearance → 标记不可通行。
//   这等价于把墙体按 clearance 做 Minkowski 膨胀后再栅格化，中心线恒有净空。
inline void build_grid(const std::vector<WallDef>& walls,
                       float clearance = GameConfig::PATH_AGENT_CLEARANCE) {
    ensure_size();
    const int W = GameConfig::PATH_GRID_W;
    const int H = GameConfig::PATH_GRID_H;
    const float half = GameConfig::PATH_CELL_SIZE * 0.5f;
    const float clear_sq = clearance * clearance;

    // 初始全 true（可通行）
    for (auto& row : grid) {
        std::fill(row.begin(), row.end(), true);
    }

    // 几何膨胀：逐 cell 中心判定净空
    for (int cy = 0; cy < H; cy++) {
        for (int cx = 0; cx < W; cx++) {
            float wx = cx * GameConfig::PATH_CELL_SIZE + half;
            float wy = cy * GameConfig::PATH_CELL_SIZE + half;
            for (const auto& wd : walls) {
                if (point_rect_dist_sq(wx, wy, wd.x, wd.y, wd.w * 0.5f, wd.h * 0.5f) < clear_sq) {
                    grid[cy][cx] = false;
                    break;
                }
            }
        }
    }

    // 边界一圈标记 false（MovementSystem 已按半径 clamp，这里保证中心线不贴边）
    for (int cx = 0; cx < W; cx++) {
        grid[0][cx] = false;
        grid[H - 1][cx] = false;
    }
    for (int cy = 0; cy < H; cy++) {
        grid[cy][0] = false;
        grid[cy][W - 1] = false;
    }

    // 保存墙体 AABB
    g_walls = walls;
}

// 从世界坐标 (px,py) 出发，在 (cx,cy) 周围找最近的、可达的可通行 cell。
// 可达 = 从 (px,py) 到该 cell 中心的线段可走（allow_blocked_start：容忍 px,py 自身在膨胀格）。
// 参数：
//   px, py      — 输入：实体当前世界坐标。
//   cx, cy      — 输入/输出：传入为 (px,py) 所在的原始 cell；返回时被改写为找到的最近可达 cell。
//   max_radius  — 输入：搜索半径（单位：格），从 r=0 向外逐层环形扫描 (cx,cy) 的候选 cell；
//                 找到首个含可达格的环即返回该环内欧式最近者（外层环不可能更近），
//                 默认 24（≈600px，覆盖半场 / 深凹槽开口）：clearance(36) > cell(25) 时
//                 膨胀带可厚达 2 格，凹角处 1 格邻域可能全被覆盖；若出生点塞进深凹槽，
//                 开口可能在十几格外，必须扩大半径才搜得到起点。命中即停，正常 1~2 环
//                 就返回，仅被完全包围的死角才会扫满，性能可接受。
// 返回：找到可达 cell 返回 true（结果写入 cx,cy）；邻域内无任何可达 cell 返回 false。
inline bool find_reachable_cell(float px, float py, int& cx, int& cy, int max_radius = 24) {
    const int W = GameConfig::PATH_GRID_W;
    const int H = GameConfig::PATH_GRID_H;

    // 从内向外按环扫描：(px,py) 在中心格内，到第 r 环最近 cell 中心的
    // 欧式距离随 r 单调不减，故首个出现可达格的环里取欧式最近者即为全局最近，
    // 外层环无需再扫。单环内仍要全量取最小（不能命中即返回），保证“最近”语义。

    // 候选格是否可达：可走 + 从 (px,py) 线段可达；命中则按欧式距离更新本环最优。
    int best_cx = -1, best_cy = -1;
    float best_d2 = 1e18f;
    auto try_cell = [&](int dx, int dy) {
        int nx = cx + dx, ny = cy + dy;
        if (nx < 0 || ny < 0 || nx >= W || ny >= H) return;
        if (!grid[ny][nx]) return;
        if (!segment_walkable(px, py, cell_center(nx), cell_center(ny), true)) return;
        float ddx = px - cell_center(nx);
        float ddy = py - cell_center(ny);
        float d2 = ddx * ddx + ddy * ddy;
        if (d2 < best_d2) { best_d2 = d2; best_cx = nx; best_cy = ny; }
    };

    // r=0：原格子本身
    try_cell(0, 0);
    if (best_cx >= 0) { cx = best_cx; cy = best_cy; return true; }

    // r=1..max_radius：逐环扫描，找到首个含可达格的环即返回
    for (int r = 1; r <= max_radius; r++) {
        best_cx = -1; best_cy = -1; best_d2 = 1e18f;

        // 上下边（含角）
        for (int dx = -r; dx <= r; dx++) {
            try_cell(dx, -r);
            try_cell(dx, r);
        }
        // 左右边（不含角，避免与上下边重复）
        for (int dy = -r + 1; dy <= r - 1; dy++) {
            try_cell(-r, dy);
            try_cell(r, dy);
        }

        if (best_cx >= 0) { cx = best_cx; cy = best_cy; return true; }
    }
    return false;
}

// === 几何视线检测 ===
// 两端 cell 中心连线是否全程净空充足（严格，不容忍膨胀带）。
// 替代原 Bresenham 离散采样：Bresenham 只查 cell 中心是否可走，无法保证
// 连线段全程离墙 ≥ clearance，拉直后会在拐角切墙甚至穿薄墙。
// 参数：x0 — 输入：起点 cell x 坐标；y0 — 输入：起点 cell y 坐标；
//       x1 — 输入：终点 cell x 坐标；y1 — 输入：终点 cell y 坐标
// 返回值：连线全程净空 ≥ PATH_AGENT_CLEARANCE 返回 true，否则 false
inline bool has_line_of_sight(int x0, int y0, int x1, int y1) {
    return segment_walkable(cell_center(x0), cell_center(y0),
                            cell_center(x1), cell_center(y1), false);
}

// === A* ===
// 输入：起点/终点世界像素坐标，输出：cell 坐标路径（不含起点，已简化）
inline bool find_path(float sx, float sy, float ex, float ey,
                      std::vector<std::pair<short, short>>& path_out) {
    path_out.clear();

    int scx = world_to_cell(sx);
    int scy = world_to_cell(sy);
    int ecx = world_to_cell(ex);
    int ecy = world_to_cell(ey);

    // 起点/终点落在不可通行格（被墙/膨胀区覆盖）：取从当前位置可达的最近可通行格。
    // 必须 LOS 可达，否则首航点会指向墙对面，实体反复撞墙卡死。
    if (!find_reachable_cell(sx, sy, scx, scy)) return false;
    if (!find_reachable_cell(ex, ey, ecx, ecy)) return false;

    if (scx == ecx && scy == ecy) return true;

    const int W = GameConfig::PATH_GRID_W;
    const int H = GameConfig::PATH_GRID_H;
    const int N = W * H;

    std::vector<float> g(N, 1e9f);
    std::vector<short> parent(N, -1);
    g[scy * W + scx] = 0.0f;

    // open set：min-heap，(f_score, index)
    // index 为格子索引；f 越小优先级越高（A* 取 f 最小的节点扩展）。
    int ddx = std::abs(ecx - scx), ddy = std::abs(ecy - scy);

    //斜着走代价：sqrt2 * min(ddx, ddy)；剩余直走代价：max(ddx, ddy) - min(ddx, ddy)
    //再相加
    float h0 = std::max(ddx, ddy) + (std::numbers::sqrt2_v<float> - 1.0f) * std::min(ddx, ddy);
    auto cmp = [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
        return a.first > b.first;
    };
    //最小堆
    std::priority_queue<std::pair<float, int>,
                        std::vector<std::pair<float, int>>,
                        decltype(cmp)> open(cmp);
    open.push({h0, scy * W + scx});

    // 已访问格子
    std::vector<bool> closed(N, false);

    // 8 方向
    // 0: 上 1: 右 2: 下 3: 左 4: 右下 5: 左下 6: 右上 7: 左上
    const int dx[8]   = { 0, 1, 0, -1,  1, -1,  1, -1};
    const int dy[8]   = {-1, 0, 1,  0,  1,  1, -1, -1};
    const float cost[8] = {1.0f, 1.0f, 1.0f, 1.0f, std::numbers::sqrt2_v<float>, std::numbers::sqrt2_v<float>, std::numbers::sqrt2_v<float>, std::numbers::sqrt2_v<float>};

    bool found = false;
    while (!open.empty()) {
        float f_u = open.top().first;
        int   u   = open.top().second;
        open.pop();

        if (closed[u]) continue;
        closed[u] = true;

        int ux = u % W, uy = u / W;
        if (ux == ecx && uy == ecy) { 
            found = true; 
            break; 
        }

        float g_u = g[u];
        for (int d = 0; d < 8; d++) {
            //ux、uy为当前取出格子的坐标索引
            //vx、vy为下一个格子的坐标索引（8个邻居）
            int vx = ux + dx[d], vy = uy + dy[d];
            if (vx < 0 || vy < 0 || vx >= W || vy >= H) continue;
            if (!grid[vy][vx]) continue;

            // No corner cut：对角移动两侧正交都可通行才允许
            if (dx[d] != 0 && dy[d] != 0) {
                if (!grid[uy][vx] || !grid[vy][ux]) continue;
            }

            int v = vy * W + vx;
            if (closed[v]) continue;

            float tentative = g_u + cost[d];  // 纯几何代价，无 costmap
            if (tentative < g[v]) {
                g[v] = tentative;
                parent[v] = static_cast<short>(u);
                int ndx = std::abs(ecx - vx), ndy = std::abs(ecy - vy);
                float h = std::max(ndx, ndy) + (std::numbers::sqrt2_v<float> - 1.0f) * std::min(ndx, ndy);
                open.push({tentative + h, v});
            }
        }
    }

    if (!found) return false;

    // 回溯路径
    std::vector<std::pair<short, short>> path_rev;
    int cur = ecy * W + ecx;
    while (cur != -1) {
        path_rev.push_back({static_cast<short>(cur % W), static_cast<short>(cur / W)});
        cur = parent[cur];
    }
    if (path_rev.empty() || path_rev.back().first != scx || path_rev.back().second != scy)
        path_rev.push_back({static_cast<short>(scx), static_cast<short>(scy)});
    std::reverse(path_rev.begin(), path_rev.end());

    // === 路径简化：视线检测 + 方向一致性 ===
    // 规则：能直线看到 AND 方向没变 → 跳过中间点
    // 方向变了（拐角）哪怕能看到也保留
    std::vector<std::pair<short, short>> simplified;
    simplified.push_back(path_rev[0]);
    int i = 0;
    while (i < static_cast<int>(path_rev.size()) - 1) {
        int j = i + 1;
        while (j + 1 < static_cast<int>(path_rev.size()) &&
               has_line_of_sight(path_rev[i].first, path_rev[i].second,
                                 path_rev[j + 1].first, path_rev[j + 1].second)) {
            j++;
        }
        simplified.push_back(path_rev[j]);
        i = j;
    }
    if (simplified.size() > 1) simplified.erase(simplified.begin());

    path_out = std::move(simplified);
    return true;
}

// === 世界坐标转换 + 路径缓存（WASM 导出用）===
struct PathPoint {
    float x, y;
};

inline std::vector<PathPoint> cell_path_to_world(const std::vector<std::pair<short, short>>& cell_path) {
    std::vector<PathPoint> result;
    result.reserve(cell_path.size());
    for (const auto& [cx, cy] : cell_path) {
        result.push_back({
            cx * GameConfig::PATH_CELL_SIZE + GameConfig::PATH_CELL_SIZE * 0.5f,
            cy * GameConfig::PATH_CELL_SIZE + GameConfig::PATH_CELL_SIZE * 0.5f
        });
    }
    return result;
}

}  // namespace PathFinder
