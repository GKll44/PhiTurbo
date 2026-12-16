#pragma once

#include <string>

// ============================================================
// Phira 资源包（respack）
// ============================================================

struct ResourcePackInfo {
    std::string name        = "Default";
    std::string author      = "Mivik & MisaLiu";
    std::string description;

    int   hitFxCols        = 6;        // hitFx: [列, 行]
    int   hitFxRows        = 5;
    int   holdAtlasTail    = 50;       // holdAtlas: [尾部像素, 头部像素]
    int   holdAtlasHead    = 50;
    int   holdAtlasMHTail  = 98;       // holdAtlasMH
    int   holdAtlasMHHead  = 98;

    float hitFxDuration    = 0.5f;
    float hitFxScale       = 1.0f;
    bool  hitFxRotate      = false;
    bool  hitFxTinted      = true;
    bool  hideParticles    = false;
    bool  holdKeepHead     = false;
    bool  holdRepeat       = false;
    bool  holdCompact      = false;

    unsigned int colorPerfect = 0xe1ffec9f;   // ARGB
    unsigned int colorGood    = 0xebb4e1ff;
};

extern ResourcePackInfo g_resourcePack;
extern std::string g_resourcePackDir;   // 空 = 使用内置 assets/

// 解压 zip 到 resourcepack/ 并解析 info.yml；成功后才替换当前资源包
bool resourcePackLoad(const std::string& zipPath);

// 启动时调用：读取上次选择的 zip；没有则尝试 assets/info.yml 覆盖内置默认
void resourcePackLoadSaved();

// 记住 / 忘掉 zip 路径（存 resourcepack.txt）
void resourcePackSave(const std::string& zipPath);
void resourcePackClearSaved();

// 包内文件存在则返回完整路径，否则返回空串
std::string resourcePackFile(const char* fileName);

// 包内贴图优先，缺失时用 fallback（内置 assets 路径）
std::string resourcePackTexture(const char* fileName, const char* fallback);

int resourcePackFxFrames();

// ARGB/RGB 解成 0..1；大于 0xFFFFFF 按 ARGB，否则按 RGB
void resourcePackColorPerfect(float& r, float& g, float& b);
void resourcePackColorGood(float& r, float& g, float& b);
// 打击特效默认色：hitFxTinted 时取 colorPerfect，否则白色
void resourcePackFxColor(float& r, float& g, float& b);
