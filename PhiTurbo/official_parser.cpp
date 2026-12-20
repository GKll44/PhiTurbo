#include "official_parser.h"
#include "chart_parser.h"
#include "easing.h"
#include "pec_parser.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <ctime>
#include <new>
#include <iostream>

static constexpr float PGR_SPEED_SCALE = 4.5f;

// ============================================================
// 基础 JSON 辅助
// ============================================================

static inline const char* skipWS(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
    return p;
}

static inline const char* skipString(const char* p) {
    ++p;
    while (*p) {
        if (*p == '\\' && *(p + 1)) { p += 2; continue; }
        if (*p == '"') break;
        ++p;
    }
    return p;
}

static inline const char* skipValue(const char* p) {
    p = skipWS(p);
    if (*p == '"') { p = skipString(p); return p + 1; }
    if (*p == '[') {
        int depth = 1;
        for (++p; *p && depth > 0; ++p) {
            if (*p == '"') p = skipString(p);
            else if (*p == '[') ++depth;
            else if (*p == ']') --depth;
        }
        return p;
    }
    if (*p == '{') {
        int depth = 1;
        for (++p; *p && depth > 0; ++p) {
            if (*p == '"') p = skipString(p);
            else if (*p == '{') ++depth;
            else if (*p == '}') --depth;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') ++p;
    return p;
}

static inline bool parseIntFast(const char* str, int& out) {
    char* end;
    out = (int)strtol(str, &end, 10);
    return end != str;
}

static inline bool parseDoubleFast(const char* str, double& out) {
    char* end;
    out = strtod(str, &end);
    return end != str;
}

// ============================================================
// 编译期哈希（与 chart_parser.cpp 运行时算法一致）
// ============================================================

constexpr unsigned int hashStrC(const char* s, size_t len, unsigned int h) {
    return len == 0 ? h : hashStrC(s + 1, len - 1, h * 31 + (unsigned char)*s);
}
constexpr unsigned int hashStr(const char* s, size_t len) {
    return hashStrC(s, len, 0);
}
#define HASH_OF(s) (hashStr(s, sizeof(s) - 1))

static constexpr unsigned int HASH_formatVersion           = HASH_OF("formatVersion");
static constexpr unsigned int HASH_offset                  = HASH_OF("offset");
static constexpr unsigned int HASH_judgeLineList           = HASH_OF("judgeLineList");

static constexpr unsigned int HASH_bpm                     = HASH_OF("bpm");
static constexpr unsigned int HASH_notesAbove              = HASH_OF("notesAbove");
static constexpr unsigned int HASH_notesBelow              = HASH_OF("notesBelow");
static constexpr unsigned int HASH_speedEvents             = HASH_OF("speedEvents");
static constexpr unsigned int HASH_judgeLineMoveEvents     = HASH_OF("judgeLineMoveEvents");
static constexpr unsigned int HASH_judgeLineRotateEvents   = HASH_OF("judgeLineRotateEvents");
static constexpr unsigned int HASH_judgeLineDisappearEvents= HASH_OF("judgeLineDisappearEvents");

static constexpr unsigned int HASH_type                    = HASH_OF("type");
static constexpr unsigned int HASH_time                    = HASH_OF("time");
static constexpr unsigned int HASH_holdTime                = HASH_OF("holdTime");
static constexpr unsigned int HASH_positionX               = HASH_OF("positionX");
static constexpr unsigned int HASH_speed                   = HASH_OF("speed");
static constexpr unsigned int HASH_startTime               = HASH_OF("startTime");
static constexpr unsigned int HASH_endTime                 = HASH_OF("endTime");
static constexpr unsigned int HASH_start                   = HASH_OF("start");
static constexpr unsigned int HASH_end                     = HASH_OF("end");
static constexpr unsigned int HASH_start2                  = HASH_OF("start2");
static constexpr unsigned int HASH_end2                    = HASH_OF("end2");
static constexpr unsigned int HASH_value                   = HASH_OF("value");

// ---- BlockArea 相关（Phigros 4.0.0+ 新增）----
static constexpr unsigned int HASH_blockAreaList           = HASH_OF("blockAreaList");
static constexpr unsigned int HASH_topRightPercentage      = HASH_OF("topRightPercentage");
static constexpr unsigned int HASH_bottomLeftPercentage    = HASH_OF("bottomLeftPercentage");
static constexpr unsigned int HASH_appearTime              = HASH_OF("appearTime");
static constexpr unsigned int HASH_enableTime              = HASH_OF("enableTime");
static constexpr unsigned int HASH_disableTime             = HASH_OF("disableTime");
static constexpr unsigned int HASH_disappearTime           = HASH_OF("disappearTime");
static constexpr unsigned int HASH_isSubtract              = HASH_OF("isSubtract");
static constexpr unsigned int HASH_rotateEvents            = HASH_OF("rotateEvents");
static constexpr unsigned int HASH_moveEvents              = HASH_OF("moveEvents");
static constexpr unsigned int HASH_scaleEvents             = HASH_OF("scaleEvents");
static constexpr unsigned int HASH_anchor                  = HASH_OF("anchor");
static constexpr unsigned int HASH_easeType                = HASH_OF("easeType");
static constexpr unsigned int HASH_rotation                = HASH_OF("rotation");
static constexpr unsigned int HASH_endPosition             = HASH_OF("endPosition");
static constexpr unsigned int HASH_easeTypeX               = HASH_OF("easeTypeX");
static constexpr unsigned int HASH_easeTypeY               = HASH_OF("easeTypeY");
static constexpr unsigned int HASH_scale                   = HASH_OF("scale");
static constexpr unsigned int HASH_x                       = HASH_OF("x");
static constexpr unsigned int HASH_y                       = HASH_OF("y");

#undef HASH_OF

// ============================================================
// Python 语义取模 / 向下取整除法（v1 整数坐标解码用）
// ============================================================

static inline int pyMod(int v, int m) {
    int r = v % m;
    if (r != 0 && ((r < 0) != (m < 0))) r += m;
    return r;
}
static inline int pyFloorDiv(int v, int m) {
    return (v - pyMod(v, m)) / m;
}

// ============================================================
// 官方坐标转RPE 口径
// ============================================================

static inline float officialPosXToRpe(float px) {
    return px * 75.9375f;
}

static inline float officialV3XToRpe(float v) { return (v - 0.5f) * 1350.0f; }
static inline float officialV3YToRpe(float v) { return (v - 0.5f) * 900.0f; }

static inline float officialV1XToRpe(int xRaw) {
    return ((float)xRaw - 440.0f) * (1350.0f / 880.0f);
}
static inline float officialV1YToRpe(int yRaw) {
    return ((float)yRaw - 260.0f) * (900.0f / 520.0f);
}

// ============================================================
// 时间换算
// ============================================================

static RPETime officialTimeToRpe(double t) {
    RPETime r;
    double bf = t / 32.0;
    double bi = std::floor(bf);
    r.beat = (int)bi;
    double frac = bf - bi;
    int num = (int)std::round(frac * 32.0);
    if (num >= 32) { num -= 32; r.beat++; }
    if (num < 0)   { num += 32; r.beat--; }
    r.numerator = num;
    r.denominator = 32;
    return r;
}

// 官方 type → 现有 ChartNote.type（RPE 口径）
static inline int officialTypeToRpe(int t) {
    switch (t) {
        case 1: return 1;
        case 2: return 4;
        case 3: return 2;
        case 4: return 3;
        default: return 1;
    }
}

static void stitchLineEvents(std::vector<LineEvent>& evs) {
    if (evs.size() < 2) return;

    std::vector<LineEvent> result;
    result.reserve(evs.size() * 2);
    result.push_back(evs[0]);

    for (size_t i = 1; i < evs.size(); ++i) {
        const LineEvent& prev = result.back();
        const LineEvent& cur  = evs[i];

        const float pe = prev.endTime.toFloat();
        const float cs = cur.startTime.toFloat();

        if (cs > pe + 1e-4f &&
            std::fabs(prev.endValue - cur.startValue) > 1e-4f) {
            LineEvent bridge;
            bridge.startTime  = prev.endTime;
            bridge.endTime    = cur.startTime;
            bridge.startValue = prev.endValue;
            bridge.endValue   = cur.startValue;
            bridge.easingType = EASE_LINEAR;
            result.push_back(bridge);
        }

        result.push_back(cur);
    }

    evs = std::move(result);
}

// ============================================================
// Note 数组解析
// ============================================================

static const char* parseOfficialNotes(const char* p,
                                      std::vector<ChartNote>& notes,
                                      bool above) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;

    if (notes.capacity() < 128) notes.reserve(128);

    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;

        ChartNote note;
        note.above     = above;
        note.type      = 1;
        note.positionX = 0.0f;
        note.speed     = 1.0f;
        note.size      = 1.0f;
        note.alpha     = 255.0f;
        note.yOffset   = 0.0f;
        note.isFake    = false;

        int    officialType = 1;
        double timeVal      = 0.0;
        double holdTimeVal  = 0.0;
        float  positionXVal = 0.0f;
        float  speedVal     = 1.0f;

        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);

            if (h == HASH_type) {
                parseIntFast(p, officialType);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_time) {
                parseDoubleFast(p, timeVal);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_holdTime) {
                parseDoubleFast(p, holdTimeVal);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_positionX) {
                double v; parseDoubleFast(p, v);
                positionXVal = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_speed) {
                double v; parseDoubleFast(p, v);
                speedVal = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else {
                p = skipValue(p);
            }

            p = skipWS(p);
            if (*p == ',') ++p;
        }

        note.type      = officialTypeToRpe(officialType);
        note.startTime = officialTimeToRpe(timeVal);
        // 与 PGR 一致：hold（官方 type 3）的 speed 恒为 1.0，其余用原值
        note.speed     = (officialType == 3) ? 1.0f : speedVal;
        note.positionX = officialPosXToRpe(positionXVal);

        // 与 PGR 一致：hold 的 endTime 原样保留，绝不截断
        if (officialType == 3 && holdTimeVal > 0.0) {
            note.endTime = officialTimeToRpe(timeVal + holdTimeVal);
        } else {
            note.endTime = note.startTime;
        }

        notes.push_back(note);

        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

// ============================================================
// speed / rotate / disappear 事件
// ============================================================

static const char* parseSimpleLineEvents(const char* p,
                                         std::vector<LineEvent>& events,
                                         float scale,
                                         bool stitchGaps = false) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;

    if (events.capacity() < 8) events.reserve(8);

    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;

        LineEvent ev;
        ev.easingType = EASE_LINEAR;
        bool hasStartTime = false, hasEndTime = false;

        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);

            if (h == HASH_startTime) {
                double t; parseDoubleFast(p, t);
                ev.startTime = officialTimeToRpe(t);
                hasStartTime = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_endTime) {
                double t; parseDoubleFast(p, t);
                ev.endTime = officialTimeToRpe(t);
                hasEndTime = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_start) {
                double v; parseDoubleFast(p, v);
                ev.startValue = (float)v * scale;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_end) {
                double v; parseDoubleFast(p, v);
                ev.endValue = (float)v * scale;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_value) {
                double v; parseDoubleFast(p, v);
                ev.startValue = (float)v * scale;
                ev.endValue   = (float)v * scale;
                while (*p && *p != ',' && *p != '}') ++p;
            } else {
                p = skipValue(p);
            }

            p = skipWS(p);
            if (*p == ',') ++p;
        }

        if (hasStartTime && hasEndTime) events.push_back(ev);

        p = skipWS(p);
        if (*p == ',') ++p;
    }

    if (stitchGaps) stitchLineEvents(events);
    return p;
}

