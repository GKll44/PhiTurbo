// ============================================================
// official_parser.h
// ============================================================
#pragma once

#include "chart_parser.h"
#include <string>

// 从官方 JSON 字符串解析（不涉及 info.txt）
bool parseOfficialChartFromString(const std::string& jsonStr, Chart& outChart);

// 64 位安全的整文件读取，official / pec 解析器共用
bool readChartFileToString(const std::string& path, std::string& out);

// 从官方 JSON 文件解析（不涉及 info.txt）
bool parseOfficialChartFromFile(const std::string& jsonPath, Chart& outChart);

// 从目录加载：自动查找清单（info.yml 优先，其次旧版 info.txt）与谱面正文
//   - 清单给了正文文件名（chart / Chart）则直接用它
//   - 否则若 info 有 songPath，用其基名匹配 JSON
//   - 再否则取目录内第一个 .json
//   - 清单的 meta 会合并进 outChart.meta（清单优先）
bool parseOfficialChartFromDirectory(const std::string& dir, Chart& outChart);
