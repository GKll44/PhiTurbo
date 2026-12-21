#include "result_screen.h"
#include "game.h"
#include "config.h"
#include "render.h"
#include <cstdio>
#include <cmath>
#include <string>

// 纹理资源
// ============================================================================
static GLuint texRankAllPerfect = 0, texRankFullCombo = 0;
static GLuint texRankV = 0, texRankS = 0, texRankA = 0, texRankB = 0, texRankC = 0, texRankF = 0;
static GLuint texPlayer = 0;
static int    texPlayerW = 0, texPlayerH = 0;
static GLuint texChallenge = 0;
static int    texChallengeW = 0, texChallengeH = 0;

static double s_startTime = 0.0;
static bool   s_started   = false;

// 玩家信息直接读 game.h 的全局值（由开始界面玩家信息条写入），不再各写一份

void startResultScreen() { s_startTime = glfwGetTime(); s_started = true; }

void initResultScreen() {
    texRankAllPerfect = loadTexture("assets/UI/allperfect.png");
    texRankFullCombo  = loadTexture("assets/UI/fullcombo.png");
    texRankV = loadTexture("assets/UI/V.png");
    texRankS = loadTexture("assets/UI/S.png");
    texRankA = loadTexture("assets/UI/A.png");
    texRankB = loadTexture("assets/UI/B.png");
    texRankC = loadTexture("assets/UI/C.png");
    texRankF = loadTexture("assets/UI/F.png");

    texPlayer    = loadTexture("assets/player.png",       &texPlayerW,    &texPlayerH);
    texChallenge = loadTexture("assets/UI/challenge.png", &texChallengeW, &texChallengeH);
}

void cleanupResultScreen() {
    if (texRankAllPerfect) glDeleteTextures(1, &texRankAllPerfect);
    if (texRankFullCombo)  glDeleteTextures(1, &texRankFullCombo);
    if (texRankV) glDeleteTextures(1, &texRankV);
    if (texRankS) glDeleteTextures(1, &texRankS);
    if (texRankA) glDeleteTextures(1, &texRankA);
    if (texRankB) glDeleteTextures(1, &texRankB);
    if (texRankC) glDeleteTextures(1, &texRankC);
    if (texRankF) glDeleteTextures(1, &texRankF);
    if (texPlayer)    glDeleteTextures(1, &texPlayer);
    if (texChallenge) glDeleteTextures(1, &texChallenge);
    texRankAllPerfect = texRankFullCombo = 0;
    texRankV = texRankS = texRankA = texRankB = texRankC = texRankF = 0;
    texPlayer = texChallenge = 0;
}

// 世界坐标 helper
//   世界 y 向下：-top 是屏幕顶, +top 是屏幕底
//   1 世界单位 = W/2 屏幕像素
// ============================================================================
struct Rect_ { float x, y, w, h; };

static const float SLOPE = 0.25f;

// W 是"有效布局宽度"（可能被 panelLayoutWidth 封顶），超出的横向空间两边均分，
// 让面板整体居中；投影 / 背景仍用真实窗口宽
static inline float panelOffsetX(float W) { return ((float)windowWidth - W) * 0.5f; }
static inline float W2X(float wx, float W)          { return (wx + 1.0f) * 0.5f * W + panelOffsetX(W); }
static inline float W2Y(float wy, float W, float H) { return 0.5f * H - 0.5f * W * wy; }
static inline float W2S(float wsz, float W)         { return wsz * 0.5f * W; }

//   result.cpp 里 measure() 返回的世界单位宽 = Σ xadvance_px * (size * 0.07 / 64)
//   我们的渲染器要求的像素大小 = 该宽度 * 64 / xadvance_px 换算
//   → fpx = size * 0.035 * W
//   这样渲染出来的字形和 result.cpp 完全同尺度，不再依赖 H 或 uiScale
static inline float resultFontPx(float size, float W) {
    return size * 0.035f * W;
}

// 缓动
// ============================================================================
static inline float ran(float t, float l, float r) {
    if (t <= l) return 0.0f;
    if (t >= r) return 1.0f;
    return (t - l) / (r - l);
}
static inline float easeOutCubic(float t) { float u = 1.0f - t; return u * u * u; }
static inline float easeOutQuart(float t) { float u = 1.0f - t; return u * u * u * u; }
static inline float easeOutQuad (float t) { float u = 1.0f - t; return u * u; }
static inline float easeInQuad  (float t) { return t * t; }

static inline float panelTextAlpha(float now, float panelAnimationEnd,
                                   float fadeDuration, float fadeLeadTime) {
    if (fadeDuration <= 0.0f) return 1.0f;
    const float fadeStart = panelAnimationEnd - fadeLeadTime;
    return easeInQuad(ran(now, fadeStart, fadeStart + fadeDuration));
}