// ============================================================
// judgeLineMoveEvents
// ============================================================

static const char* parseMoveEvents(const char* p,
                                   std::vector<LineEvent>& moveXEvents,
                                   std::vector<LineEvent>& moveYEvents,
                                   int formatVersion) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;

    if (moveXEvents.capacity() < 8) moveXEvents.reserve(8);
    if (moveYEvents.capacity() < 8) moveYEvents.reserve(8);

    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;

        LineEvent ex, ey;
        ex.easingType = EASE_LINEAR;
        ey.easingType = EASE_LINEAR;

        bool hasStartTime = false, hasEndTime = false;
        int   startInt = 0, endInt = 0;
        float startF = 0, endF = 0, start2F = 0, end2F = 0;
        bool  hasStart2 = false, hasEnd2 = false;

        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);

            if (h == HASH_startTime) {
                double t; parseDoubleFast(p, t);
                ex.startTime = officialTimeToRpe(t);
                ey.startTime = ex.startTime;
                hasStartTime = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_endTime) {
                double t; parseDoubleFast(p, t);
                ex.endTime = officialTimeToRpe(t);
                ey.endTime = ex.endTime;
                hasEndTime = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_start) {
                if (formatVersion == 1) {
                    parseIntFast(p, startInt);
                } else {
                    double v; parseDoubleFast(p, v);
                    startF = (float)v;
                }
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_end) {
                if (formatVersion == 1) {
                    parseIntFast(p, endInt);
                } else {
                    double v; parseDoubleFast(p, v);
                    endF = (float)v;
                }
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_start2) {
                double v; parseDoubleFast(p, v);
                start2F = (float)v;
                hasStart2 = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_end2) {
                double v; parseDoubleFast(p, v);
                end2F = (float)v;
                hasEnd2 = true;
                while (*p && *p != ',' && *p != '}') ++p;
            } else {
                p = skipValue(p);
            }

            p = skipWS(p);
            if (*p == ',') ++p;
        }

        if (hasStartTime && hasEndTime) {
            if (formatVersion == 1) {
                int sx = pyFloorDiv(startInt, 1000);
                int sy = pyMod(startInt, 1000);
                int exv = pyFloorDiv(endInt, 1000);
                int eyv = pyMod(endInt, 1000);

                ex.startValue = officialV1XToRpe(sx);
                ex.endValue   = officialV1XToRpe(exv);
                ey.startValue = officialV1YToRpe(sy);
                ey.endValue   = officialV1YToRpe(eyv);
            } else {
                ex.startValue = officialV3XToRpe(startF);
                ex.endValue   = officialV3XToRpe(endF);
                // 修复：缺省值 0.5f → 0.0f，与 Rust serde default 对齐
                ey.startValue = officialV3YToRpe(hasStart2 ? start2F : 0.0f);
                ey.endValue   = officialV3YToRpe(hasEnd2   ? end2F   : 0.0f);
            }
            moveXEvents.push_back(ex);
            moveYEvents.push_back(ey);
        }

        p = skipWS(p);
        if (*p == ',') ++p;
    }

    // 修复：补平事件之间的空隙，让数值连续
    stitchLineEvents(moveXEvents);
    stitchLineEvents(moveYEvents);
    return p;
}

