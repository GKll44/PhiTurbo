// ============================================================
// pec_parser.cpp
//   PE / PhiEdit 老格式解析器。
// ============================================================

#include "pec_parser.h"
#include "easing.h"
#include "official_parser.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

// ============================================================
// 单位换算
// ============================================================
static const float PEC_SPEED_TO_RPE = 45.0f * 0.83175f / (10.0f * 5.85f);

static const float PEC_EPS = 1e-5f;

static inline bool pecIsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static inline bool pecIsDigit(char c) {
    return c >= '0' && c <= '9';
}
static bool pecTimeFromToken(const char* s, const char* e, RPETime& out) {
    const char* p = s;
    bool neg = false;
    if (p < e && (*p == '-' || *p == '+')) { neg = (*p == '-'); ++p; }

    long long ip = 0;
    bool hasInt = false;
    while (p < e && pecIsDigit(*p)) {
        if (ip < 100000000LL) ip = ip * 10 + (*p - '0');
        hasInt = true;
        ++p;
    }

    long long num = 0, den = 1;
    if (p < e && *p == '.') {
        ++p;
        while (p < e && pecIsDigit(*p)) {
            if (den <= 100000000LL) { num = num * 10 + (*p - '0'); den *= 10; }
            ++p;
        }
    }

    if (hasInt && p == e) {
        out.beat = (int)(neg ? -ip : ip);
        out.numerator = (int)(neg ? -num : num);
        out.denominator = (int)den;
        return true;
    }

    // 少见的写法（科学计数法等）：strtod 后按 1e-6 拍量化
    char buf[64];
    size_t n = (size_t)(e - s);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    char* stop = NULL;
    double v = strtod(buf, &stop);
    if (stop == buf) return false;
    long long b = (long long)v;
    double frac = v - (double)b;
    long long q = (long long)(frac * 1000000.0 + (frac < 0.0 ? -0.5 : 0.5));
    out.beat = (int)b;
    out.numerator = (int)q;
    out.denominator = 1000000;
    return true;
}

static int pecTweenToEasing(long tweenId) {
    if (tweenId <= 1 || tweenId >= 30) return EASE_LINEAR;
    return (int)tweenId;
}

namespace {

// 一个 PEC 事件：单点（start == end）或插值区间
struct PecEvent {
    RPETime startTime;
    RPETime endTime;
    float value;     // 已完成单位换算的结束值
    int easing;      // 引擎 easing id（单点事件无所谓）
};

struct PecLine {
    std::vector<PecEvent> alphaEvents;
    std::vector<PecEvent> moveXEvents;
    std::vector<PecEvent> moveYEvents;
    std::vector<PecEvent> rotateEvents;
    std::vector<PecEvent> speedEvents;   // 恒为单点：值从该拍起保持到下一个 cv
    std::vector<ChartNote> notes;
    int lastNote = -1;                   // 供 # / & 回改上一条音符
};

struct PecParser {
    Chart& chart;
    std::vector<PecLine> lines;
    std::vector<BPMInfo> bpm;
    int lastLine;
    bool bpmLocked;
    bool failed;
    std::string errMsg;

    const char* cur;
    const char* end;

    explicit PecParser(Chart& c)
        : chart(c), lastLine(-1), bpmLocked(false), failed(false), cur(NULL), end(NULL) {}

    // ---- token 读取 ----
    bool nextToken(const char** s, const char** e) {
        while (cur < end && pecIsSpace(*cur)) ++cur;
        if (cur >= end) return false;
        *s = cur;
        while (cur < end && !pecIsSpace(*cur)) ++cur;
        *e = cur;
        return true;
    }

    bool takeIf(const char* lit) {
        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) return false;
        size_t n = strlen(lit);
        return (size_t)(e - s) == n && memcmp(s, lit, n) == 0;
    }

    void fail(const char* msg) {
        if (failed) return;
        failed = true;
        errMsg = msg;
    }

