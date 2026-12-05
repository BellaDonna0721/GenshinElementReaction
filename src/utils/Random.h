#pragma once
#include <random>
#include <chrono>
#include <cstdint>

// game_random —— 全局随机数工具（thread_local mt19937，每次运行随机播种）。
// 注意：WASM 开启 ALLOW_MEMORY_GROWTH 后堆是 resizable 的，不能用 std::random_device
// （其底层 crypto.getRandomValues 会抛 TypeError），故改用高精度时钟播种。
namespace game_random {

// 计算一个每次运行都不同的 32 位种子（取当前纳秒时间戳，高/低 32 位异或折叠）
inline std::uint32_t make_seed() {
    const auto ns = std::chrono::high_resolution_clock::now().time_since_epoch();
    const std::uint64_t ticks = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(ns).count());
    return static_cast<std::uint32_t>(ticks ^ (ticks >> 32));
}

// 全局引擎：thread_local，首次调用用 make_seed() 播种，之后复用
inline std::mt19937& engine() {
    static thread_local std::mt19937 rng(make_seed());
    return rng;
}

// [lo, hi) 均匀浮点
inline float range(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(engine());
}

// [lo, hi] 闭区间均匀整数
inline int range_int(int lo, int hi) {
    return std::uniform_int_distribution<int>(lo, hi)(engine());
}

}  // namespace game_random
