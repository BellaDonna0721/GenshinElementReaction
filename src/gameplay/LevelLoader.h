#pragma once
#include "LevelConfig.h"
#include <string>
#include <vector>

// LevelLoader —— 关卡数据的解析、存储与访问：wasm_load_levels 传入 JSON，解析结果存入全局列表供 LevelSystem 读取。
// preset_id 约定：0=火史莱姆，1=水史莱姆，2=冰史莱姆，3=大型雷史莱姆（Boss，高血量/大体型/高攻击），4=雷史莱姆，5=风史莱姆，6=岩史莱姆，7=测试木桩。

// 函数功能：从 JSON 字符串解析关卡列表（归一化坐标换算为像素）
// 参数：text — 关卡 JSON 文本
// 返回值：解析出的关卡列表
std::vector<LevelConfig> parse_levels_json(const std::string& text);

// 函数功能：取当前关卡列表
// 参数：无
// 返回值：全局关卡列表的只读引用
const std::vector<LevelConfig>& get_levels();

// 函数功能：用解析后的关卡列表替换全局数据
// 参数：levels — 新关卡列表
// 返回值：无
void set_levels(std::vector<LevelConfig> levels);
