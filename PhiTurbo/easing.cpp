#include "easing.h"
#include <cmath>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

// 29 ??????? (?? easings.net)
static inline float easeOutSine(float t) { return sinf((t * M_PI) / 2.0f); }
static inline float easeInSine(float t) { return 1.0f - cosf((t * M_PI) / 2.0f); }
static inline float easeInOutSine(float t) { return -(cosf(M_PI * t) - 1.0f) / 2.0f; }
static inline float easeInQuad(float t) { return t * t; }
static inline float easeOutQuad(float t) { return 1.0f - (1.0f - t) * (1.0f - t); }
static inline float easeInOutQuad(float t) { return t < 0.5f ? 2.0f * t * t : 1.0f - powf(-2.0f * t + 2.0f, 2.0f) / 2.0f; }
static inline float easeInCubic(float t) { return t * t * t; }
static inline float easeOutCubic(float t) { return 1.0f - powf(1.0f - t, 3.0f); }
static inline float easeInOutCubic(float t) { return t < 0.5f ? 4.0f * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) / 2.0f; }
static inline float easeInQuart(float t) { return t * t * t * t; }
static inline float easeOutQuart(float t) { return 1.0f - powf(1.0f - t, 4.0f); }
static inline float easeInOutQuart(float t) { return t < 0.5f ? 8.0f * t * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 4.0f) / 2.0f; }
static inline float easeInQuint(float t) { return t * t * t * t * t; }
static inline float easeOutQuint(float t) { return 1.0f - powf(1.0f - t, 5.0f); }
static inline float easeInOutQuint(float t) { return t < 0.5f ? 16.0f * t * t * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 5.0f) / 2.0f; }
static inline float easeInExpo(float t) { return t == 0.0f ? 0.0f : powf(2.0f, 10.0f * (t - 1.0f)); }
static inline float easeOutExpo(float t) { return t == 1.0f ? 1.0f : 1.0f - powf(2.0f, -10.0f * t); }
static inline float easeInOutExpo(float t) { if (t == 0.0f) return 0.0f; if (t == 1.0f) return 1.0f; return t < 0.5f ? powf(2.0f, 20.0f * t - 10.0f) / 2.0f : (2.0f - powf(2.0f, -20.0f * t + 10.0f)) / 2.0f; }
static inline float easeInCirc(float t) { return 1.0f - sqrtf(1.0f - powf(t, 2.0f)); }
static inline float easeOutCirc(float t) { return sqrtf(1.0f - powf(t - 1.0f, 2.0f)); }
static inline float easeInOutCirc(float t) { return t < 0.5f ? (1.0f - sqrtf(1.0f - powf(2.0f * t, 2.0f))) / 2.0f : (sqrtf(1.0f - powf(-2.0f * t + 2.0f, 2.0f)) + 1.0f) / 2.0f; }
static inline float easeInBack(float t) { const float c1 = 1.70158f, c3 = c1 + 1.0f; return c3 * t * t * t - c1 * t * t; }
static inline float easeOutBack(float t) { const float c1 = 1.70158f, c3 = c1 + 1.0f; return 1.0f + c3 * powf(t - 1.0f, 3.0f) + c1 * powf(t - 1.0f, 2.0f); }
static inline float easeInOutBack(float t) { const float c1 = 1.70158f, c2 = c1 * 1.525f; return t < 0.5f ? (powf(2.0f * t, 2.0f) * ((c2 + 1.0f) * 2.0f * t - c2)) / 2.0f : (powf(2.0f * t - 2.0f, 2.0f) * ((c2 + 1.0f) * (t * 2.0f - 2.0f) + c2) + 2.0f) / 2.0f; }
static inline float easeInElastic(float t) { const float c4 = (2.0f * M_PI) / 3.0f; if (t == 0.0f) return 0.0f; if (t == 1.0f) return 1.0f; return -powf(2.0f, 10.0f * t - 10.0f) * sinf((t * 10.0f - 10.75f) * c4); }
static inline float easeOutElastic(float t) { const float c4 = (2.0f * M_PI) / 3.0f; if (t == 0.0f) return 0.0f; if (t == 1.0f) return 1.0f; return powf(2.0f, -10.0f * t) * sinf((t * 10.0f - 0.75f) * c4) + 1.0f; }
static inline float easeInOutElastic(float t) { const float c5 = (2.0f * M_PI) / 4.5f; if (t == 0.0f) return 0.0f; if (t == 1.0f) return 1.0f; return t < 0.5f ? -(powf(2.0f, 20.0f * t - 10.0f) * sinf((20.0f * t - 11.125f) * c5)) / 2.0f : (powf(2.0f, -20.0f * t + 10.0f) * sinf((20.0f * t - 11.125f) * c5)) / 2.0f + 1.0f; }
static inline float easeOutBounce(float t) { const float n1 = 7.5625f, d1 = 2.75f; if (t < 1.0f / d1) return n1 * t * t; else if (t < 2.0f / d1) { t -= 1.5f / d1; return n1 * t * t + 0.75f; } else if (t < 2.5f / d1) { t -= 2.25f / d1; return n1 * t * t + 0.9375f; } else { t -= 2.625f / d1; return n1 * t * t + 0.984375f; } }
static inline float easeInBounce(float t) { return 1.0f - easeOutBounce(1.0f - t); }
static inline float easeInOutBounce(float t) { return t < 0.5f ? (1.0f - easeOutBounce(1.0f - 2.0f * t)) / 2.0f : (1.0f + easeOutBounce(2.0f * t - 1.0f)) / 2.0f; }