// ============================================================================
// 平行四边形（result.cpp 形状：顶边整体偏移 h*slope）
// ============================================================================
static void drawParaR(float x, float y, float w, float h, float W, float H,
                      float r, float g, float b, float a, float slope) {
    float off = h * slope;
    float x0 = x + off,       y0 = y;
    float x1 = x + w + off,   y1 = y;
    float x2 = x + w,         y2 = y + h;
    float x3 = x,             y3 = y + h;

    float sx0 = W2X(x0, W), sy0 = W2Y(y0, W, H);
    float sx1 = W2X(x1, W), sy1 = W2Y(y1, W, H);
    float sx2 = W2X(x2, W), sy2 = W2Y(y2, W, H);
    float sx3 = W2X(x3, W), sy3 = W2Y(y3, W, H);

    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
        glVertex2f(sx3, sy3);
        glVertex2f(sx2, sy2);
        glVertex2f(sx1, sy1);
        glVertex2f(sx0, sy0);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// 普通矩形 + cover（内容不斜切）
// ============================================================================
static void drawCoverRect(GLuint tex, int texW, int texH,
                          float x, float y, float w, float h,
                          float W, float H, float alpha) {
    if (tex == 0) return;
    float boxAspect = w / h;
    float tAspect   = (texH > 0) ? (float)texW / (float)texH : boxAspect;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    if (tAspect > boxAspect) {
        float fr = boxAspect / tAspect;
        u0 = (1.0f - fr) * 0.5f; u1 = 1.0f - u0;
    } else if (tAspect < boxAspect) {
        float fr = tAspect / boxAspect;
        v0 = (1.0f - fr) * 0.5f; v1 = 1.0f - v0;
    }

    float sx1 = W2X(x, W),       sx2 = W2X(x + w, W);
    float sy_t = W2Y(y, W, H);
    float sy_b = W2Y(y + h, W, H);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
        glTexCoord2f(u0, v1); glVertex2f(sx1, sy_t);
        glTexCoord2f(u1, v1); glVertex2f(sx2, sy_t);
        glTexCoord2f(u1, v0); glVertex2f(sx2, sy_b);
        glTexCoord2f(u0, v0); glVertex2f(sx1, sy_b);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// 纹理矩形裁剪到平行四边形（内容不斜切）—— stencil 版
// ============================================================================
static void drawTextureClippedToPara(GLuint tex, int texW, int texH,
                                     float x, float y, float w, float h,
                                     float W, float H, float alpha) {
    if (tex == 0) return;
    float off = h * SLOPE;

    glEnable(GL_STENCIL_TEST);

    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilMask(0xFF);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    drawParaR(x, y, w, h, W, H, 1, 1, 1, 1, SLOPE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glStencilFunc(GL_EQUAL, 1, 0xFF);
    glStencilMask(0x00);
    drawCoverRect(tex, texW, texH, x, y, w + off, h, W, H, alpha);

    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    glColor4f(1, 1, 1, 1);
}

// 世界坐标矩形贴图（图标用，拉伸填充）
// ============================================================================
static void drawQuadTexWorld(GLuint tex, float x, float y, float w, float h,
                             float W, float H, float a) {
    if (tex == 0) return;
    float sx1 = W2X(x, W), sx2 = W2X(x + w, W);
    float sy_t = W2Y(y, W, H);
    float sy_b = W2Y(y + h, W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1, 1, 1, a);
    glBegin(GL_QUADS);
        glTexCoord2f(0, 1); glVertex2f(sx1, sy_t);
        glTexCoord2f(1, 1); glVertex2f(sx2, sy_t);
        glTexCoord2f(1, 0); glVertex2f(sx2, sy_b);
        glTexCoord2f(0, 0); glVertex2f(sx1, sy_b);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// 文本 helper（世界坐标 + 锚点）
//   anchorX: 0=左, 0.5=中, 1=右
//   anchorY: 0=顶, 0.5=中, 1=底  (世界 y 向下)
//   size 语义与 result.cpp 的 Layout 常量完全一致（用 resultFontPx 换算）
// ============================================================================
static void drawTextAligned(const char* text, float wx, float wy,
                            float anchorX, float anchorY,
                            float size, float W, float H) {
    float fpx = resultFontPx(size, W);
    float tw  = getTextWidth(text, fpx);
    float th  = fpx;
    float px  = W2X(wx, W) - anchorX * tw;
    float py  = W2Y(wy, W, H) + (anchorY - 0.5f) * th;
    renderText(text, px, py, fpx);
}
static void drawUTF8Aligned(const char* text, float wx, float wy,
                            float anchorX, float anchorY,
                            float size, float W, float H) {
    float fpx = resultFontPx(size, W);
    float tw  = getUTF8TextWidth(text, fpx);
    float th  = fpx;
    float px  = W2X(wx, W) - anchorX * tw;
    float py  = W2Y(wy, W, H) + (anchorY - 0.5f) * th;
    renderUTF8Text(text, px, py, fpx);
}

// 供自适应用：返回世界单位宽度
static inline float textWidthWorld(const char* s, float size, float W) {
    float fpx = resultFontPx(size, W);
    return getTextWidth(s, fpx) * 2.0f / W;
}
static inline float utf8TextWidthWorld(const char* s, float size, float W) {
    float fpx = resultFontPx(size, W);
    return getUTF8TextWidth(s, fpx) * 2.0f / W;
}

// Rank 选择
// ============================================================================
static GLuint pickRank() {
    int total = resultData.perfectCount + resultData.goodCount
              + resultData.badCount + resultData.missCount;
    if (total == 0) return texRankF;
    int s = resultData.finalScore;
    if (s >= 1000000) return texRankAllPerfect;
    if (resultData.missCount == 0 && resultData.badCount == 0 && resultData.goodCount > 0)
        return texRankFullCombo;
    if (s >= 960000) return texRankV;
    if (s >= 920000) return texRankS;
    if (s >= 880000) return texRankA;
    if (s >= 820000) return texRankB;
    if (s >= 700000) return texRankC;
    return texRankF;
}

// 布局常量
// ============================================================================
namespace RLayout {
    constexpr float SCREEN_LEFT_PAD  = 0.18f;
    constexpr float SCREEN_RIGHT_PAD = 0.18f;
    constexpr float MID_GAP          = 0.10f;
    constexpr float BLOCK_W =
        (2.0f - SCREEN_LEFT_PAD - SCREEN_RIGHT_PAD - MID_GAP) * 0.5f;

    constexpr float ILLUS_X = -1.0f + SCREEN_LEFT_PAD;
    constexpr float ILLUS_Y = -0.35f;
    constexpr float ILLUS_W = BLOCK_W;
    constexpr float ILLUS_H =  0.65f;

    constexpr float ILLUS_SHADOW_H     = 0.24f;
    constexpr float ILLUS_SHADOW_ALPHA = 0.70f;
    constexpr float ILLUS_SHADOW_POW   = 2.20f;
    constexpr int   ILLUS_SHADOW_LAYER = 64;

    constexpr float LEVEL_RIGHT_PAD  = 0.01f;
    constexpr float LEVEL_BOTTOM_PAD = 1.0f / 20.0f;
    constexpr float LEVEL_FONT_SZ    = 0.46f;

    constexpr float NAME_LEFT_PAD    = 0.05f;
    constexpr float NAME_BOTTOM_PAD  = 1.0f / 20.0f;
    constexpr float NAME_MAX_FONT_SZ = 0.70f;
    constexpr float NAME_MIN_GAP     = 0.02f;

    constexpr float MAIN_LEFT_X  = ILLUS_X + ILLUS_W + MID_GAP;
    constexpr float MAIN_TOP_Y   = 0.0f;
    constexpr float MAIN_H_RATIO = 0.50f;

    constexpr float MAIN_PAD_X          = 0.06f;
    constexpr float MAIN_PAD_BOTTOM     = 0.035f;
    constexpr float MAIN_STATUS_SZ      = 0.34f;
    constexpr float MAIN_SCORE_SZ       = 1.2f;
    constexpr float MAIN_LINE_GAP       = 0.000f;
    constexpr float MAIN_ICON_H_RATIO   = 0.8f;
    constexpr float MAIN_ICON_RIGHT_PAD = -0.1f;
    constexpr float MAIN_ICON_Y_RATIO   = 0.9f;
    constexpr float MAIN_MOVE_OFFSET    = -0.40f;
    constexpr float T_MAIN_OFFSET_A     = 0.00f;
    constexpr float T_MAIN_OFFSET_B     = 0.60f;

    constexpr float STAT_ROW_GAP     = 1.0f;
    constexpr int   STAT_ROWS        = 3;
    constexpr float STAT_LABEL_SZ    = 0.34f;
    constexpr float STAT_VALUE_SZ    = 0.80f;
    constexpr float STAT_LABEL_PAD_B = 0.025f;
    constexpr float STAT_VALUE_GAP   = 0.001f;
    constexpr float STAT_ROW_H =
        (1.0f - MAIN_H_RATIO) / (2.0f * STAT_ROWS + 2.0f * STAT_ROW_GAP);

    constexpr float JUDGE_LABEL_SZ     = 0.26f;
    constexpr float JUDGE_COUNT_SZ     = 0.66f;
    constexpr float JUDGE_LABEL_PAD_B  = 0.023f;
    constexpr float JUDGE_COUNT_GAP    = 0.003f;
    constexpr float JUDGE_POS_PERFECT  = 0.12f;
    constexpr float JUDGE_POS_GOOD     = 0.3f;
    constexpr float JUDGE_POS_BAD      = 0.45f;
    constexpr float JUDGE_POS_MISS     = 0.6f;
    constexpr float JUDGE_POS_EL_LABEL = 0.72f;
    constexpr float JUDGE_POS_EL_VALUE = 0.94f;
    constexpr float JUDGE_EL_LABEL_SZ  = 0.40f;
    constexpr float JUDGE_EL_VALUE_SZ  = 0.40f;
    constexpr float JUDGE_EL_Y_OFFSET  = 0.0015f;

    constexpr float BTN_W          = 0.15f;
    constexpr float BTN_H          = 0.10f;
    constexpr float BTN_EDGE_Y     = 0.02f;
    constexpr float BTN_STRIPE_W   = 0.10f;
    constexpr float BTN_ICON_RATIO = 0.5f;
    constexpr float BTN_SLIDE_DIST = 0.30f;

    constexpr float PINFO_RIGHT_GAP    = 0.29f;
    constexpr float PINFO_TOP_GAP      = 0.028f;
    constexpr float PINFO_W            = 0.34f;
    constexpr float PINFO_H            = 0.106f;
    constexpr float PINFO_RKS_OFFSET_X = 0.15f;
    constexpr float PINFO_RKS_OFFSET_Y = 0.008f;
    constexpr float PINFO_RKS_W        = 0.135f;
    constexpr float PINFO_RKS_H        = 0.036f;
    constexpr float PINFO_RKS_FONT_SZ  = 0.445f;
    constexpr float PINFO_AVATAR_CX    = 0.76f;
    constexpr float PINFO_AVATAR_BOX   = 0.192f;
    constexpr float PINFO_AVATAR_MAX_H = 0.122f;
    constexpr float PINFO_NAME_SZ      = 0.55f;
    constexpr float PINFO_NAME_GAP     = 0.036f;
    constexpr float CHALLENGE_W        = 0.096f;
    constexpr float CHALLENGE_H        = 0.05f;
    constexpr float CHALLENGE_CX       = 0.926f;
    constexpr float CHALLENGE_CY_OFF   = -0.021f;

    constexpr float TEXT_FADE_DURATION = 0.4f;
    constexpr float TEXT_FADE_LEAD_TIME = 0.6f;

    constexpr float T_ILLUS_IN_A = 0.00f, T_ILLUS_IN_B = 1.30f;
    constexpr float T_MAIN_IN_A  = 0.00f, T_MAIN_IN_B  = 1.30f;
    constexpr float T_STAT_IN_A  = 0.40f, T_STAT_IN_B  = 1.50f;
    constexpr float T_JUDGE_IN_A = 0.25f, T_JUDGE_IN_B = 2.00f;
    constexpr float T_ICON_IN_A  = 1.70f, T_ICON_IN_B  = 2.30f;
    constexpr float T_PINFO_IN_A = 0.63f, T_PINFO_IN_B = 1.10f;
    constexpr float T_BTN_IN_A   = 0.40f, T_BTN_IN_B  = 1.10f;
}

// 底部按钮几何
//   渲染与点击检测共用同一份坐标，避免两处各写一遍导致漂移
//   世界坐标：y 向下；按钮是平行四边形，某一行的左边缘 = x + (底 - y) * slope
// ============================================================================
struct BtnRect_ { float x, y, w, h; };

static BtnRect_ resultRetryRect(float top) {
    using namespace RLayout;
    return BtnRect_{ -1.0f - BTN_H * SLOPE,
                     -top + BTN_EDGE_Y,
                     BTN_W, BTN_H };
}

static BtnRect_ resultProceedRect(float top) {
    using namespace RLayout;
    return BtnRect_{ 1.0f - BTN_H * SLOPE - BTN_W + 0.03f,
                     top - BTN_EDGE_Y - BTN_H,
                     BTN_W, BTN_H };
}

// 点是否落在平行四边形按钮内（含斜切，顶边右移 h * slope）
static bool resultBtnContains(const BtnRect_& r, float wx, float wy) {
    if (wy < r.y || wy > r.y + r.h) return false;
    float off = (r.y + r.h - wy) * SLOPE;
    return (wx >= r.x + off && wx <= r.x + off + r.w);
}

// 结算界面主渲染
// ============================================================================
void renderResultScreen() {
    if (!s_started) startResultScreen();
    const float FW  = (float)windowWidth;   // 投影 / 全屏背景用真实窗口宽
    const float H   = (float)windowHeight;
    const float W   = panelLayoutWidth(FW, H);   // 布局用封顶后的有效宽
    const float top = H / W;
    // 贴屏幕边缘的外围 UI（底部按钮 / 右上角玩家信息）不受面板封顶影响，
    // 仍按真实窗口宽映射到 [-1,1]，始终紧贴物理屏幕四角。
    const float topF = H / FW;
    const float now = (float)(glfwGetTime() - s_startTime);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, FW, 0, H, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    // ---- 背景 ----
    if (bgTexture != 0) {
        renderBlurredFullscreenBackground(1.0f, 0.3f);
    } else {
        glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
        glColor3f(0.3f, 0.3f, 0.3f);
        glBegin(GL_QUADS);
            glVertex2f(0,0); glVertex2f(FW,0); glVertex2f(FW,H); glVertex2f(0,H);
        glEnd();
    }

    using namespace RLayout;
    const float slope = SLOPE;

    // 曲绘
    // ============================================================
    Rect_ r_illus{ ILLUS_X, ILLUS_Y, ILLUS_W, ILLUS_H };
    {
        float xT = easeOutQuart(ran(now, T_ILLUS_IN_A, T_ILLUS_IN_B)) * 2.0f;
        glPushMatrix();
        glTranslatef(W2S(xT, W), 0.0f, 0.0f);

        drawTextureClippedToPara(bgTexture, bgTextureW, bgTextureH,
                                 r_illus.x, r_illus.y, r_illus.w, r_illus.h,
                                 W, H, 1.0f);

        {
            const int   LAYERS  = ILLUS_SHADOW_LAYER;
            const float shadowH = r_illus.h * ILLUS_SHADOW_H;
            for (int i = 0; i < LAYERS; ++i) {
                float t0 = (float)i / (float)LAYERS;
                float t1 = (float)(i + 1) / (float)LAYERS;
                float a  = powf(t1, ILLUS_SHADOW_POW) * ILLUS_SHADOW_ALPHA;
                float y0 = r_illus.y + r_illus.h - shadowH * (1.0f - t0);
                float y1 = r_illus.y + r_illus.h - shadowH * (1.0f - t1);
                float hh = y1 - y0;
                if (hh <= 0.0f) continue;
                float xLeft = r_illus.x + (r_illus.y + r_illus.h - y1) * slope;
                drawParaR(xLeft, y0, r_illus.w, hh, W, H, 0, 0, 0, a, slope);
            }
        }

        // 难度
        float lv_x = r_illus.x + r_illus.w
                   - r_illus.h / 7.0f * 13.0f * LEVEL_RIGHT_PAD - 0.01f;
        float lv_y = r_illus.y + r_illus.h - top * LEVEL_BOTTOM_PAD;
        const float illusTextAlpha = panelTextAlpha(now, T_ILLUS_IN_B,
                                                    TEXT_FADE_DURATION,
                                                    TEXT_FADE_LEAD_TIME);
        glColor4f(1, 1, 1, illusTextAlpha);
        drawUTF8Aligned(resultData.levelText.c_str(), lv_x, lv_y,
                        1.0f, 1.0f, LEVEL_FONT_SZ, W, H);
        float lv_w_world = utf8TextWidthWorld(resultData.levelText.c_str(),
                                              LEVEL_FONT_SZ, W);

        // 歌名
        float nm_x = r_illus.x + NAME_LEFT_PAD;
        float nm_y = r_illus.y + r_illus.h - top * NAME_BOTTOM_PAD;
        float maxW = (lv_x - lv_w_world) - nm_x - NAME_MIN_GAP;
        float sz = NAME_MAX_FONT_SZ;
        for (int i = 0; i < 100; ++i) {
            float wpx = utf8TextWidthWorld(resultData.songName.c_str(), sz, W);
            if (wpx > maxW) sz *= 0.93f;
            else break;
        }
        glColor4f(1, 1, 1, illusTextAlpha);
        drawUTF8Aligned(resultData.songName.c_str(), nm_x, nm_y,
                        0.0f, 1.0f, sz, W, H);

        glPopMatrix();
    }

    // 主面板
    // ============================================================
    Rect_ main_rect{
        MAIN_LEFT_X,
        r_illus.y + MAIN_TOP_Y,
        BLOCK_W,
        r_illus.h * MAIN_H_RATIO
    };
    {
        float xT = easeOutQuart(ran(now, T_MAIN_IN_A, T_MAIN_IN_B)) * 2.0f
                 - MAIN_MOVE_OFFSET * (1.0f - ran(now, T_MAIN_OFFSET_A, T_MAIN_OFFSET_B));
        glPushMatrix();
        glTranslatef(W2S(xT, W), 0.0f, 0.0f);

        drawParaR(main_rect.x, main_rect.y, main_rect.w, main_rect.h,
                  W, H, 0, 0, 0, 0.60f, slope);

        const float dx = MAIN_PAD_X;
        const float mainTextAlpha = panelTextAlpha(now, T_MAIN_IN_B,
                                                   TEXT_FADE_DURATION,
                                                   TEXT_FADE_LEAD_TIME);

        float status_x = main_rect.x + dx;
        float status_y = main_rect.y + main_rect.h - MAIN_PAD_BOTTOM;
        // 手打模式不显示 COMBO 标签；AUTOPLAY 时保留 AUTOPLAY 字样
        if (Autoplay) {
            glColor4f(1, 1, 1, mainTextAlpha);
            drawTextAligned("AUTOPLAY", status_x, status_y,
                            0.0f, 1.0f, MAIN_STATUS_SZ, W, H);
        }

        // 分数
        float statusFpx = resultFontPx(MAIN_STATUS_SZ, W);
        float score_y   = status_y - (statusFpx * 2.0f / W) - MAIN_LINE_GAP;
        char scoreStr[16];
        snprintf(scoreStr, sizeof(scoreStr), "%07d", resultData.finalScore);
        glColor4f(1, 1, 1, mainTextAlpha);
        drawTextAligned(scoreStr, status_x, score_y,
                        0.0f, 1.0f, MAIN_SCORE_SZ, W, H);

        // Rank 图标
        GLuint rank = pickRank();
        if (rank != 0) {
            float p = easeInQuad(ran(now, T_ICON_IN_A, T_ICON_IN_B));
            float baseSize = main_rect.h * MAIN_ICON_H_RATIO;
            float cx = main_rect.x + main_rect.w
                     - main_rect.h * slope
                     - baseSize * 0.5f
                     - MAIN_ICON_RIGHT_PAD;
            float cy = main_rect.y + main_rect.h * MAIN_ICON_Y_RATIO
                     - baseSize * 0.5f;
            float ssz = baseSize + baseSize * (1.0f - p) * 0.30f;
            drawQuadTexWorld(rank,
                             cx - ssz * 0.5f, cy - ssz * 0.5f, ssz, ssz,
                             W, H, p);
        }

        glPopMatrix();
    }

    // 统计条
    // ============================================================
    float d = r_illus.h * STAT_ROW_H;
    Rect_ s1{
        main_rect.x - d * (float)STAT_ROWS * slope,
        main_rect.y + main_rect.h + d * STAT_ROW_GAP,
        main_rect.w,
        d * (float)STAT_ROWS
    };
    {
        float xT = easeOutCubic(ran(now, T_STAT_IN_A, T_STAT_IN_B)) * 2.0f;
        glPushMatrix();
        glTranslatef(W2S(xT, W), 0.0f, 0.0f);

        drawParaR(s1.x, s1.y, s1.w, s1.h, W, H, 0, 0, 0, 0.60f, slope);

        const float dx = MAIN_PAD_X;
        const float statTextAlpha = panelTextAlpha(now, T_STAT_IN_B,
                                                   TEXT_FADE_DURATION,
                                                   TEXT_FADE_LEAD_TIME);

        float lbl_x = s1.x + dx;
        float lbl_y = s1.y + s1.h - STAT_LABEL_PAD_B;
        glColor4f(1, 1, 1, statTextAlpha);
        drawTextAligned("Max Combo", lbl_x, lbl_y,
                        0.0f, 1.0f, STAT_LABEL_SZ, W, H);

        float lblH_world = resultFontPx(STAT_LABEL_SZ, W) * 2.0f / W;
        float val_y = lbl_y - lblH_world - STAT_VALUE_GAP;
        char mcStr[16];
        snprintf(mcStr, sizeof(mcStr), "%d", resultData.maxCombo);
        glColor4f(1, 1, 1, statTextAlpha);
        drawTextAligned(mcStr, lbl_x, val_y,
                        0.0f, 1.0f, STAT_VALUE_SZ, W, H);
            
        float acc_x = s1.x + s1.w - (dx * 0.4);
        glColor4f(1, 1, 1, statTextAlpha);
        drawTextAligned("Accuracy", acc_x, lbl_y,
                        1.0f, 1.0f, STAT_LABEL_SZ, W, H);

        char accStr[32];
        snprintf(accStr, sizeof(accStr), "%.2f%%", resultData.accuracy * 100.0f);
        glColor4f(1, 1, 1, statTextAlpha);
        drawTextAligned(accStr, acc_x, val_y,
                        1.0f, 1.0f, STAT_VALUE_SZ, W, H);

        glPopMatrix();
    }

    // 判定计数条
    // ============================================================
    Rect_ s2{
        s1.x - d * (float)STAT_ROWS * slope,
        s1.y + s1.h + d * STAT_ROW_GAP,
        s1.w,
        s1.h
    };
    {
        float xT = easeOutCubic(ran(now, T_JUDGE_IN_A, T_JUDGE_IN_B)) * 2.0f;
        glPushMatrix();
        glTranslatef(W2S(xT, W), 0.0f, 0.0f);

        drawParaR(s2.x, s2.y, s2.w, s2.h, W, H, 0, 0, 0, 0.60f, slope);

        const float ctx_x = s2.x;
        const float ctx_w = s2.w;
        const float ctx_b = s2.y + s2.h;
        const float judgeTextAlpha = panelTextAlpha(now, T_JUDGE_IN_B,
                                                    TEXT_FADE_DURATION,
                                                    TEXT_FADE_LEAD_TIME);

        const char* labels[4] = {"Perfect", "Good", "Bad", "Miss"};
        int counts[4] = {
            resultData.perfectCount, resultData.goodCount,
            resultData.badCount,    resultData.missCount
        };
        float ratios[4] = {
            JUDGE_POS_PERFECT, JUDGE_POS_GOOD, JUDGE_POS_BAD, JUDGE_POS_MISS
        };

        for (int i = 0; i < 4; ++i) {
            float cx = ctx_x + ctx_w * ratios[i];
            float label_y = ctx_b - JUDGE_LABEL_PAD_B;
            glColor4f(1, 1, 1, judgeTextAlpha);
            drawTextAligned(labels[i], cx, label_y,
                            0.5f, 1.0f, JUDGE_LABEL_SZ, W, H);

            float lH_world = resultFontPx(JUDGE_LABEL_SZ, W) * 2.0f / W;
            float num_y = label_y - lH_world - JUDGE_COUNT_GAP;
            char nStr[16];
            snprintf(nStr, sizeof(nStr), "%d", counts[i]);
            glColor4f(1, 1, 1, judgeTextAlpha);
            drawTextAligned(nStr, cx, num_y,
                            0.5f, 1.0f, JUDGE_COUNT_SZ, W, H);
        }

        float lx = ctx_x + ctx_w * JUDGE_POS_EL_LABEL;
        float rt = ctx_x + ctx_w * JUDGE_POS_EL_VALUE;
        float cy = s2.y + s2.h * 0.5f;

        float early_y = cy - JUDGE_EL_Y_OFFSET;
        glColor4f(1, 1, 1, judgeTextAlpha);
        drawTextAligned("Early", lx, early_y,
                        0.0f, 1.0f, JUDGE_EL_LABEL_SZ, W, H);
        char eStr[16];
        snprintf(eStr, sizeof(eStr), "%d", resultData.earlyCount);
        glColor4f(1, 1, 1, judgeTextAlpha);
        drawTextAligned(eStr, rt, early_y,
                        1.0f, 1.0f, JUDGE_EL_VALUE_SZ, W, H);

        float late_y = cy + JUDGE_EL_Y_OFFSET;
        glColor4f(1, 1, 1, judgeTextAlpha);
        drawTextAligned("Late", lx, late_y,
                        0.0f, 0.0f, JUDGE_EL_LABEL_SZ, W, H);
        char lStr[16];
        snprintf(lStr, sizeof(lStr), "%d", resultData.lateCount);
        glColor4f(1, 1, 1, judgeTextAlpha);
        drawTextAligned(lStr, rt, late_y,
                        1.0f, 0.0f, JUDGE_EL_VALUE_SZ, W, H);

        glPopMatrix();
    }

    // 底部按钮（外围 UI：用真实窗口宽 FW，不受面板封顶影响）
    // ============================================================
    const float pB = easeOutQuad(ran(now, T_BTN_IN_A, T_BTN_IN_B));
    const float hs = BTN_H * BTN_ICON_RATIO * 0.5f;

    // Retry
    {
        const BtnRect_ br = resultRetryRect(topF);
        glPushMatrix();
        glTranslatef(W2S(-pB * BTN_SLIDE_DIST, FW), 0.0f, 0.0f);

        float bx = br.x;
        float by = br.y;
        drawParaR(bx, by, BTN_W, BTN_H, FW, H, 0, 0, 0, 1.0f, slope);
        drawParaR(bx + BTN_W * (1.0f - BTN_STRIPE_W), by,
                  BTN_W * BTN_STRIPE_W, BTN_H, FW, H, 1, 1, 1, 1, slope);

        float cx = bx + BTN_W * 0.5f;
        float cy = by + BTN_H * 0.5f;
        drawQuadTexWorld(texRestart,
                         cx - hs, cy - hs, hs * 2.0f, hs * 2.0f,
                         FW, H, 1.0f);

        glPopMatrix();
    }

    // Proceed
    {
        const BtnRect_ br = resultProceedRect(topF);
        glPushMatrix();
        glTranslatef(W2S(pB * BTN_SLIDE_DIST, FW), 0.0f, 0.0f);

        float bx = br.x;
        float by = br.y;
        drawParaR(bx, by, BTN_W, BTN_H, FW, H, 0, 0, 0, 1.0f, slope);
        drawParaR(bx + BTN_W * BTN_STRIPE_W - 0.03f, by,
                  BTN_W * BTN_STRIPE_W, BTN_H, FW, H, 1, 1, 1, 1, slope);

        float cx = bx + BTN_W * 0.5f;
        float cy = by + BTN_H * 0.5f;
        drawQuadTexWorld(texProceed,
                         cx - hs, cy - hs, hs * 2.0f, hs * 2.0f,
                         FW, H, 1.0f);

        glPopMatrix();
    }

    // 玩家信息（右上角外围 UI：用真实窗口宽 FW，不受面板封顶影响）
    // ============================================================
    {
        float alpha = ran(now, T_PINFO_IN_A, T_PINFO_IN_B);
        float textAlpha = panelTextAlpha(now, T_PINFO_IN_B,
                                         TEXT_FADE_DURATION,
                                         TEXT_FADE_LEAD_TIME);
        if (alpha > 0.0f) {
            float mainInfoX = 1.0f - PINFO_RIGHT_GAP;
            float mainInfoY = -topF + PINFO_TOP_GAP;
            float mainInfoW = PINFO_W;
            float mainInfoH = PINFO_H;
            float mainInfoCY = mainInfoY + mainInfoH * 0.5f;

            drawParaR(mainInfoX, mainInfoY, mainInfoW, mainInfoH,
                      FW, H, 0, 0, 0, alpha, slope);

            // RKS 白底
            float subX = 1.0f - PINFO_RKS_OFFSET_X;
            float subY = mainInfoCY + PINFO_RKS_OFFSET_Y;
            float subW = PINFO_RKS_W;
            float subH = PINFO_RKS_H;
            drawParaR(subX, subY, subW, subH, FW, H, 1, 1, 1, alpha, slope);

            char rksBuf[16];
            snprintf(rksBuf, sizeof(rksBuf), "%.2f", playerRks);
            glColor4f(0, 0, 0, textAlpha);
            drawTextAligned(rksBuf,
                            subX + subW * 0.5f,
                            subY + subH * 0.5f,
                            0.5f, 0.5f, PINFO_RKS_FONT_SZ,
                            FW, H);

            // 头像
			float avatarBoxW = PINFO_AVATAR_BOX;
			float avatarCx   = PINFO_AVATAR_CX;
			float avatarCy   = mainInfoCY;
			
			// 玩家在开始界面选过头像就优先用它，否则退回 assets/player.png
			const GLuint avatarTex  = (playerAvatarTexture != 0) ? playerAvatarTexture : texPlayer;
			const int    avatarTexW = (playerAvatarTexture != 0) ? playerAvatarW : texPlayerW;
			const int    avatarTexH = (playerAvatarTexture != 0) ? playerAvatarH : texPlayerH;

			float prW, prH;
			if (avatarTex != 0 && avatarTexH > 0) {
			    float ta = (float)avatarTexW / (float)avatarTexH;
			    prW = avatarBoxW;
			    prH = avatarBoxW / ta;
			} else {
			    prW = avatarBoxW;
			    prH = avatarBoxW;
			}
			
			if (prH > PINFO_AVATAR_MAX_H) prH = PINFO_AVATAR_MAX_H;
			
			float prX = avatarCx - prW * 0.5f;
			float prY = avatarCy - prH * 0.5f;
			float prLeft = prX + prH * slope * 0.5f;

            // 名字黑底
            float nameX   = prLeft - PINFO_NAME_GAP;
            float nameY   = avatarCy;
            float nameW_world = utf8TextWidthWorld(playerName.c_str(),
                                                   PINFO_NAME_SZ, FW);
            float textBoxX = nameX - nameW_world;

            float blackBgX = textBoxX - mainInfoH * slope - 0.01f;
            float blackBgW = prLeft - textBoxX + mainInfoH * slope * 2.0f + 0.013f;
            drawParaR(blackBgX, mainInfoY, blackBgW, mainInfoH,
                      FW, H, 0, 0, 0, alpha, slope);

            glColor4f(1, 1, 1, textAlpha);
            drawUTF8Aligned(playerName.c_str(), nameX, nameY,
                            1.0f, 0.5f, PINFO_NAME_SZ, FW, H);

            // 头像
            if (avatarTex != 0) {
                drawTextureClippedToPara(avatarTex, avatarTexW, avatarTexH,
                                         prX, prY, prW, prH, FW, H, alpha);
            }

            // 课题模式段位图标
            if (texChallenge != 0 && texChallengeW > 0 && texChallengeH > 0) {
                float cIconCx = CHALLENGE_CX;
                float cIconCy = mainInfoCY + CHALLENGE_CY_OFF;
                float cIconW  = CHALLENGE_W;
                float cIconH  = CHALLENGE_H;
                float cIconX  = cIconCx - cIconW * 0.5f;
                float cIconY  = cIconCy - cIconH * 0.5f;

                drawQuadTexWorld(texChallenge,
                                 cIconX, cIconY, cIconW, cIconH,
                                 FW, H, alpha);

                char rankBuf[8];
                snprintf(rankBuf, sizeof(rankBuf), "%d", classModeLevel);
                glColor4f(1, 1, 1, textAlpha);
                drawTextAligned(rankBuf, cIconCx, cIconCy,
                                0.5f, 0.6f, 0.46f, FW, H);
            }
        }
    }

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
}

// 底部按钮点击检测
// ============================================================================
ResultButton handleResultScreenClick(double mouseX, double mouseY) {
    if (!s_started) return RESULT_BTN_NONE;

    // 按钮入场动画播完之前不接受点击
    float now = (float)(glfwGetTime() - s_startTime);
    if (ran(now, RLayout::T_BTN_IN_A, RLayout::T_BTN_IN_B) < 1.0f) return RESULT_BTN_NONE;

    const float FW  = (float)windowWidth;
    const float H   = (float)windowHeight;
    // 底部按钮属于贴边外围 UI，不受 panelLayoutWidth 封顶，
    // 渲染与检测都用真实窗口宽 FW（panelOffsetX(FW) 恒为 0）。
    const float W   = FW;
    const float top = H / W;

    // 像素 → 世界坐标：世界 y 向下（屏幕顶端 = -top，底端 = +top）
    float wx = 2.0f * ((float)mouseX - panelOffsetX(W)) / W - 1.0f;
    float wy = top - 2.0f * (float)mouseY / W;

    if (resultBtnContains(resultRetryRect(top),   wx, wy)) return RESULT_BTN_RETRY;
    if (resultBtnContains(resultProceedRect(top), wx, wy)) return RESULT_BTN_PROCEED;

    return RESULT_BTN_NONE;
}
