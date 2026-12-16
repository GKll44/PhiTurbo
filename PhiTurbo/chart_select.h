#pragma once

#include "chart_parser.h"
#include <vector>
#include <string>

// ============================================================
// 谱面包信息
// ============================================================
struct ChartPack {
    std::string directory;
    std::string displayName;
    std::string levelText;
    std::string composer;
    std::string charter;
    ChartMeta meta;
    bool hasInfoFile = false;
    bool hasJsonFile = false;
    bool hasAudio = false;
};

// 列表项常量
const float ITEM_HEIGHT_PX = 80.0f;
const float ITEM_MARGIN_PX = 10.0f;

// ============================================================
// 谱面扫描器
// ============================================================

bool scanChartPacks(std::vector<ChartPack>& outPacks);
int getChartPackCount();
const ChartPack* getChartPack(int index);
bool loadChart(int packIndex, Chart& outChart);
std::string getSelectedAudioPath(int packIndex);
std::string getSelectedBackgroundPath(int packIndex);

// ============================================================
// 渲染与输入
// ============================================================

void renderChartSelect(int selectedIndex, float scrollOffset);
int handleChartSelectMouse(double mouseX, double mouseY, bool clicked,
                           int currentSelection, float& outScrollOffset);