// ============================================================
// BlockArea （系Phigros 4.0.0+ 官方新增）
// ============================================================

static void parseCoordinateObject(const char*& p, float& outX, float& outY) {
    p = skipWS(p);
    if (*p != '{') return;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') break;
        const char* ks = p + 1;
        p = skipString(p);
        size_t kl = p - ks;
        unsigned int h = hashStr(ks, kl);
        ++p; p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);
        if (h == HASH_x) {
            double v; parseDoubleFast(p, v); outX = (float)v;
            while (*p && *p != ',' && *p != '}') ++p;
        } else if (h == HASH_y) {
            double v; parseDoubleFast(p, v); outY = (float)v;
            while (*p && *p != ',' && *p != '}') ++p;
        } else {
            p = skipValue(p);
        }
        p = skipWS(p);
        if (*p == ',') ++p;
    }
}

static const char* parseBlockAreaRotateEvents(const char* p,
                                              std::vector<BlockAreaRotateEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        BlockAreaRotateEvent ev;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);
            if (h == HASH_anchor) {
                parseCoordinateObject(p, ev.anchorX, ev.anchorY);
            } else if (h == HASH_time) {
                double v; parseDoubleFast(p, v); ev.time = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easeType) {
                parseIntFast(p, ev.easingType);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_rotation) {
                double v; parseDoubleFast(p, v); ev.rotation = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else {
                p = skipValue(p);
            }
            p = skipWS(p);
            if (*p == ',') ++p;
        }
        events.push_back(ev);
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