    bool takeF32(float& out) {
        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) { fail("unexpected end of line, expected a number"); return false; }
        char buf[64];
        size_t n = (size_t)(e - s);
        if (n >= sizeof(buf)) n = sizeof(buf) - 1;
        memcpy(buf, s, n);
        buf[n] = '\0';
        char* stop = NULL;
        double v = strtod(buf, &stop);
        if (stop == buf) { fail("expected a number"); return false; }
        out = (float)v;
        return true;
    }

    bool takeTime(RPETime& out) {
        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) { fail("unexpected end of line, expected a time"); return false; }
        if (!pecTimeFromToken(s, e, out)) { fail("expected a time"); return false; }
        return true;
    }

    bool takeIndex(int& out) {
        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) { fail("unexpected end of line, expected an index"); return false; }
        char buf[32];
        size_t n = (size_t)(e - s);
        if (n >= sizeof(buf)) n = sizeof(buf) - 1;
        memcpy(buf, s, n);
        buf[n] = '\0';
        char* stop = NULL;
        long v = strtol(buf, &stop, 10);
        if (stop == buf || *stop != '\0' || v < 0) { fail("expected a non-negative integer"); return false; }
        out = (int)v;
        return true;
    }

    bool takeBool01(bool& out, bool strict) {
        int v = 0;
        if (!takeIndex(v)) return false;
        if (strict && v > 1) { fail("expected 0 or 1"); return false; }
        out = (v == 1);
        return true;
    }

    bool takeTween(int& out) {
        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) { fail("unexpected end of line, expected a tween id"); return false; }
        char buf[32];
        size_t n = (size_t)(e - s);
        if (n >= sizeof(buf)) n = sizeof(buf) - 1;
        memcpy(buf, s, n);
        buf[n] = '\0';
        char* stop = NULL;
        long v = strtol(buf, &stop, 10);
        if (stop == buf || *stop != '\0') { fail("expected a tween id"); return false; }
        out = pecTweenToEasing(v);
        return true;
    }

    PecLine& getLine(int id) {
        if ((int)lines.size() <= id) {
            lines.reserve((size_t)id + 1);
            while ((int)lines.size() <= id) lines.push_back(PecLine());
        }
        return lines[id];
    }

    static bool eventStartLess(const PecEvent& a, const PecEvent& b) {
        return a.startTime.toFloat() < b.startTime.toFloat();
    }

    bool resolveEvents(const std::vector<PecEvent>& src, std::vector<LineEvent>& dst,
                       int lineId, const char* what) {
        if (src.empty()) return true;
        std::vector<PecEvent> ev = src;
        std::stable_sort(ev.begin(), ev.end(), [](const PecEvent& a, const PecEvent& b) {
            float ae = a.endTime.toFloat();
            float be = b.endTime.toFloat();
            if (ae != be) return ae < be;
            return a.startTime.toFloat() < b.startTime.toFloat();
        });

        for (size_t i = 1; i < ev.size(); ++i) {
            float prevEnd = ev[i - 1].endTime.toFloat();
            float start = ev[i].startTime.toFloat();
            if (start < prevEnd) {
                std::cerr << "[PecParser] WARN: overlap in line " << lineId << ' ' << what
                          << " events, clipping start " << start << " to " << prevEnd << std::endl;
                ev[i].startTime = ev[i - 1].endTime;
            }
        }

        dst.clear();
        dst.reserve(ev.size());
        bool haveValue = false;
        float lastValue = 0.0f;
        for (size_t i = 0; i < ev.size(); ++i) {
            LineEvent le;
            le.startTime = ev[i].startTime;
            le.endTime = ev[i].endTime;
            le.easingType = EASE_LINEAR;
            float st = le.startTime.toFloat();
            float et = le.endTime.toFloat();
            if (st == et) {
                le.startValue = ev[i].value;
                le.endValue = ev[i].value;
                lastValue = ev[i].value;
                haveValue = true;
            } else {
                if (!haveValue) {
                    std::cerr << "[PecParser] ERROR: line " << lineId << ' ' << what
                              << " events start with an interpolating event, no concrete value before it"
                              << std::endl;
                    fail("interpolating event found before a concrete value appears");
                    return false;
                }
                le.startValue = lastValue;
                le.endValue = ev[i].value;
                lastValue = ev[i].value;
                haveValue = true;
                le.easingType = ev[i].easing;
            }
            initTween(le.tw, le.easingType, 0.0f, 1.0f, 0, NULL);
            dst.push_back(le);
        }
        return true;
    }

    void buildSpeedEvents(const std::vector<PecEvent>& src, std::vector<LineEvent>& dst) {
        if (src.empty()) return;
        std::vector<PecEvent> ev = src;
        std::stable_sort(ev.begin(), ev.end(), eventStartLess);
        dst.clear();
        dst.reserve(ev.size() + 1);

        RPETime zero;
        if (ev[0].startTime.toFloat() > PEC_EPS) {
            LineEvent lead;
            lead.startTime = zero;
            lead.endTime = ev[0].startTime;
            lead.startValue = 0.0f;
            lead.endValue = 0.0f;
            lead.easingType = EASE_LINEAR;
            dst.push_back(lead);
        }
        for (size_t i = 0; i < ev.size(); ++i) {
            LineEvent se;
            se.startTime = ev[i].startTime;
            se.endTime = ev[i].startTime;
            se.startValue = ev[i].value;
            se.endValue = ev[i].value;
            se.easingType = EASE_LINEAR;
            dst.push_back(se);
        }
    }

    void runLine(const char* lineStart, const char* lineEnd, bool& offsetPending) {
        cur = lineStart;
        end = lineEnd;

        if (offsetPending) {
            float ms = 0.0f;
            if (!takeF32(ms)) return;
            chart.meta.offset = ms / 1000.0f - 0.15f;
            offsetPending = false;
            const char* s = NULL;
            const char* e = NULL;
            if (nextToken(&s, &e)) fail("unexpected extra token after offset");
            return;
        }

        const char* s = NULL;
        const char* e = NULL;
        if (!nextToken(&s, &e)) return;
        std::string cmd(s, e);
        if (cmd.size() > 2) { fail("unknown command"); return; }
        const char c0 = cmd[0];
        const char c1 = cmd.size() == 2 ? cmd[1] : '\0';

        if (c0 == 'b') {
            if (cmd != "bp") { fail("unknown command"); return; }
            if (bpmLocked) { fail("bp after events/notes were already parsed"); return; }
            RPETime t;
            float bpmv = 0.0f;
            if (!takeTime(t)) return;
            if (!takeF32(bpmv)) return;
            BPMInfo info;
            info.bpm = bpmv;
            info.startTime = t;
            bpm.push_back(info);
        } else if (c0 == 'n') {
            if (cmd.size() != 2 || c1 < '1' || c1 > '4') { fail("unknown command"); return; }
            bpmLocked = true;
            int lineId = 0;
            if (!takeIndex(lineId)) return;
            lastLine = lineId;
            PecLine& ln = getLine(lineId);
            ChartNote note;
            note.type = c1 - '0';
            if (!takeTime(note.startTime)) return;
            if (note.type == 2) {
                if (!takeTime(note.endTime)) return;
            } else {
                note.endTime = note.startTime;   // 引擎只在 hold 上用 endTime，这里保持等价
            }
            float posX = 0.0f;
            if (!takeF32(posX)) return;
            note.positionX = posX / 1024.0f * 675.0f;
            if (!takeBool01(note.above, false)) return;
            if (!takeBool01(note.isFake, true)) return;

            if (takeIf("#")) {
                float spd = 0.0f;
                if (!takeF32(spd)) return;
                note.speed = spd;
            }
            if (takeIf("&")) {
                float size = 0.0f;
                if (!takeF32(size)) return;
                if (std::fabs(size - 1.0f) >= PEC_EPS) note.size = size;
            }
            ln.lastNote = (int)ln.notes.size();
            ln.notes.push_back(note);
        } else if (c0 == '#' || c0 == '&') {
            if (cmd.size() != 1) { fail("unknown command"); return; }
            if (lastLine < 0 || lines[lastLine].lastNote < 0) { fail("no notes inserted yet"); return; }
            ChartNote& note = lines[lastLine].notes[lines[lastLine].lastNote];
            float v = 0.0f;
            if (!takeF32(v)) return;
            if (c0 == '#') {
                note.speed = v;
            } else if (std::fabs(v - 1.0f) >= PEC_EPS) {
                note.size = v;
            }
        } else if (c0 == 'c') {
            if (cmd.size() != 2) { fail("unknown command"); return; }
            bpmLocked = true;
            int lineId = 0;
            if (!takeIndex(lineId)) return;
            PecLine& ln = getLine(lineId);
            RPETime t;
            if (!takeTime(t)) return;
            switch (c1) {
                case 'v': {
                    // PE 的 px/s -> 引擎 RPE 速度单位（见 PEC_SPEED_TO_RPE）
                    float v = 0.0f;
                    if (!takeF32(v)) return;
                    PecEvent ev;
                    ev.startTime = t;
                    ev.endTime = t;
                    ev.value = v * PEC_SPEED_TO_RPE;
                    ev.easing = EASE_LINEAR;
                    ln.speedEvents.push_back(ev);
                    break;
                }
                case 'p': {
                    float x = 0.0f, y = 0.0f;
                    if (!takeF32(x) || !takeF32(y)) return;
                    PecEvent ex, ey;
                    ex.startTime = t; ex.endTime = t; ex.easing = EASE_LINEAR;
                    ey = ex;
                    ex.value = (x / 2048.0f * 2.0f - 1.0f) * 675.0f;
                    ey.value = (y / 1400.0f * 2.0f - 1.0f) * 450.0f;
                    ln.moveXEvents.push_back(ex);
                    ln.moveYEvents.push_back(ey);
                    break;
                }
                case 'd': {
                    // 引擎读取旋转时已经取负（game.cpp:351），所以这里存原值
                    float v = 0.0f;
                    if (!takeF32(v)) return;
                    PecEvent ev;
                    ev.startTime = t; ev.endTime = t; ev.value = v; ev.easing = EASE_LINEAR;
                    ln.rotateEvents.push_back(ev);
                    break;
                }
                case 'a': {
                    float v = 0.0f;
                    if (!takeF32(v)) return;
                    PecEvent ev;
                    ev.startTime = t; ev.endTime = t; ev.value = alphaValue(v, lineId); ev.easing = EASE_LINEAR;
                    ln.alphaEvents.push_back(ev);
                    break;
                }
                case 'm': {
                    RPETime et;
                    float x = 0.0f, y = 0.0f;
                    int easing = EASE_LINEAR;
                    if (!takeTime(et) || !takeF32(x) || !takeF32(y) || !takeTween(easing)) return;
                    PecEvent ex, ey;
                    ex.startTime = t; ex.endTime = et; ex.easing = easing;
                    ey = ex;
                    ex.value = (x / 2048.0f * 2.0f - 1.0f) * 675.0f;
                    ey.value = (y / 1400.0f * 2.0f - 1.0f) * 450.0f;
                    ln.moveXEvents.push_back(ex);
                    ln.moveYEvents.push_back(ey);
                    break;
                }
                case 'r': {
                    RPETime et;
                    float v = 0.0f;
                    int easing = EASE_LINEAR;
                    if (!takeTime(et) || !takeF32(v) || !takeTween(easing)) return;
                    PecEvent ev;
                    ev.startTime = t; ev.endTime = et; ev.value = v; ev.easing = easing;
                    ln.rotateEvents.push_back(ev);
                    break;
                }
                case 'f': {
                    RPETime et;
                    float v = 0.0f;
                    if (!takeTime(et) || !takeF32(v)) return;
                    PecEvent ev;
                    ev.startTime = t; ev.endTime = et; ev.value = alphaValue(v, lineId);
                    ev.easing = EASE_LINEAR;
                    ln.alphaEvents.push_back(ev);
                    break;
                }
                default:
                    fail("unknown command");
                    return;
            }
        } else {
            fail("unknown command");
            return;
        }

        const char* extra = NULL;
        const char* extraEnd = NULL;
        if (nextToken(&extra, &extraEnd)) fail("unexpected extra token");
    }

    // PE 的 alpha 是 0..255；引擎每帧除以 255（game.cpp:778），故存原值。
    // PE 的负 alpha 扩展通道（-1 隐藏、-2 不画下方、100+ appear_before）
    // 在引擎里没有对应物，这里统一按“隐藏”处理（写 0）。
    float alphaValue(float v, int lineId) {
        if (v < 0.0f) {
            std::cerr << "[PecParser] WARN: line " << lineId << " alpha " << v
                      << " uses the PE alpha extension, treated as hidden" << std::endl;
            return 0.0f;
        }
        return v;
    }

    void finish() {
        chart.bpmList = bpm;
        chart.judgeLines.clear();
        chart.judgeLines.reserve(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            PecLine& src = lines[i];
            JudgeLine line;
            if (!resolveEvents(src.alphaEvents, line.alphaEvents, (int)i, "alpha")) return;
            if (!resolveEvents(src.rotateEvents, line.rotateEvents, (int)i, "rotate")) return;
            if (!resolveEvents(src.moveXEvents, line.moveXEvents, (int)i, "move X")) return;
            if (!resolveEvents(src.moveYEvents, line.moveYEvents, (int)i, "move Y")) return;
            buildSpeedEvents(src.speedEvents, line.speedEvents);
            line.notes = src.notes;
            std::stable_sort(line.notes.begin(), line.notes.end(), [](const ChartNote& a, const ChartNote& b) {
                return a.startTime.toFloat() < b.startTime.toFloat();
            });
            chart.judgeLines.push_back(line);
        }
        if (!chart.judgeLines.empty()) chart.sortAllEvents();
    }
};

} // namespace

