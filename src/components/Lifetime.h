#pragma once

// Lifetime —— 临时实体（目前仅子弹）的存活计时，由 LifetimeSystem 每帧扣减，<= 0 销毁。
struct Lifetime {
    float remaining = 0.0f;  //剩余存活时间（秒），<= 0 时销毁
};