static const char* parseBlockAreaMoveEvents(const char* p,
                                            std::vector<BlockAreaMoveEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        BlockAreaMoveEvent ev;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);
            if (h == HASH_endPosition) {
                parseCoordinateObject(p, ev.endX, ev.endY);
            } else if (h == HASH_time) {
                double v; parseDoubleFast(p, v); ev.time = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easeTypeX) {
                parseIntFast(p, ev.easingTypeX);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easeTypeY) {
                parseIntFast(p, ev.easingTypeY);
                while (*p && *p != ',' && *p != '}') ++p;
            } else {
                p = skipValue(p);
            }
            p = skipWS(p);
            if (*p == ',') ++p;
        }
        events.push_back(ev);
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

static const char* parseBlockAreaScaleEvents(const char* p,
                                             std::vector<BlockAreaScaleEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        BlockAreaScaleEvent ev;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);
            if (h == HASH_anchor) {
                parseCoordinateObject(p, ev.anchorX, ev.anchorY);
            } else if (h == HASH_time) {
                double v; parseDoubleFast(p, v); ev.time = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easeTypeX) {
                parseIntFast(p, ev.easingTypeX);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easeTypeY) {
                parseIntFast(p, ev.easingTypeY);
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_scale) {
                parseCoordinateObject(p, ev.scaleX, ev.scaleY);
            } else {
                p = skipValue(p);
            }
            p = skipWS(p);
            if (*p == ',') ++p;
        }
        events.push_back(ev);
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

