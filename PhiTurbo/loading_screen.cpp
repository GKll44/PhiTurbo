#include "loading_screen.h"
#include "game.h"
#include "render.h"
#include "config.h"
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <string>

// ============================================================
// LoadingLayout 
// ============================================================
namespace LoadingLayout {
    constexpr float SLOPE = 0.25f;

    constexpr float BEFORE_TIME     = 1.0f;
    constexpr float TRANSITION_TIME = 1.4f;
    constexpr float WAIT_TIME       = 0.4f;
    constexpr float TOTAL_TIME      = BEFORE_TIME + TRANSITION_TIME + WAIT_TIME;

    // ---- 曲绘 ----
    constexpr float ILLUS_CX    = 0.35f;
    constexpr float ILLUS_BOX_W = 0.90f;
    constexpr float ILLUS_BOX_H = 0.60f;

    // ---- 主面板 ----
    constexpr float MAIN_X      = -0.88f;
    constexpr float MAIN_W      =  0.78f;
    constexpr float MAIN_H_DIV  =  3.60f;
    constexpr float MAIN_VO_DIV = 10.0f;

    constexpr float NAME_X_RATIO = 0.09f;
    constexpr float NAME_Y_RATIO = 0.36f;
    constexpr float NAME_MAX_W   = 0.60f;
    constexpr float NAME_SZ      = 0.70f;
    constexpr float NAME_SHRINK  = 0.93f;

    constexpr float COMPOSER_X_RATIO = 0.09f;
    constexpr float COMPOSER_Y_RATIO = 0.73f;
    constexpr float COMPOSER_SZ      = 0.36f;

    // ---- 难度小方块 ----
    constexpr float SUB_X_RATIO  = 0.71f;
    constexpr float SUB_W_RATIO  = 0.26f;
    constexpr float SUB_EXT      = 0.06f;
    constexpr float SUB_DIFF_SZ  = 1.00f;
    constexpr float SUB_LEVEL_SZ = 0.60f;

    // ---- Chart / Illustration ----
    constexpr float CHART_X_DIV    = 6.0f;
    constexpr float CHART_Y_RATIO  = 1.2f;
    constexpr float CHART_LABEL_SZ = 0.30f;
    constexpr float CHART_NAME_SZ  = 0.47f;
    constexpr float CHART_GAP_Y    = 1.f / 20.f;

    constexpr float ILLUS_LABEL_DX = 0.027f;
    constexpr float ILLUS_LABEL_DY = 0.027f / 0.13f / 13.f * 5.f;

    // ---- Tip / Loading ----
    constexpr float TIP_X      = -0.91f;
    constexpr float TIP_SZ     = 0.47f;

    constexpr float LOADING_X  = 0.87f;
    constexpr float LOADING_SZ = 0.44f;

    // ---- 进度条 ----
    constexpr float BAR_PERIOD = 0.6f;
    constexpr float BAR_STEP   = 0.2f;
    constexpr float BAR_W_EXT  = 0.20f;
    constexpr float BAR_H_EXT  = 0.50f;
    constexpr float BAR_START  = 0.3f;
}

const float LOADING_TOTAL_TIME = LoadingLayout::TOTAL_TIME;

// ============================================================
// 状态
// ============================================================
static const Chart* s_chart = nullptr;
static float        s_elapsed = 0.0f;
static const char*  s_currentTip = nullptr;
static std::string  s_chartTip;   // 清单 tip 的副本（换曲会重建 Chart，别指着它的 c_str）


static const char* kLoadingTips[] = {
    "Tip: 点击屏幕命中音符","Tip: flick不需要点划，只需用任意方向划就行啦", "Tip: 嗯？", "Tip: 嗯！",
    "Tip: 该模拟器用C++制作！", "Tip: 一直在优化！", "Tip: 你线蓝了", "Tip: 距离上次看到这个Tip还是在上次。",
    "Tip: 这是你第几次看到这个Tip呢？", "Tip: :piT", "Tip: 这里是Phi Turbo!", "Tip: 一定要开引导式呀！", "Tip: 一定要关多指手势呀！"
};
static const int kLoadingTipsCount = (int)(sizeof(kLoadingTips) / sizeof(kLoadingTips[0]));

