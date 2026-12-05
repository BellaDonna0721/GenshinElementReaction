#pragma once
#include "../components/singletonComponents/GameState.h"
#include <string>

// BuffRegistry —— 增益注册表（纯静态查表，无状态）：集中存放增益名称/描述/数值。
// 新增增益：BuffType 加枚举项 + BuffRegistry.cpp 的 s_table 加一行，顺序须与枚举严格一致。

struct BuffInfo {
    BuffType    type;
    const char* name;        // 显示名称
    const char* description; // 显示描述
    float       value;       // 数值参数（倍率或固定值，语义由 type 决定）
};

class BuffRegistry {
public:
    // 函数功能：按类型查增益元数据
    // 参数：type — 增益类型
    // 返回值：对应增益信息的静态引用
    static const BuffInfo& get(BuffType type);

    // 增益总数（等于 BuffType::Count）
    static constexpr int count() { return static_cast<int>(BuffType::Count); }

private:
    static const BuffInfo s_table[static_cast<int>(BuffType::Count)];
};