float applyEasing(float t, int easingType) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    switch (easingType) {
        case EASE_LINEAR: return t;
        case EASE_OUT_SINE: return easeOutSine(t);
        case EASE_IN_SINE: return easeInSine(t);
        case EASE_OUT_QUAD: return easeOutQuad(t);
        case EASE_IN_QUAD: return easeInQuad(t);
        case EASE_IN_OUT_SINE: return easeInOutSine(t);
        case EASE_IN_OUT_QUAD: return easeInOutQuad(t);
        case EASE_OUT_CUBIC: return easeOutCubic(t);
        case EASE_IN_CUBIC: return easeInCubic(t);
        case EASE_OUT_QUART: return easeOutQuart(t);
        case EASE_IN_QUART: return easeInQuart(t);
        case EASE_IN_OUT_CUBIC: return easeInOutCubic(t);
        case EASE_IN_OUT_QUART: return easeInOutQuart(t);
        case EASE_OUT_QUINT: return easeOutQuint(t);
        case EASE_IN_QUINT: return easeInQuint(t);
        case EASE_OUT_EXPO: return easeOutExpo(t);
        case EASE_IN_EXPO: return easeInExpo(t);
        case EASE_OUT_CIRC: return easeOutCirc(t);
        case EASE_IN_CIRC: return easeInCirc(t);
        case EASE_OUT_BACK: return easeOutBack(t);
        case EASE_IN_BACK: return easeInBack(t);
        case EASE_IN_OUT_CIRC: return easeInOutCirc(t);
        case EASE_IN_OUT_BACK: return easeInOutBack(t);
        case EASE_OUT_ELASTIC: return easeOutElastic(t);
        case EASE_IN_ELASTIC: return easeInElastic(t);
        case EASE_OUT_BOUNCE: return easeOutBounce(t);
        case EASE_IN_BOUNCE: return easeInBounce(t);
        case EASE_IN_OUT_BOUNCE: return easeInOutBounce(t);
        case EASE_IN_OUT_ELASTIC: return easeInOutElastic(t);
        default: return t;
    }
}

// ============================================================
// bezier 缓动（https://github.com/gre/bezier-easing）
// ============================================================

static const int   BZ_TABLE_SIZE       = 21;
static const float BZ_SAMPLE_STEP      = 1.0f / (BZ_TABLE_SIZE - 1);
static const int   BZ_NEWTON_ITERATIONS = 4;
static const float BZ_NEWTON_MIN_STEP   = 1e-3f;
static const float BZ_SLOPE_EPS         = 1e-7f;
static const float BZ_SUBDIVISION_PRECISION      = 1e-7f;
static const int   BZ_SUBDIVISION_MAX_ITERATIONS = 10;

struct BezierCurve {
    float x1, y1, x2, y2;
    int   key[4];
    float table[BZ_TABLE_SIZE];
};

static inline void bzCoeffs(float p1, float p2, float& a, float& b, float& c) {
    a = (p1 - p2) * 3.0f + 1.0f;
    b = p2 * 3.0f - p1 * 6.0f;
    c = p1 * 3.0f;
}

static inline float bzSample(float p1, float p2, float t) {
    float a, b, c;
    bzCoeffs(p1, p2, a, b, c);
    return ((a * t + b) * t + c) * t;
}

static inline float bzSlope(float p1, float p2, float t) {
    float a, b, c;
    bzCoeffs(p1, p2, a, b, c);
    return (a * 3.0f * t + b * 2.0f) * t + c;
}

static float bzNewton(float x, float t, float x1, float x2) {
    for (int i = 0; i < BZ_NEWTON_ITERATIONS; ++i) {
        float slope = bzSlope(x1, x2, t);
        if (slope <= BZ_SLOPE_EPS) return t;
        t -= (bzSample(x1, x2, t) - x) / slope;
    }
    return t;
}