static const char* parseBlockAreaList(const char* p, std::vector<BlockArea>& blockAreas) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    blockAreas.reserve(16);
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p == 'n' && strncmp(p, "null", 4) == 0) {
            p += 4;
            p = skipWS(p);
            if (*p == ',') ++p;
            continue;
        }
        if (*p != '{') {
            p = skipValue(p);
            p = skipWS(p);
            if (*p == ',') ++p;
            continue;
        }
        ++p;
        BlockArea area;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashStr(ks, kl);
            ++p; p = skipWS(p);
            if (*p == ':') ++p;
            p = skipWS(p);

            if (h == HASH_topRightPercentage) {
                parseCoordinateObject(p, area.topRightX, area.topRightY);
            } else if (h == HASH_bottomLeftPercentage) {
                parseCoordinateObject(p, area.bottomLeftX, area.bottomLeftY);
            } else if (h == HASH_appearTime) {
                double v; parseDoubleFast(p, v); area.appearTime = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_enableTime) {
                double v; parseDoubleFast(p, v); area.enableTime = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_disableTime) {
                double v; parseDoubleFast(p, v); area.disableTime = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_disappearTime) {
                double v; parseDoubleFast(p, v); area.disappearTime = (float)v;
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_isSubtract) {
                if (strncmp(p, "true", 4) == 0) {
                    area.isSubtract = true;
                } else if (strncmp(p, "false", 5) == 0) {
                    area.isSubtract = false;
                } else {
                    int v = 0;
                    if (parseIntFast(p, v)) area.isSubtract = (v != 0);
                }
                while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_rotateEvents) {
                p = parseBlockAreaRotateEvents(p, area.rotateEvents);
            } else if (h == HASH_moveEvents) {
                p = parseBlockAreaMoveEvents(p, area.moveEvents);
            } else if (h == HASH_scaleEvents) {
                p = parseBlockAreaScaleEvents(p, area.scaleEvents);
            } else {
                p = skipValue(p);
            }

            p = skipWS(p);
            if (*p == ',') ++p;
        }
        // Rust normalizes keyframes into time order before evaluating them.
        std::stable_sort(area.rotateEvents.begin(), area.rotateEvents.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
        std::stable_sort(area.moveEvents.begin(), area.moveEvents.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
        std::stable_sort(area.scaleEvents.begin(), area.scaleEvents.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
        blockAreas.push_back(std::move(area));
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

// ============================================================
// 单条判定线解析
// ============================================================

static const char* parseOfficialJudgeLine(const char* p,
                                          JudgeLine& line,
                                          float& outBPM,
                                          int formatVersion) {
    p = skipWS(p);
    if (*p != '{') return p;
    ++p;

    line.moveXEvents.reserve(64);
    line.moveYEvents.reserve(64);
    line.rotateEvents.reserve(32);
    line.alphaEvents.reserve(32);
    line.speedEvents.reserve(64);

    outBPM = 120.0f;

    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') break;
        const char* ks = p + 1;
        p = skipString(p);
        size_t kl = p - ks;
        unsigned int h = hashStr(ks, kl);
        ++p; p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);

        if (h == HASH_bpm) {
            double v; parseDoubleFast(p, v);
            outBPM = (float)v;
            while (*p && *p != ',' && *p != '}') ++p;
        } else if (h == HASH_notesAbove) {
            p = parseOfficialNotes(p, line.notes, true);
        } else if (h == HASH_notesBelow) {
            p = parseOfficialNotes(p, line.notes, false);
        } else if (h == HASH_speedEvents) {
            // speed 事件不做桥接，交给 integralSpeed 的"延续上一速度"逻辑
            p = parseSimpleLineEvents(p, line.speedEvents, PGR_SPEED_SCALE, false);

            if (!line.speedEvents.empty()) {
                line.speedEvents[0].startTime = RPETime{};
            }
        } else if (h == HASH_judgeLineMoveEvents) {
            p = parseMoveEvents(p, line.moveXEvents, line.moveYEvents, formatVersion);
        } else if (h == HASH_judgeLineRotateEvents) {
            // rotate 事件做桥接，对齐 Rust 的关键帧连续插值
            p = parseSimpleLineEvents(p, line.rotateEvents, -1.0f, true);
        } else if (h == HASH_judgeLineDisappearEvents) {
            // alpha 事件做桥接，同上
            p = parseSimpleLineEvents(p, line.alphaEvents, 255.0f, true);
        } else {
            p = skipValue(p);
        }

        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

// ============================================================
// 顶层解析
// ============================================================

bool parseOfficialChartFromString(const std::string& jsonStr, Chart& outChart) {
    outChart = Chart();
    outChart.officialFormat = true;
    outChart.judgeLines.reserve(64);
    outChart.bpmList.reserve(16);
    outChart.blockAreas.reserve(16);

    const char* p = jsonStr.c_str();
    p = skipWS(p);
    if (*p != '{') {
        std::cerr << "[OfficialParser] ERROR: JSON does not start with '{'" << std::endl;
        return false;
    }
    ++p;

    int   formatVersion = 3;
    float chartBPM      = 120.0f;
    bool  gotBPM        = false;
    bool  hasJudgeLineList = false;

    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') {
            std::cerr << "[OfficialParser] ERROR: Expected key string" << std::endl;
            return false;
        }
        const char* ks = p + 1;
        p = skipString(p);
        size_t kl = p - ks;
        unsigned int h = hashStr(ks, kl);
        ++p; p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);

        if (h == HASH_formatVersion) {
            parseIntFast(p, formatVersion);
            while (*p && *p != ',' && *p != '}') ++p;
        } else if (h == HASH_offset) {
            double v; parseDoubleFast(p, v);
            outChart.meta.offset = (float)v;
            while (*p && *p != ',' && *p != '}') ++p;
        } else if (h == HASH_blockAreaList) {
            p = parseBlockAreaList(p, outChart.blockAreas);
        } else if (h == HASH_judgeLineList) {
            hasJudgeLineList = true;
            p = skipWS(p);
            if (*p != '[') {
                std::cerr << "[OfficialParser] ERROR: judgeLineList not array" << std::endl;
                return false;
            }
            ++p;
            int lineIdx = 0;
            while (true) {
                p = skipWS(p);
                if (*p == ']') { ++p; break; }
                if (*p == '{') {
                    JudgeLine line;
                    float lineBPM = 120.0f;
                    p = parseOfficialJudgeLine(p, line, lineBPM, formatVersion);
                    outChart.judgeLines.push_back(std::move(line));
                    if (!gotBPM) { chartBPM = lineBPM; gotBPM = true; }
                    lineIdx++;
                } else if (*p == 'n' && strncmp(p, "null", 4) == 0) {
                    p += 4;
                } else {
                    p = skipValue(p);
                }
                p = skipWS(p);
                if (*p == ',') ++p;
            }
        } else {
            p = skipValue(p);
        }

        p = skipWS(p);
        if (*p == ',') ++p;
    }

    if (!hasJudgeLineList) {
        std::cerr << "[OfficialParser] ERROR: missing judgeLineList" << std::endl;
        return false;
    }
    if (outChart.judgeLines.empty()) {
        std::cerr << "[OfficialParser] ERROR: judgeLineList empty" << std::endl;
        return false;
    }

    // 官方所有判定线共用一个 BPM → 单条 BPMInfo
    BPMInfo bi;
    bi.bpm       = (chartBPM > 0.0f) ? chartBPM : 120.0f;
    bi.startTime = RPETime{};
    outChart.bpmList.push_back(bi);

    // ============================================================
    // max_time 处理（对齐 PGR 语义）
    // ============================================================
    {
        float maxNoteSec = 0.0f;
        for (const auto& line : outChart.judgeLines) {
            for (const auto& n : line.notes) {
                float s = outChart.timeToSeconds(n.startTime);
                if (s > maxNoteSec) maxNoteSec = s;
            }
        }
        float maxTimeSec = maxNoteSec + 1.0f;
        outChart.maxAllowedBeat = maxTimeSec * bi.bpm / 60.0f;

        std::cerr << "[OfficialParser] max_time=" << maxTimeSec
                  << " sec, maxAllowedBeat=" << outChart.maxAllowedBeat
                  << std::endl;
    }

    // 计算谱面时长（用于进度条）
    {
        float lastBeat = 0.0f;
        for (const auto& line : outChart.judgeLines) {
            for (const auto& n : line.notes) {
                float endB = n.endTime.toFloat();
                if (endB > lastBeat) lastBeat = endB;
            }
        }
        if (bi.bpm > 0.0f && lastBeat > 0.0f) {
            outChart.meta.duration = lastBeat * 60.0f / bi.bpm + 2.0f;
            std::cerr << "[OfficialParser] Estimated duration: "
                      << outChart.meta.duration
                      << " sec (lastBeat=" << lastBeat
                      << ", bpm=" << bi.bpm << ")" << std::endl;
        }
    }

    outChart.sortAllEvents();

    std::cerr << "[OfficialParser] Parsed formatVersion=" << formatVersion
              << ", bpm=" << bi.bpm
              << ", lines=" << outChart.judgeLines.size()
              << ", blockAreas=" << outChart.blockAreas.size() << std::endl;

    return true;
}

