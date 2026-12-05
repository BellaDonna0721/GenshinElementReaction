#pragma once

// ObstacleContact —— 障碍接触反馈（通用，与 AI 行为类型无关）：
// CollisionSystem 写入（撞墙/贴边界/敌人互撞），AI 下一帧消费后清零。
// block_push 契约为各来源单位法向（障碍→自身）的累加，消费方需再归一化；
// 模长只表示多来源同向/反向程度，不代表穿透深度（物理 MTV 在 CollisionSystem 内完成）。
struct ObstacleContact {
    bool  blocked      = false;  // 上一帧被障碍阻挡
    float block_push_x = 0.0f;   // 推开方向 X（单位法向累加，消费时归一化）
    float block_push_y = 0.0f;   // 推开方向 Y（单位法向累加，消费时归一化）
};
