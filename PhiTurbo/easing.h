#pragma once

// ����
enum EasingType {
    EASE_LINEAR = 1, EASE_OUT_SINE = 2, EASE_IN_SINE = 3,
    EASE_OUT_QUAD = 4, EASE_IN_QUAD = 5, EASE_IN_OUT_SINE = 6,
    EASE_IN_OUT_QUAD = 7, EASE_OUT_CUBIC = 8, EASE_IN_CUBIC = 9,
    EASE_OUT_QUART = 10, EASE_IN_QUART = 11, EASE_IN_OUT_CUBIC = 12,
    EASE_IN_OUT_QUART = 13, EASE_OUT_QUINT = 14, EASE_IN_QUINT = 15,
    EASE_OUT_EXPO = 16, EASE_IN_EXPO = 17, EASE_OUT_CIRC = 18,
    EASE_IN_CIRC = 19, EASE_OUT_BACK = 20, EASE_IN_BACK = 21,
    EASE_IN_OUT_CIRC = 22, EASE_IN_OUT_BACK = 23, EASE_OUT_ELASTIC = 24,
    EASE_IN_ELASTIC = 25, EASE_OUT_BOUNCE = 26, EASE_IN_BOUNCE = 27,
    EASE_IN_OUT_BOUNCE = 28, EASE_IN_OUT_ELASTIC = 29
};

float applyEasing(float t, int easingType);

struct TweenSpec {
    int   id   = EASE_LINEAR;   // easing.h 的 EASE_* 编号（与 RPE easingType 同序）
    float l    = 0.0f;          // 子段起点（已 clamp 到 0..1）
    float r    = 1.0f;          // 子段终点
    float base = 0.0f;          // f(l)
    float span = 1.0f;          // f(r) - f(l)
    int   kind = 0;             // 0=plain 1=clamped 2=bezier
    int   bz   = -1;            // kind==2 时的全局 bezier 曲线下标
};

void  initTween(TweenSpec& tw, int easingType, float left, float right,
                int bezier, const float bezierPoints[4]);
float evalTween(const TweenSpec& tw, float p);