// ============================================================
// 文件入口
// ============================================================

// 64 位安全的整文件读取，official / pec 解析器共用
bool readChartFileToString(const std::string& path, std::string& out) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) {
        std::cerr << "[ChartParser] ERROR: Failed to open: " << path << std::endl;
        return false;
    }

    PHI_FSEEK64(file, 0, SEEK_END);
    int64_t size = (int64_t)PHI_FTELL64(file);
    if (size <= 0) {
        std::cerr << "[ChartParser] ERROR: empty or unseekable: "
                  << path << " (size=" << size << ")" << std::endl;
        fclose(file);
        return false;
    }
    if (size > MAX_CHART_FILE_SIZE_BYTES) {
        std::cerr << "[ChartParser] ERROR: file too large ("
                  << size << " bytes, limit=" << MAX_CHART_FILE_SIZE_BYTES
                  << "): " << path << std::endl;
        fclose(file);
        return false;
    }

    PHI_FSEEK64(file, 0, SEEK_SET);

    try {
        out.resize((size_t)size);
    } catch (const std::bad_alloc&) {
        std::cerr << "[ChartParser] ERROR: out of memory reserving "
                  << size << " bytes" << std::endl;
        fclose(file);
        return false;
    }

    size_t rd = fread(&out[0], 1, (size_t)size, file);
    fclose(file);
    if (rd != (size_t)size) {
        std::cerr << "[ChartParser] ERROR: short read ("
                  << rd << "/" << size << ")" << std::endl;
        return false;
    }
    return true;
}