// ============================================================
// 世界坐标 helper
//   世界 y 向下；屏幕 y 向上
// ============================================================
// W 是"有效布局宽度"
static inline float panelOffsetX(float W) { return ((float)windowWidth - W) * 0.5f; }
static inline float W2X(float wx, float W)          { return (wx + 1.0f) * 0.5f * W + panelOffsetX(W); }
static inline float W2Y(float wy, float W, float H) { return 0.5f * H - 0.5f * W * wy; }
static inline float W2S(float wsz, float W)         { return wsz * 0.5f * W; }
static inline float worldFontPx(float size, float W) {
    return size * 0.035f * W;
}

// ============================================================
// 平行四边形（顶边向右偏移 h*slope）
// ============================================================
static void drawParaR(float x, float y, float w, float h,
                      float W, float H,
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
        glVertex2f(sx0, sy0);
        glVertex2f(sx1, sy1);
        glVertex2f(sx2, sy2);
        glVertex2f(sx3, sy3);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// ============================================================
// 普通矩形 + cover（内容不斜切）
// ============================================================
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
    float sy_t = W2Y(y, W, H);                 // 世界 y 小 → 屏幕上方
    float sy_b = W2Y(y + h, W, H);             // 世界 y 大 → 屏幕下方

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
        glTexCoord2f(u0, v1); glVertex2f(sx1, sy_t);   // 左上
        glTexCoord2f(u1, v1); glVertex2f(sx2, sy_t);   // 右上
        glTexCoord2f(u1, v0); glVertex2f(sx2, sy_b);   // 右下
        glTexCoord2f(u0, v0); glVertex2f(sx1, sy_b);   // 左下
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// ============================================================
// 纹理裁剪到平行四边形（内容不斜切）—— stencil
// ============================================================
static void drawTextureClippedToPara(GLuint tex, int texW, int texH,
                                     float x, float y, float w, float h,
                                     float W, float H, float alpha) {
    if (tex == 0) return;
    float off = h * LoadingLayout::SLOPE;

    glEnable(GL_STENCIL_TEST);

    // 1) 写 stencil
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilMask(0xFF);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    drawParaR(x, y, w, h, W, H, 1, 1, 1, 1, LoadingLayout::SLOPE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // 2) 只在 stencil==1 内画普通 cover 矩形（包围盒）
    glStencilFunc(GL_EQUAL, 1, 0xFF);
    glStencilMask(0x00);
    drawCoverRect(tex, texW, texH, x, y, w + off, h, W, H, alpha);

    // 3) 还原
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    glColor4f(1, 1, 1, 1);
}

// ============================================================
// 文字（世界坐标 + 锚点；fpx 是像素字号）
//   anchorX: 0=左, 0.5=中, 1=右
//   anchorY: 0=顶, 0.5=中, 1=底（世界 y 向下）
// ============================================================
static void drawTextAligned(const char* text, float wx, float wy,
                            float anchorX, float anchorY,
                            float fpx, float W, float H) {
    float tw = getTextWidth(text, fpx);
    float th = fpx;
    float px = W2X(wx, W) - anchorX * tw;
    float py = W2Y(wy, W, H) + (anchorY - 0.5f) * th;
    renderText(text, px, py, fpx);
}
static void drawUTF8Aligned(const char* text, float wx, float wy,
                            float anchorX, float anchorY,
                            float fpx, float W, float H) {
    float tw = getUTF8TextWidth(text, fpx);
    float th = fpx;
    float px = W2X(wx, W) - anchorX * tw;
    float py = W2Y(wy, W, H) + (anchorY - 0.5f) * th;
    renderUTF8Text(text, px, py, fpx);
}

// 取首词（用于难度文本 "IN 15" → "IN"）
static std::string firstWord(const std::string& s) {
    size_t p = s.find(' ');
    return p == std::string::npos ? s : s.substr(0, p);
}

// 取最后一段数字（可含小数），"IN Lv.15" → "15"、"IN Lv.15.8" → "15.8"
static std::string lastNumberRun(const std::string& s) {
    size_t start = std::string::npos, len = 0;
    size_t i = 0;
    while (i < s.size()) {
        if (!isdigit((unsigned char)s[i])) { ++i; continue; }
        size_t j = i + 1;
        while (j < s.size() && isdigit((unsigned char)s[j])) ++j;
        if (j + 1 < s.size() && s[j] == '.' && isdigit((unsigned char)s[j + 1])) {
            ++j;
            while (j < s.size() && isdigit((unsigned char)s[j])) ++j;
        }
        start = i;
        len = j - i;
        i = j;
    }
    return start == std::string::npos ? std::string() : s.substr(start, len);
}

// ============================================================
// 对外接口
// ============================================================
void startLoadingScreen(const Chart& chart) {
    s_chart = &chart;
    s_elapsed = 0.0f;
    if (!chart.meta.tip.empty()) {
        s_chartTip = chart.meta.tip;
        s_currentTip = s_chartTip.c_str();
    } else {
        s_currentTip = kLoadingTips[rand() % kLoadingTipsCount];
    }
    primeUTF8TextAtlas(worldFontPx(LoadingLayout::TIP_SZ, (float)windowWidth),
                       s_currentTip);
}

void updateLoadingScreen(float dt) { s_elapsed += dt; }

bool isLoadingScreenComplete() { return s_elapsed >= LOADING_TOTAL_TIME; }

// ============================================================
// 主渲染
// ============================================================
void renderLoadingScreen() {
    const float FW  = (float)windowWidth;
    const float H   = (float)windowHeight;
    const float W   = panelLayoutWidth(FW, H);
    const float top = H / W;
    const float topF = H / FW;
    const float now = s_elapsed;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, FW, 0, H, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    // ---- 背景 ----
    if (bgTexture != 0) {
        renderBlurredFullscreenBackground(1.0f, 0.3f);
    } else {
        glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
        glColor4f(0.08f, 0.08f, 0.10f, 1.0f);
        glBegin(GL_QUADS);
            glVertex2f(0, 0); glVertex2f(FW, 0);
            glVertex2f(FW, H); glVertex2f(0, H);
        glEnd();
    }

    // ---- 转场位移：1.0s 开始，持续 1.4s，向右整体平移 ----
    float dx = 0.0f;
    if (now > LoadingLayout::BEFORE_TIME) {
        float p = std::min((now - LoadingLayout::BEFORE_TIME)
                           / LoadingLayout::TRANSITION_TIME, 1.0f);
        dx = p * p * p * 2.0f;
    }
    if (dx != 0.0f) {
        glPushMatrix();
        // 转场要整体滑出物理屏幕，位移按真实窗口宽算，不受面板封顶影响
        glTranslatef(W2S(dx, FW), 0.0f, 0.0f);
    }

    const float vo = -top / LoadingLayout::MAIN_VO_DIV;

    // ============================================================
    // 曲绘
    // ============================================================
    const float bw = LoadingLayout::ILLUS_BOX_W;
    const float bh = LoadingLayout::ILLUS_BOX_H;
    const float rx = LoadingLayout::ILLUS_CX - bw * 0.5f;
    const float ry = vo - bh * 0.5f;

    if (bgTexture != 0) {
        drawTextureClippedToPara(bgTexture, bgTextureW, bgTextureH,
                                 rx, ry, bw, bh, W, H, 1.0f);
    } else {
        drawParaR(rx, ry, bw, bh, W, H, 1, 1, 1, 0.2f, LoadingLayout::SLOPE);
    }

    // ============================================================
    // 主面板
    // ============================================================
    const float h = bh / LoadingLayout::MAIN_H_DIV;
    const float mx = LoadingLayout::MAIN_X;
    const float my = vo - h * 0.5f - top / LoadingLayout::MAIN_VO_DIV;
    const float mw = LoadingLayout::MAIN_W;

    drawParaR(mx, my, mw, h, W, H, 0, 0, 0, 0.7f, LoadingLayout::SLOPE);

    if (s_chart) {
        // 歌名
        {
            float px = mx + mw * LoadingLayout::NAME_X_RATIO;
            float py = my + h * LoadingLayout::NAME_Y_RATIO;
            float sz = LoadingLayout::NAME_SZ;
            float maxW = mw * LoadingLayout::NAME_MAX_W;
            for (int i = 0; i < 100; ++i) {
                float fpx = worldFontPx(sz, W);
                float ww = getUTF8TextWidth(s_chart->meta.name.c_str(), fpx)
                           * 2.0f / W;
                if (ww > maxW) sz *= LoadingLayout::NAME_SHRINK;
                else break;
            }
            glColor4f(1, 1, 1, 1);
            drawUTF8Aligned(s_chart->meta.name.c_str(), px, py,
                            0.0f, 0.5f, worldFontPx(sz, W), W, H);
        }

        // 作曲
        glColor4f(1, 1, 1, 1);
        drawUTF8Aligned(s_chart->meta.composer.c_str(),
                        mx + mw * LoadingLayout::COMPOSER_X_RATIO,
                        my + h * LoadingLayout::COMPOSER_Y_RATIO,
                        0.0f, 0.5f,
                        worldFontPx(LoadingLayout::COMPOSER_SZ, W), W, H);

        // ============================================================
        // 定数+难度小方块
        // ============================================================
        {
            const float ext = LoadingLayout::SUB_EXT;
            float sub_x = mx + mw * LoadingLayout::SUB_X_RATIO;
            float sub_y = my - h * ext;
            float sub_w = mw * LoadingLayout::SUB_W_RATIO;
            float sub_h = h * (1.0f + ext * 2.0f);

            drawParaR(sub_x, sub_y, sub_w, sub_h, W, H,
                      1, 1, 1, 1.0f, LoadingLayout::SLOPE);

            float cx = sub_x + sub_w * 0.5f + sub_w * 0.02f;
            float cy = sub_y + sub_h * 0.5f;

            std::string rating = lastNumberRun(s_chart->meta.level);
            if (rating.empty()) {
                if (s_chart->meta.difficulty > 0) {
                    char diffStr[16];
                    snprintf(diffStr, sizeof(diffStr), "%d", s_chart->meta.difficulty);
                    rating = diffStr;
                } else {
                    rating = "?";
                }
            }
            glColor4f(0, 0, 0, 1);
            drawTextAligned(rating.c_str(), cx + 0.02f, cy + sub_h * 0.05f,
                            0.5f, 1.0f,
                            worldFontPx(LoadingLayout::SUB_DIFF_SZ, W), W, H);

            std::string lv = firstWord(s_chart->meta.level);
            glColor4f(0, 0, 0, 1);
            drawUTF8Aligned(lv.c_str(), cx + 0.02f, cy + sub_h * 0.09f,
                            0.5f, 0.0f,
                            worldFontPx(LoadingLayout::SUB_LEVEL_SZ, W), W, H);
        }

        // ============================================================
        // Chart / Illustration
        // ============================================================
        {
            float chart_x = mx + mw / LoadingLayout::CHART_X_DIV;
            float chart_y = my + h * LoadingLayout::CHART_Y_RATIO;

            glColor4f(1, 1, 1, 1);
            drawTextAligned("Chart", chart_x, chart_y,
                            0.0f, 0.0f,
                            worldFontPx(LoadingLayout::CHART_LABEL_SZ, W), W, H);

            glColor4f(1, 1, 1, 1);
            drawUTF8Aligned(s_chart->meta.charter.c_str(),
                            chart_x,
                            chart_y + top * LoadingLayout::CHART_GAP_Y,
                            0.0f, 0.0f,
                            worldFontPx(LoadingLayout::CHART_NAME_SZ, W), W, H);

            float illus_x = chart_x - LoadingLayout::ILLUS_LABEL_DX;
            float illus_y = chart_y + LoadingLayout::ILLUS_LABEL_DY;

            glColor4f(1, 1, 1, 1);
            drawTextAligned("Illustration", illus_x, illus_y,
                            0.0f, 0.0f,
                            worldFontPx(LoadingLayout::CHART_LABEL_SZ, W), W, H);

            glColor4f(1, 1, 1, 1);
            drawUTF8Aligned(s_chart->meta.illustrator.c_str(),
                            illus_x,
                            illus_y + top * LoadingLayout::CHART_GAP_Y,
                            0.0f, 0.0f,
                            worldFontPx(LoadingLayout::CHART_NAME_SZ, W), W, H);
        }
    }

    // ============================================================
    // 左下角 tip
    // ============================================================
    if (s_currentTip && *s_currentTip) {
        glColor4f(1, 1, 1, 1);
        drawUTF8Aligned(s_currentTip,
                        LoadingLayout::TIP_X, topF * 0.92f,
                        0.0f, 1.0f,
                        worldFontPx(LoadingLayout::TIP_SZ, FW), FW, H);
    }

    // ============================================================
    // 右下角 Loading... 指示
    // ============================================================
    {
        const float loading_fpx = worldFontPx(LoadingLayout::LOADING_SZ, FW);
        const float loading_tw  = getTextWidth("Loading...", loading_fpx);
        const float lx = LoadingLayout::LOADING_X;
        const float ly = topF * 0.92f;

        glColor4f(1, 1, 1, 1);
        drawTextAligned("Loading...", lx, ly,
                        1.0f, 1.0f, loading_fpx, FW, H);

        float tw_world = loading_tw * 2.0f / FW;
        float th_world = loading_fpx * 2.0f / FW;
        float t_x = lx - tw_world;
        float t_y = ly - th_world;

        const float we = LoadingLayout::BAR_W_EXT;
        const float he = LoadingLayout::BAR_H_EXT;

        float bx = t_x - tw_world * we;
        float by = t_y - th_world * he;
        float bw2 = tw_world * (1.0f + we * 2.0f);
        float bh2 = th_world * (1.0f + he * 2.0f);

        float tt = fmodf(std::max(now - LoadingLayout::BAR_START, 0.0f),
                         LoadingLayout::BAR_PERIOD * 2.0f + LoadingLayout::BAR_STEP)
                   / LoadingLayout::BAR_PERIOD;
        float st = powf(std::max(0.0f, std::min(1.0f, tt - 1.0f)), 3.0f);
        float en = 1.0f - powf(1.0f - std::min(tt, 1.0f), 3.0f);

        float fill_x = bx + bw2 * st;
        float fill_w = bw2 * (en - st);

        if (fill_w > 0.0f) {
            float sx0 = W2X(fill_x, FW);
            float sx1 = W2X(fill_x + fill_w, FW);
            float sy_top = W2Y(by, FW, H);
            float sy_bot = W2Y(by + bh2, FW, H);

            glDisable(GL_TEXTURE_2D);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(1, 1, 1, 1);
            glBegin(GL_QUADS);
                glVertex2f(sx0, sy_bot);
                glVertex2f(sx1, sy_bot);
                glVertex2f(sx1, sy_top);
                glVertex2f(sx0, sy_top);
            glEnd();
            glDisable(GL_BLEND);
        }

        // ---- 在 fill 区域内用黑字重画 "Loading..." → 进度条扫过文字效果 ----
        if (fill_w > 0.001f) {
            float gx0 = W2X(fill_x, FW) + W2S(dx, FW);
            float gx1 = W2X(fill_x + fill_w, FW) + W2S(dx, FW);
            float gy_top = W2Y(by, FW, H);
            float gy_bot = W2Y(by + bh2, FW, H);

            int gx = (int)floorf(gx0);
            int gy = (int)floorf(gy_bot);
            int gw = (int)ceilf(gx1 - gx0);
            int gh = (int)ceilf(gy_top - gy_bot);
            if (gw > 0 && gh > 0) {
                glEnable(GL_SCISSOR_TEST);
                glScissor(gx, gy, gw, gh);
                glColor4f(0, 0, 0, 1);
                drawTextAligned("Loading...", lx, ly,
                                1.0f, 1.0f, loading_fpx, FW, H);
                glDisable(GL_SCISSOR_TEST);
            }
        }
    }

    if (dx != 0.0f) glPopMatrix();

    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
}
