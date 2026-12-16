// ============================================================
// pec_parser.h
// ============================================================
#pragma once

#include "chart_parser.h"
#include <string>

// 从 .pec 文本解析（不涉及 info.txt）
bool parsePecChartFromString(const std::string& text, Chart& outChart);

// 从 .pec 文件解析
bool parsePecChartFromFile(const std::string& pecPath, Chart& outChart);