bool parseOfficialChartFromFile(const std::string& jsonPath, Chart& outChart) {
    std::string jsonStr;
    if (!readChartFileToString(jsonPath, jsonStr)) return false;
    return parseOfficialChartFromString(jsonStr, outChart);
}

// ============================================================
// 目录入口
// ============================================================

#ifdef _WIN32
    #include <windows.h>
#else
    #include <dirent.h>
    #include <sys/stat.h>
#endif

static bool fileExists(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (f) { fclose(f); return true; }
    return false;
}

static bool endsWithCI(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        char a = s[off + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return false;
    }
    return true;
}

static std::vector<std::string> listJsonFiles(const std::string& dir) {
    std::vector<std::string> result;
#ifdef _WIN32
    std::string pattern = dir + "/*.json";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                result.push_back(fd.cFileName);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::string pattern2 = dir + "/*.JSON";
    HANDLE h2 = FindFirstFileA(pattern2.c_str(), &fd);
    if (h2 != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::string name = fd.cFileName;
                bool dup = false;
                for (const auto& r : result) if (r == name) { dup = true; break; }
                if (!dup) result.push_back(name);
            }
        } while (FindNextFileA(h2, &fd));
        FindClose(h2);
    }
#else
    DIR* d = opendir(dir.c_str());
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_type != DT_REG) continue;
            std::string name = e->d_name;
            if (endsWithCI(name, ".json")) result.push_back(name);
        }
        closedir(d);
    }
#endif
    std::sort(result.begin(), result.end());
    return result;
}

static std::string baseNameNoExt(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    return name;
}

bool parseOfficialChartFromDirectory(const std::string& dir, Chart& outChart) {
    outChart = Chart();

    ChartMeta meta;
    bool hasInfo = parsePackInfo(dir, meta);

    std::string jsonPath;
    if (hasInfo && !meta.chartPath.empty()) {
        std::string c = dir + "/" + meta.chartPath;
        if (fileExists(c)) jsonPath = c;
    }
    if (jsonPath.empty() && hasInfo && !meta.songPath.empty()) {
        std::string base = baseNameNoExt(meta.songPath);
        std::string c1 = dir + "/" + base + ".json";
        std::string c2 = dir + "/" + base + ".JSON";
        if (fileExists(c1))      jsonPath = c1;
        else if (fileExists(c2)) jsonPath = c2;
    }
    if (jsonPath.empty()) {
        auto jsons = listJsonFiles(dir);
        if (!jsons.empty()) jsonPath = dir + "/" + jsons[0];
    }
    if (jsonPath.empty()) {
        std::cerr << "[OfficialParser] ERROR: No JSON in: " << dir << std::endl;
        return false;
    }

    if (!parseOfficialChartFromFile(jsonPath, outChart)) return false;

    if (hasInfo) {
        if (!meta.name.empty())           outChart.meta.name           = meta.name;
        if (!meta.level.empty())          outChart.meta.level          = meta.level;
        if (!meta.composer.empty())       outChart.meta.composer       = meta.composer;
        if (!meta.charter.empty())        outChart.meta.charter        = meta.charter;
        if (!meta.illustrator.empty())    outChart.meta.illustrator    = meta.illustrator;
        if (!meta.songPath.empty())       outChart.meta.songPath       = meta.songPath;
        if (!meta.backgroundPath.empty()) outChart.meta.backgroundPath = meta.backgroundPath;
        if (!meta.chartPath.empty())      outChart.meta.chartPath      = meta.chartPath;
        if (meta.difficulty > 0)          outChart.meta.difficulty     = meta.difficulty;
        if (meta.duration > 0.0f)         outChart.meta.duration       = meta.duration;
        if (meta.offset != 0.0f)          outChart.meta.offset         = meta.offset;
        if (!meta.tip.empty())            outChart.meta.tip            = meta.tip;
        if (meta.aspectRatio > 0.0f)      outChart.meta.aspectRatio    = meta.aspectRatio;
        if (meta.lineLength > 0.0f)       outChart.meta.lineLength     = meta.lineLength;
        if (meta.backgroundDim >= 0.0f)   outChart.meta.backgroundDim  = meta.backgroundDim;
    }

    if (outChart.meta.difficulty <= 0) {
        const std::string& lv = outChart.meta.level;
        int parsed = 0; bool found = false;
        for (char c : lv) {
            if (c >= '0' && c <= '9') { parsed = parsed * 10 + (c - '0'); found = true; }
            else if (found) break;
        }
        outChart.meta.difficulty = found ? parsed : 0;
    }

    return true;
}