static float bzSubdivide(float x, float l, float r, float x1, float x2) {
    float t = (l + r) * 0.5f;
    for (int i = 0; i < BZ_SUBDIVISION_MAX_ITERATIONS; ++i) {
        float diff = bzSample(x1, x2, t) - x;
        if (fabsf(diff) <= BZ_SUBDIVISION_PRECISION) break;
        if (diff > 0.0f) r = t;
        else l = t;
        t = (l + r) * 0.5f;
    }
    return t;
}

static float bzTForX(const BezierCurve& c, float x) {
    if (x <= 0.0f || x >= 1.0f) return x;
    int id = (int)(x / BZ_SAMPLE_STEP);
    if (id < 0) id = 0;
    if (id > BZ_TABLE_SIZE - 2) id = BZ_TABLE_SIZE - 2;   // 保证 id+1 在表内
    float dist = (x - c.table[id]) / (c.table[id + 1] - c.table[id]);
    float initT = BZ_SAMPLE_STEP * ((float)id + dist);
    float slope = bzSlope(c.x1, c.x2, initT);
    if (slope <= BZ_SLOPE_EPS) return initT;
    if (slope >= BZ_NEWTON_MIN_STEP) return bzNewton(x, initT, c.x1, c.x2);
    return bzSubdivide(x, BZ_SAMPLE_STEP * (float)id, BZ_SAMPLE_STEP * (float)(id + 1), c.x1, c.x2);
}

static std::vector<BezierCurve>& bezierPool() {
    static std::vector<BezierCurve> pool;
    return pool;
}

static inline int bzKeyPart(float p) { return (int)lroundf(p * 100.0f); }

static int internBezier(const float pts[4]) {
    std::vector<BezierCurve>& pool = bezierPool();
    for (size_t i = 0; i < pool.size(); ++i) {
        const BezierCurve& c = pool[i];
        if (c.key[0] == bzKeyPart(pts[0]) && c.key[1] == bzKeyPart(pts[1]) &&
            c.key[2] == bzKeyPart(pts[2]) && c.key[3] == bzKeyPart(pts[3])) {
            return (int)i;
        }
    }
    BezierCurve c;
    c.x1 = pts[0]; c.y1 = pts[1]; c.x2 = pts[2]; c.y2 = pts[3];
    c.key[0] = bzKeyPart(pts[0]); c.key[1] = bzKeyPart(pts[1]);
    c.key[2] = bzKeyPart(pts[2]); c.key[3] = bzKeyPart(pts[3]);
    for (int i = 0; i < BZ_TABLE_SIZE; ++i) c.table[i] = bzSample(c.x1, c.x2, (float)i * BZ_SAMPLE_STEP);
    pool.push_back(c);
    return (int)pool.size() - 1;
}

// ============================================================
// initTween / evalTween
// ============================================================

void initTween(TweenSpec& tw, int easingType, float left, float right,
               int bezier, const float bezierPoints[4]) {
    tw.kind = 0;
    tw.bz = -1;
    tw.base = 0.0f;
    tw.span = 1.0f;

    // RPE_TWEEN_MAP.get(easingType.max(1))，越界回退 linear
    tw.id = (easingType < EASE_LINEAR || easingType > EASE_IN_OUT_ELASTIC) ? EASE_LINEAR : easingType;

    if (bezier != 0) {
        float pts[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (bezierPoints) {
            for (int i = 0; i < 4; ++i) pts[i] = bezierPoints[i];
        }
        tw.kind = 2;
        tw.bz = internBezier(pts);
        return;
    }

    tw.l = left < 0.0f ? 0.0f : (left > 1.0f ? 1.0f : left);
    tw.r = right < 0.0f ? 0.0f : (right > 1.0f ? 1.0f : right);

    // linear 本身取段无意义；默认端点或区间退化 → 整条曲线
    if (tw.id <= EASE_LINEAR ||
        (fabsf(tw.l) < 1e-5f && fabsf(tw.r - 1.0f) < 1e-5f) ||
        tw.l >= tw.r) {
        return;
    }

    tw.base = applyEasing(tw.l, tw.id);
    tw.span = applyEasing(tw.r, tw.id) - tw.base;
    // 非单调曲线（Back/Elastic）可能 f(l)==f(r)
    if (fabsf(tw.span) < 1e-6f) return;
    tw.kind = 1;
}

float evalTween(const TweenSpec& tw, float p) {
    if (p < 0.0f) p = 0.0f;
    else if (p > 1.0f) p = 1.0f;

    if (tw.kind == 0) return applyEasing(p, tw.id);

    if (tw.kind == 2) {
        const std::vector<BezierCurve>& pool = bezierPool();
        if (tw.bz < 0 || tw.bz >= (int)pool.size()) return p;
        const BezierCurve& c = pool[tw.bz];
        return bzSample(c.y1, c.y2, bzTForX(c, p));
    }

    return (applyEasing(tw.l + p * (tw.r - tw.l), tw.id) - tw.base) / tw.span;
}