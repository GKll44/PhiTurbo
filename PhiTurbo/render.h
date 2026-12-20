#pragma once

#include <vector>
#include <string>
#include "game.h"

// ============================================================
// FontAtlas 结构前置声明
// ============================================================

struct FontAtlas;

// UTF-8 字体图集（支持中文）
struct UTF8FontAtlas {
    GLuint texture;
    std::vector<UTF8CharInfo> chars;
    float size;
    float ascent;      // baseline 到字体顶部（像素，正）
    float descent;     // baseline 到字体底部（像素，负）
    int atlasWidth;
    int atlasHeight;
};

// ============================================================
// 纹理加载
// ============================================================

GLuint loadTexture(const char* path, int* outW = nullptr, int* outH = nullptr);
GLuint getNoteTexture(int type, bool isMulti = false);
void getNoteTextureSize(int type, bool isMulti, int* outW, int* outH);
bool initNoteTextureAtlas();
void cleanupNoteTextureAtlas();

// 资源包贴图：启动时加载 / 切换资源包后重载（会先删掉旧贴图与图集）
void loadResourcePackTextures();
void reloadResourcePackTextures();
void cleanupResourcePackTextures();

// ============================================================
// 字体系统
// ============================================================

bool initFont();
void rebuildFontAtlases();
void cleanupFont();
float getTextWidth(const char* text, float fontSize);
void renderText(const char* text, float screenX, float screenY, float fontSize,
                float stretchX = 1.0f, float stretchY = 1.0f);
// stretchX/Y 只作用于几何（图集仍按 fontSize 缓存，字号变化会疯狂重建）
void renderUTF8Text(const char* text, float screenX, float screenY, float fontSize,
                    float stretchX = 1.0f, float stretchY = 1.0f);
float getUTF8TextWidth(const char* text, float fontSize, float stretchX = 1.0f);
void renderUI();

// 换谱面时预热 UTF-8 图集：图集只按建图那串字收集码点，否则后续汉字会被静默跳过
void primeUTF8TextAtlas(float fontSize, const char* sampleText);

// RPE 贴图判定线的图片根目录（谱面包解压目录）；换谱面时调用，会丢弃贴图缓存
void setChartTextureRoot(const char* dir);

// ============================================================
// 界面渲染
// ============================================================

void renderStartScreen();

// 开始界面音量滑动条：按下落在轨道上则取值并开始拖动，返回 true = 该次点击已消费
bool startScreenSliderPress(double mx, double my);

// 开始界面勾选框：按下落在方框或标签上则切换该项，返回 true = 该次点击已消费
bool startScreenCheckPress(double mx, double my);

// 开始界面右上角资源包按钮：命中返回 true（调用方负责弹文件框并重载）
bool startScreenResourcePackPress(double mx, double my);

// ---- 开始界面玩家信息条（名字 / 课题模式等级 / RKS 隐形输入框 + 头像按钮）----
enum StartPlayerHit {
    START_PLAYER_NONE = 0,   // 点不在玩家信息面板里
    START_PLAYER_HANDLED,    // 命中输入框或滑动条，点击已消费
    START_PLAYER_AVATAR      // 点了头像 → 调用方弹选图框
};
StartPlayerHit startScreenPlayerPress(double mx, double my);
void startScreenPlayerChar(unsigned int codepoint);   // 键盘 char 回调转发
void startScreenPlayerKey(int key, int action);       // 键盘 key 回调转发（退格 / 回车）
std::string startScreenPlayerEditText();              // 当前编辑缓冲（移动端输入法初值）
bool startScreenPlayerTextFocused();
void startScreenPlayerBlurText();

// ---- 选谱后的预览：保持开始界面，顶部叠加歌名 / 难度两行，
//      右下角 Start 用贴图，加载完成后以 easeOutSine 从右侧划入 ----
enum StartPreviewHit {
    START_PREVIEW_UI = 0,    // 没点在 Start 上（含淡入 / 划入未完成），交给开始界面原有逻辑
    START_PREVIEW_START      // 点了 Start → 调用方接着解析谱面正文
};
void startScreenBeginPreview(const char* chartName, const char* difficulty);
void startScreenExitPreview();
bool startScreenPreviewActive();
void startScreenPreviewUpdate(float deltaTime);
StartPreviewHit startScreenPreviewPress(double mx, double my);
void renderChartPreviewScreen();

void renderChartSelect(int selectedIndex, float scrollOffset);
int handleChartSelectMouse(double mouseX, double mouseY, bool clicked,
                           int currentSelection, float& outScrollOffset);
FontAtlas* getFontAtlas(float fontSize);
bool isPauseButtonAt(float x, float y);


// 暂停 & 倒计时（合并到一层遮罩，使用 pauseOverlayAlpha / pauseBlurAmount 过渡）
void renderPauseOverlay();

// 全屏黑场遮罩，不透明度取 game.h 的 screenFadeAlpha；必须在所有内容之后绘制
void renderScreenFadeOverlay();

// 演奏区左右黑条：曲绘之后、判定线/音符之前绘制
void renderPlayfieldBars();

// 场景捕获（暂停时把整个画面抓进 FBO，模糊后回绘）
bool beginSceneCapture();
void endSceneCaptureAndRender(float blurAmount);
void cleanupSceneCapture();

// ============================================================
// 游戏画面渲染
// ============================================================

void renderBackground();
// bgTexture 更新后调用：按 COVER_BLUR_* 生成模糊小图（旧图一并释放）
void rebuildBackgroundBlurTexture();
void cleanupBackgroundBlur();
void renderBlurredFullscreenBackground(float alpha = 1.0f, float dimAlpha = 0.0f);
void renderJudgeLines();
void renderNotes();
void renderHitEffects();
void cleanupHitEffects();

void renderTextEvents();  // 在 renderHitEffects() 声明附近添加

// ============================================================
// 辅助函数
// ============================================================

void initHitEffects(int reserveCount = 64);

// 清除所有残留打击特效（重开谱面 / 进入游戏时调用，不改变容器大小）
void clearHitEffects();
void intToString(int value, char* out, int maxLen);

// 噪域（BlockArea）渲染：实现已拆到 block_area_render.cpp。
// 这里包含其头文件，调用方（PhiTurbo.cpp）继续 include render.h 即可。
#include "block_area_render.h"

// extra.json 全屏特效
// begin 在清屏处接管帧；step 在音符/文字之后解析并跑非 global 特效；
// end 在 HUD 与噪域 Active 层之后跑 global 特效并回绘后缓冲。
bool beginExtraEffectFrame();
void stepExtraStage1();
void endExtraEffectFrame(float blurAmount);
void clearExtraEffectPrograms();  // 换谱面时丢弃随谱面的着色器