// ============================================================
// 自动格式检测
// ============================================================

static bool looksLikeOfficialFormat(const std::string& s) {
    size_t scanLen = s.size();

    size_t po = std::string::npos, pr = std::string::npos;

    static const char* officialKeys[] = {
        "\"notesAbove\"", "\"notesBelow\"",
        "\"judgeLineMoveEvents\"", "\"judgeLineDisappearEvents\""
    };
    static const char* rpeKeys[] = {
        "\"eventLayers\"", "\"extended\"",
        "\"posControl\"", "\"sizeControl\""
    };

    for (auto k : officialKeys) {
        size_t p = s.find(k, 0);
        if (p != std::string::npos && p < scanLen) {
            if (po == std::string::npos || p < po) po = p;
        }
    }
    for (auto k : rpeKeys) {
        size_t p = s.find(k, 0);
        if (p != std::string::npos && p < scanLen) {
            if (pr == std::string::npos || p < pr) pr = p;
        }
    }

    if (po == std::string::npos && pr == std::string::npos) return false;
    if (po == std::string::npos) return false;
    if (pr == std::string::npos) return true;
    return po < pr;
}

// RPEN (RPE-Next) 没有独立后缀，仍装在 .pez 里；用其特有字段识别，
// 解析仍走 RPE 的 parseChartFromString（其中已处理 RPEN 版 blockAreaList）。
static bool looksLikeRpenFormat(const std::string& s) {
    return s.find("\"rpeNextEditTime\"") != std::string::npos;
}

// PE 老格式是逐行空白分隔的指令文本，首个非空白字符既不是 '{' 也不是 '['
static bool looksLikePecFormat(const std::string& s) {
    size_t i = 0;
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF &&
        (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        i = 3;
    }
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    if (i >= s.size()) return false;
    return s[i] != '{' && s[i] != '[';
}

bool parseChartAutoFromString(const std::string& text, Chart& outChart) {
    if (looksLikePecFormat(text)) {
        std::cerr << "[ChartParser] Detected PEC format" << std::endl;
        return parsePecChartFromString(text, outChart);
    }
    if (looksLikeOfficialFormat(text)) {
        std::cerr << "[ChartParser] Detected OFFICIAL format" << std::endl;
        return parseOfficialChartFromString(text, outChart);
    }
    if (looksLikeRpenFormat(text)) {
        std::cerr << "[ChartParser] Detected RPEN (RPE-Next) format" << std::endl;
        return parseChartFromString(text, outChart);
    }
    std::cerr << "[ChartParser] Detected RPE format" << std::endl;
    return parseChartFromString(text, outChart);
}

bool parseChartAutoFromFile(const std::string& chartPath, Chart& outChart) {
    std::string s;
    if (!readChartFileToString(chartPath, s)) return false;

    double t0 = (double)clock() / CLOCKS_PER_SEC;
    // .pec 扩展名直接判定，不必先看内容（PE 文本首行是 offset 数字）
    bool ok = endsWithCI(chartPath, ".pec")
        ? parsePecChartFromString(s, outChart)
        : parseChartAutoFromString(s, outChart);
    double t1 = (double)clock() / CLOCKS_PER_SEC;

    int64_t noteCount = 0;
    for (const auto& ln : outChart.judgeLines) noteCount += (int64_t)ln.notes.size();

    std::cerr << "[ChartParser] Parsed " << (s.size() / 1024 / 1024) << " MB in "
              << (t1 - t0) << " s, lines=" << outChart.judgeLines.size()
              << ", notes=" << noteCount
              << ", blockAreas=" << outChart.blockAreas.size() << std::endl;

    return ok;
}