bool parsePecChartFromString(const std::string& text, Chart& outChart) {
    outChart = Chart();
    outChart.officialFormat = true;
    outChart.meta.offset = 0.0f;

    PecParser ps(outChart);
    bool offsetPending = true;

    size_t pos = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        pos = 3;
    }

    int lineNo = 0;
    while (true) {
        ++lineNo;
        size_t nl = text.find('\n', pos);
        size_t le = (nl == std::string::npos) ? text.size() : nl;
        ps.runLine(text.data() + pos, text.data() + le, offsetPending);
        if (ps.failed) {
            std::cerr << "[PecParser] ERROR: line " << lineNo << ": " << ps.errMsg << std::endl;
            return false;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
        if (pos == text.size()) break;   // 不虚构结尾空行（对齐 Rust lines()）
    }

    if (offsetPending) {
        std::cerr << "[PecParser] ERROR: file has no offset line" << std::endl;
        return false;
    }

    ps.finish();
    if (ps.failed) return false;

    std::cerr << "[PecParser] offset = " << outChart.meta.offset << " s, lines = "
              << outChart.judgeLines.size() << ", bpm = " << outChart.bpmList.size() << std::endl;
    return true;
}

bool parsePecChartFromFile(const std::string& pecPath, Chart& outChart) {
    std::string text;
    if (!readChartFileToString(pecPath, text)) return false;
    return parsePecChartFromString(text, outChart);
}
