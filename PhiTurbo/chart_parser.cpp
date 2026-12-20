#include "chart_parser.h"
#include "easing.h"
#include "official_parser.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cmath>
#include <ctime>
#include <new>
#include <iostream>


// 需要调试时打开下面一行即可恢复完整日志
// #define CHART_PARSER_VERBOSE

#ifdef CHART_PARSER_VERBOSE
    #define CHART_LOG_INFO(msg)  do { std::cerr << msg; } while (0)
#else
    #define CHART_LOG_INFO(msg)  do {} while (0)
#endif

// 错误/警告保留
#define CHART_LOG_ERR(msg)   do { std::cerr << msg; } while (0)


// 高性能 JSON 解析辅助

// 强制内联的关键路径函数
static inline const char* skipWS(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
    return p;
}

static inline const char* skipString(const char* p) {
    ++p;
    while (*p) {
        if (*p == '\\' && *(p+1)) { p += 2; continue; }
        if (*p == '"') break;
        ++p;
    }
    return p;
}

// 统一跳过不需要的值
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

static inline bool parseFloatFast(const char* str, float& out) {
    char* end;
    out = (float)strtod(str, &end);
    return end != str;
}


// 字符串哈希 - 用于快速 key 比较
static inline unsigned int hashString(const char* s, size_t len) {
    unsigned int h = 0;
    for (size_t i = 0; i < len; ++i) {
        h = h * 31 + (unsigned char)s[i];
    }
    return h;
}

// 自动生成的哈希常量 (hash = sum(c[i] * 31^(n-1-i)))
#define HASH_BPMList        0x30402EFD
#define HASH_META           0x00240E05
#define HASH_judgeLineList  0x830386E9
#define HASH_Name           0x0024EEAB
#define HASH_Texture        0x0EB66CFB
#define HASH_bpmfactor      0x6E5153EE
#define HASH_zOrder         0xD4BDD2F4
#define HASH_father         0xB39B855C
#define HASH_isCover        0x7A9000AD
#define HASH_isGif          0x05FD023A
#define HASH_anchor         0xABC2C2B5
#define HASH_eventLayers    0xF968587C
#define HASH_extended       0x93776D39
#define HASH_notes          0x06424EC1
#define HASH_posControl     0x6FE4C469
#define HASH_sizeControl    0x553F4A1C
#define HASH_skewControl    0x620A38F3
#define HASH_yControl       0xB55E32A4
#define HASH_alphaControl   0xCEFBA61F
#define HASH_startTime      0x81158A4F
#define HASH_endTime        0xA0336A48
#define HASH_start          0x068AC462
#define HASH_end            0x000188DB
#define HASH_easingType     0xAD05B305
#define HASH_easingLeft     0xAD01C3D2
#define HASH_easingRight    0xF38D17B1
#define HASH_bezier         0xAD033EDF
#define HASH_bezierPoints   0x047BA4A2
#define HASH_type           0x00368F3A
#define HASH_positionX      0x65C08C4F
#define HASH_speed          0x06890047
#define HASH_size           0x0035E001
#define HASH_alpha          0x0589B15E
#define HASH_yOffset        0x8D6E526C
#define HASH_above          0x0585239D
#define HASH_isFake         0xB9A2B39F
#define HASH_pos            0x0001B254
#define HASH_skew           0x0035E50A
#define HASH_y              0x00000079
#define HASH_x              0x00000078
#define HASH_easing         0xB1E63D2B
#define HASH_bpm            0x00017DDF
#define HASH_name           0x00337A8B
#define HASH_level          0x06219B84
#define HASH_composer       0xDC46C120
#define HASH_charter        0x2C0D650B
#define HASH_song           0x0035F515
#define HASH_background     0xB098552E
#define HASH_duration       0x89444D94
#define HASH_offset         0xC3376493
#define HASH_moveXEvents    0x502B32A0
#define HASH_moveYEvents    0x85116DE1
#define HASH_rotateEvents   0x48C4FA54
#define HASH_alphaEvents    0x12B78017
#define HASH_speedEvents    0x64103C40
#define HASH_colorEvents    0x22BDA65C
#define HASH_scaleXEvents   0xCD58FB07
#define HASH_scaleYEvents   0x023F3648
#define HASH_inclineEvents  0x9394908B
#define HASH_textEvents     0x5693BCA6
#define HASH_Song           0x00276935
#define HASH_Picture        0x40C8F4DE
#define HASH_Chart          0x03E0E7BE
#define HASH_Level          0x045EAB64
#define HASH_Composer       0xE0212540
#define HASH_Charter        0x8F45FCEB
#define HASH_numOfNotes     0xFB4F68C4
#define HASH_chartTime      0x5E407FCB
#define HASH_multiLineString 0x160C733E
#define HASH_multiScale     0x49CA9F91
#define HASH_illustrator 0xCF20D9A5
#define HASH_Illustrator 0x52113C37
#define HASH_difficulty  0x7D6C51C2
#define HASH_Difficulty  0x9A50B9CC
#define HASH_Group         0x041E065F
#define HASH_attachUI      0x201C7B99

// RPEN (RPE-Next) blockAreaList：字段与官谱不同，像素坐标 + 拍号时间
#define HASH_blockAreaList   0x2DCC3278
#define HASH_topRight        0xC5AF9DC7
#define HASH_bottomLeft      0x9BB2A0D2
#define HASH_isInvert        0xE19F11A0
#define HASH_appearTime      0x6B11C202
#define HASH_disappearTime   0xA0D96D10
#define HASH_activeIntervals 0x37F6DBE8
#define HASH_rotateWithFather 0x3D8DF97D
#define HASH_visibleTime   0x07C82E5F
#define HASH_hitsound      0xB263795C
#define HASH_judgeArea     0x3DA05044
#define HASH_tint          0x003652FB
#define HASH_color         0x05A72F63
#define HASH_tintHitEffects 0x7EDDD34A
#define HASH_RPEVersion    0x0CC7B911


// RPETime
float RPETime::toFloat() const {
    if (denominator <= 0) return (float)beat;
    return (float)beat + (float)numerator / (float)denominator;
}

bool RPETime::operator<(const RPETime& other) const { return toFloat() < other.toFloat(); }
bool RPETime::operator<=(const RPETime& other) const { return toFloat() <= other.toFloat(); }
bool RPETime::operator>(const RPETime& other) const { return toFloat() > other.toFloat(); }
bool RPETime::operator>=(const RPETime& other) const { return toFloat() >= other.toFloat(); }
bool RPETime::operator==(const RPETime& other) const { return toFloat() == other.toFloat(); }


float LineEvent::evaluate(const RPETime& t) const {
    return evaluateAt(t.toFloat());
}

float LineEvent::evaluateAt(float timef) const {
    float st = startTime.toFloat(), et = endTime.toFloat();
    if (timef <= st) return startValue;
    if (timef >= et) return endValue;
    float duration = et - st;
    if (duration <= 0.0f) return endValue;
    float p = (timef - st) / duration;
    return startValue + (endValue - startValue) * evalTween(tw, p);
}

void ColorEvent::evaluate(const RPETime& t, float& r, float& g, float& b) const {
    evaluateAt(t.toFloat(), r, g, b);
}

void ColorEvent::evaluateAt(float timef, float& r, float& g, float& b) const {
    float st = startTime.toFloat(), et = endTime.toFloat();
    if (timef <= st) { r = startR; g = startG; b = startB; return; }
    if (timef >= et) { r = endR; g = endG; b = endB; return; }
    float duration = et - st;
    if (duration <= 0.0f) { r = endR; g = endG; b = endB; return; }
    float p = (timef - st) / duration;
    float easedP = evalTween(tw, p);
    r = startR + (endR - startR) * easedP;
    g = startG + (endG - startG) * easedP;
    b = startB + (endB - startB) * easedP;
}

int ChartNote::toInternalType() const {
    switch (type) { case 1: return 1; case 2: return 4; case 3: return 3; case 4: return 2; default: return 1; }
}


// JudgeLine 事件排序
static bool compareLineEvent(const LineEvent& a, const LineEvent& b) {
    return a.startTime.toFloat() < b.startTime.toFloat();
}

static bool compareColorEvent(const ColorEvent& a, const ColorEvent& b) {
    return a.startTime.toFloat() < b.startTime.toFloat();
}

static bool compareNoteControl(const NoteControlEvent& a, const NoteControlEvent& b) {
    return a.x < b.x;
}

template <typename T, typename Cmp>
static inline bool isAlreadySorted(const std::vector<T>& v, Cmp cmp) {
    const size_t n = v.size();
    if (n < 2) return true;
    for (size_t i = 1; i < n; ++i) {
        // cmp(a,b) 为严格小于；若 v[i] < v[i-1]，则未排序
        if (cmp(v[i], v[i - 1])) return false;
    }
    return true;
}

template <typename T, typename Cmp>
static inline void sortIfNeeded(std::vector<T>& v, Cmp cmp) {
    if (v.size() < 2) return;
    if (isAlreadySorted(v, cmp)) return;
    std::sort(v.begin(), v.end(), cmp);
}

void JudgeLine::sortEvents() {
    sortIfNeeded(moveXEvents,   compareLineEvent);
    sortIfNeeded(moveYEvents,   compareLineEvent);
    sortIfNeeded(rotateEvents,  compareLineEvent);
    sortIfNeeded(alphaEvents,   compareLineEvent);
    sortIfNeeded(speedEvents,   compareLineEvent);
    sortIfNeeded(scaleXEvents,  compareLineEvent);
    sortIfNeeded(scaleYEvents,  compareLineEvent);
    sortIfNeeded(inclineEvents, compareLineEvent);
    sortIfNeeded(colorEvents,   compareColorEvent);
    sortIfNeeded(posControl,    compareNoteControl);
    sortIfNeeded(sizeControl,   compareNoteControl);
    sortIfNeeded(skewControl,   compareNoteControl);
    sortIfNeeded(yControl,      compareNoteControl);
    sortIfNeeded(alphaControl,  compareNoteControl);
    finalizeStoryboard();
    resetTrackers();
}

// 这两张贴图是编辑器里的噪域标记，运行时不画任何东西
static bool isMarkerTexturePath(const std::string& path) {
    size_t sep = path.find_last_of("/\\");
    std::string name = (sep == std::string::npos) ? path : path.substr(sep + 1);
    for (size_t i = 0; i < name.size(); ++i) name[i] = (char)tolower((unsigned char)name[i]);
    return name == "issubtract0.png" || name == "issubtract1.png";
}

static bool isGifTexturePath(const std::string& path) {
    static const char suffix[4] = { '.', 'g', 'i', 'f' };
    if (path.size() < 4) return false;
    size_t off = path.size() - 4;
    for (int i = 0; i < 4; ++i) {
        if ((char)tolower((unsigned char)path[off + i]) != suffix[i]) return false;
    }
    return true;
}

void JudgeLine::finalizeStoryboard() {
    bool hasTexture = !texturePath.empty() && texturePath != "line.png";
    isMarkerTexture = hasTexture && isMarkerTexturePath(texturePath);
    isTextureLine = hasTexture && !isMarkerTexture && !isGifTexturePath(texturePath);
    isTextLine = !hasTexture && !textEvents.empty();
    buildTextKeys();
}


// 增量式事件查询器实现


template<typename T>
float EventTracker<T>::update(const std::vector<T>& events, float timef, float defaultVal) {
    if (events.empty()) {
        if (!hasValue) { currentValue = defaultVal; hasValue = true; }
        return currentValue;
    }

    // 快速路径：时间仍在当前事件区间内，直接复用
    if (currentIdx >= 0 && currentIdx < (int)events.size()) {
        if (timef >= cachedStart && timef <= cachedEnd) {
            // 仍在同一区间内，evaluate（缓动计算开销很小）
            currentValue = events[currentIdx].evaluateAt(timef);
            return currentValue;
        }
        // 检查是否刚好进入下一个事件（正常播放时的最常见情况）
        if (currentIdx + 1 < (int)events.size()) {
            float nextStart = events[currentIdx + 1].startTime.toFloat();
            float nextEnd = events[currentIdx + 1].endTime.toFloat();
            if (timef >= nextStart && timef <= nextEnd) {
                currentIdx++;
                cachedStart = nextStart;
                cachedEnd = nextEnd;
                currentValue = events[currentIdx].evaluateAt(timef);
                return currentValue;
            }
        }
    }

    // 这种情况只在首次调用 时间跳转 或事件非常密集时发生
    int left = 0, right = (int)events.size() - 1;
    int bestIdx = -1;
    while (left <= right) {
        int mid = (left + right) >> 1;
        float st = events[mid].startTime.toFloat();
        float et = events[mid].endTime.toFloat();
        if (timef >= st && timef <= et) {
            bestIdx = mid;
            break;
        }
        if (timef < st) right = mid - 1;
        else left = mid + 1;
    }

    if (bestIdx >= 0) {
        currentIdx = bestIdx;
        cachedStart = events[bestIdx].startTime.toFloat();
        cachedEnd = events[bestIdx].endTime.toFloat();
        currentValue = events[bestIdx].evaluateAt(timef);
    } else {
        // 不在任何事件区间内
        if (left >= (int)events.size()) {
            currentIdx = (int)events.size() - 1;
            currentValue = events.back().endValue;
        } else if (right < 0) {
            currentIdx = 0;
            currentValue = events.front().startValue;
        } else {
            currentIdx = right;
            currentValue = events[right].endValue;
        }
        cachedStart = events[currentIdx].startTime.toFloat();
        cachedEnd = events[currentIdx].endTime.toFloat();
    }
    hasValue = true;
    return currentValue;
}

template<typename T>
void EventTracker<T>::reset() {
    currentIdx = -1;
    hasValue = false;
    currentValue = 0.0f;
}

// 显式实例化模板
template float EventTracker<LineEvent>::update(const std::vector<LineEvent>&, float, float);
template void EventTracker<LineEvent>::reset();

void ColorEventTracker::update(const std::vector<ColorEvent>& events, float timef) {
    if (events.empty()) {
        if (!hasValue) {
            currentR = 255.0f;   // ff
            currentG = 236.0f;   // ec
            currentB = 159.0f;   // 9f
            hasValue = true;
        }
        return;
	}		

    // 快速路径
    if (currentIdx >= 0 && currentIdx < (int)events.size()) {
        if (timef >= cachedStart && timef <= cachedEnd) {
            events[currentIdx].evaluateAt(timef, currentR, currentG, currentB);
            return;
        }
        if (currentIdx + 1 < (int)events.size()) {
            float nextStart = events[currentIdx + 1].startTime.toFloat();
            float nextEnd = events[currentIdx + 1].endTime.toFloat();
            if (timef >= nextStart && timef <= nextEnd) {
                currentIdx++;
                cachedStart = nextStart;
                cachedEnd = nextEnd;
                events[currentIdx].evaluateAt(timef, currentR, currentG, currentB);
                return;
            }
        }
    }

    // 慢速路径
    int left = 0, right = (int)events.size() - 1;
    int bestIdx = -1;
    while (left <= right) {
        int mid = (left + right) >> 1;
        float st = events[mid].startTime.toFloat();
        float et = events[mid].endTime.toFloat();
        if (timef >= st && timef <= et) {
            bestIdx = mid;
            break;
        }
        if (timef < st) right = mid - 1;
        else left = mid + 1;
    }

    if (bestIdx >= 0) {
        currentIdx = bestIdx;
        cachedStart = events[bestIdx].startTime.toFloat();
        cachedEnd = events[bestIdx].endTime.toFloat();
        events[bestIdx].evaluateAt(timef, currentR, currentG, currentB);
    } else {
        if (left >= (int)events.size()) {
            currentIdx = (int)events.size() - 1;
            currentR = events.back().endR;
            currentG = events.back().endG;
            currentB = events.back().endB;
        } else if (right < 0) {
            currentIdx = 0;
            currentR = events.front().startR;
            currentG = events.front().startG;
            currentB = events.front().startB;
        } else {
            currentIdx = right;
            currentR = events[right].endR;
            currentG = events[right].endG;
            currentB = events[right].endB;
        }
        cachedStart = events[currentIdx].startTime.toFloat();
        cachedEnd = events[currentIdx].endTime.toFloat();
    }
    hasValue = true;
}

void ColorEventTracker::reset() {
    currentIdx = -1;
    hasValue = false;
    currentR = 255.0f;
    currentG = 236.0f;
    currentB = 159.0f;
}


// UTF-8 码点工具
static inline size_t utf8SeqLen(unsigned char c) {
    if (c < 0x80u) return 1u;
    if (c < 0xC0u) return 1u;          // 非法续字节：按 1 前进，避免死循环
    if (c < 0xE0u) return 2u;
    if (c < 0xF0u) return 3u;
    if (c < 0xF8u) return 4u;
    return 1u;
}

int utf8Len(const std::string& s) {
    int n = 0;
    for (size_t i = 0; i < s.size(); i += utf8SeqLen((unsigned char)s[i])) ++n;
    return n;
}

std::string utf8Slice(const std::string& s, int from, int count) {
    if (from < 0) from = 0;
    if (count <= 0) return std::string();
    size_t i = 0;
    int idx = 0;
    while (i < s.size() && idx < from) { i += utf8SeqLen((unsigned char)s[i]); ++idx; }
    size_t start = i;
    while (i < s.size() && count > 0) { i += utf8SeqLen((unsigned char)s[i]); --count; }
    return s.substr(start, i - start);
}

static inline bool utf8StartsWith(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

static std::string utf8EraseAll(const std::string& s, const char* needle) {
    size_t nl = strlen(needle);
    std::string out;
    size_t pos = 0, found;
    while ((found = s.find(needle, pos)) != std::string::npos) {
        out.append(s, pos, found - pos);
        pos = found + nl;
    }
    out.append(s, pos, std::string::npos);
    return out;
}

// 整串必须是个数字
static bool parseWholeNumber(const std::string& s, float& out) {
    if (s.empty()) { out = 0.0f; return false; }
    char* end = NULL;
    double v = strtod(s.c_str(), &end);
    while (*end == ' ' || *end == '\t') ++end;
    if (end == s.c_str() || *end != '\0') { out = 0.0f; return false; }
    out = (float)v;
    return true;
}


// 文字插值
std::string tweenText(const std::string& x, const std::string& y, float t) {
    static const char* COUNTER = "%P%";

    if (x.find(COUNTER) != std::string::npos && y.find(COUNTER) != std::string::npos) {
        std::string xs = utf8EraseAll(x, COUNTER);
        std::string ys = utf8EraseAll(y, COUNTER);
        if (t >= 1.0f) return ys;
        if (t <= 0.0f) return xs;
        float xv = 0.0f, yv = 0.0f;
        parseWholeNumber(xs, xv);
        parseWholeNumber(ys, yv);
        float value = xv + t * (yv - xv);
        char buf[32];
        if (xv == floorf(xv) && yv == floorf(yv)) snprintf(buf, sizeof(buf), "%.0f", value);
        else                                     snprintf(buf, sizeof(buf), "%.3f", value);
        return std::string(buf);
    }
    if (x.empty() && y.empty()) return std::string();
    if (y.empty()) {
        std::string xs = (x.find(COUNTER) != std::string::npos) ? utf8EraseAll(x, COUNTER) : x;
        return tweenText(std::string(), xs, 1.0f - t);
    }
    if (x.empty()) {
        // 打字机
        int total = utf8Len(y);
        int show = (int)lroundf(t * (float)total);
        if (show < 0) show = 0;
        if (show > total) show = total;
        return utf8Slice(y, 0, show);
    }

    int xLen = utf8Len(x);
    int yLen = utf8Len(y);
    if (utf8StartsWith(y, x)) {
        int add = (int)floorf((float)(yLen - xLen) * t);
        if (add < 0) add = 0;
        if (add > yLen - xLen) add = yLen - xLen;
        return x + utf8Slice(y, xLen, add);
    }
    if (utf8StartsWith(x, y)) {
        int keep = (int)lroundf((float)(xLen - yLen) * (1.0f - t));
        if (keep < 0) keep = 0;
        if (keep > xLen - yLen) keep = xLen - yLen;
        return y + utf8Slice(x, yLen, keep);
    }
    if (x.find(COUNTER) != std::string::npos) return utf8EraseAll(x, COUNTER);
    return x;
}


// 文字关键帧查询器
static std::string textKeyValueAt(const std::vector<TextKeyframe>& keys, int idx, float timef) {
    const TextKeyframe& a = keys[idx];
    const TextKeyframe& b = keys[idx + 1];
    if (a.hold) return a.value; 
    float span = b.time - a.time;
    float p = (span > 0.0f) ? (timef - a.time) / span : 1.0f;
    return tweenText(a.value, b.value, evalTween(a.tw, p));
}

void TextTracker::update(const std::vector<TextKeyframe>& keys, float timef) {
    if (keys.empty()) {
        currentIdx = -1;
        hasValue = true;
        currentValue.clear();
        return;
    }

    // 快速路径 时间仍在当前区间内，或刚好进入下一段
    if (currentIdx >= 0 && currentIdx + 1 < (int)keys.size()) {
        if (timef >= cachedStart && timef <= cachedEnd) {
            currentValue = textKeyValueAt(keys, currentIdx, timef);
            return;
        }
        if (currentIdx + 2 < (int)keys.size()) {
            float nextStart = keys[currentIdx + 1].time;
            float nextEnd = keys[currentIdx + 2].time;
            if (timef >= nextStart && timef <= nextEnd) {
                currentIdx++;
                cachedStart = nextStart;
                cachedEnd = nextEnd;
                currentValue = textKeyValueAt(keys, currentIdx, timef);
                return;
            }
        }
    }

    // 慢速路径 二分定位（首帧之前 / 末帧之后各自保持端点值）
    int idx;
    if (timef <= keys.front().time) {
        idx = -1;
    } else if (timef >= keys.back().time) {
        idx = (int)keys.size() - 1;
    } else {
        int l = 0, r = (int)keys.size() - 2;
        while (l < r) {
            int m = (l + r + 1) >> 1;
            if (keys[m].time <= timef) l = m;
            else r = m - 1;
        }
        idx = l;
    }

    currentIdx = idx;
    if (idx < 0) {
        cachedStart = cachedEnd = keys.front().time;
        currentValue = keys.front().value;
    } else if (idx + 1 >= (int)keys.size()) {
        cachedStart = cachedEnd = keys.back().time;
        currentValue = keys.back().value;
    } else {
        cachedStart = keys[idx].time;
        cachedEnd = keys[idx + 1].time;
        currentValue = textKeyValueAt(keys, idx, timef);
    }
    hasValue = true;
}

void TextTracker::reset() {
    currentIdx = -1;
    hasValue = false;
    cachedStart = 0.0f;
    cachedEnd = 0.0f;
    currentValue.clear();
}


// 文字关键帧轨编译
// 只是读下 textEvents

void JudgeLine::buildTextKeys() {
    textKeys.clear();
    if (textEvents.empty()) return;

    textKeys.reserve(textEvents.size() * 2 + 1);

    // 事件数组不保证有序，最早起点要自己扫
    float firstStart = textEvents.front().startTime.toFloat();
    for (size_t i = 1; i < textEvents.size(); ++i) {
        const float s = textEvents[i].startTime.toFloat();
        if (s < firstStart) firstStart = s;
    }

    if (firstStart != 0.0f) {
        TextKeyframe lead;
        lead.time = 0.0f;
        lead.value.clear();
        lead.hold = true;         // 首事件之前
        textKeys.push_back(lead);
    }

    for (size_t i = 0; i < textEvents.size(); ++i) {
        const TextEvent& e = textEvents[i];
        TextKeyframe a, b;
        a.time = e.startTime.toFloat();
        a.value = e.startText;
        a.tw = e.tw;
        a.hold = false;
        b.time = e.endTime.toFloat();
        b.value = e.endText;
        b.hold = true;
        textKeys.push_back(a);
        textKeys.push_back(b);
    }

    std::stable_sort(textKeys.begin(), textKeys.end(),
                     [](const TextKeyframe& x, const TextKeyframe& y) { return x.time < y.time; });
}


// JudgeLine 增量更新
static inline float speedValueAt(const LineEvent& e, float beat) {
    return e.easingType == 0 ? e.startValue : e.evaluateAt(beat);
}

static float integrateSpeedSeconds(float a, float b, float fA, float fB, const Chart& chart) {
    if (b <= a) return 0.0f;
    const std::vector<Chart::BpmSegment>& segs = chart.bpmSegments;
    if (segs.empty()) return 0.5f * (fA + fB) * (b - a) * (60.0f / 120.0f);

    const float slope = (fB - fA) / (b - a);
    int i = 0;
    while (i + 1 < (int)segs.size() && segs[i + 1].startBeat <= a) ++i;

    float acc = 0.0f, cur = a, curF = fA;
    while (cur < b) {
        float bound = (i + 1 < (int)segs.size()) ? segs[i + 1].startBeat : b;
        float end = (bound < b) ? bound : b;
        if (end <= cur) { ++i; continue; }
        float fEnd = fA + slope * (end - a);
        acc += 0.5f * (curF + fEnd) * (end - cur) * segs[i].secPerBeat;
        cur = end;
        curF = fEnd;
        ++i;
    }
    return acc;
}

float JudgeLine::integralSpeed(float t1Beat, float t2Beat, const Chart& chart) const {
    if (t1Beat == t2Beat) return 0.0f;

    // 支持反向积分，就是音符倒着走
    bool reversed = false;
    if (t1Beat > t2Beat) {
        float tmp = t1Beat; t1Beat = t2Beat; t2Beat = tmp;
        reversed = true;
    }

    float integral = 0.0f;

    if (speedEvents.empty()) {
        integral = integrateSpeedSeconds(t1Beat, t2Beat, 10.0f, 10.0f, chart);
    } else {
        float cursor = t1Beat;
        float lastSpeed = 10.0f;
        int n = (int)speedEvents.size();

        for (int i = 0; i < n; i++) {
            float evStart = speedEvents[i].startTime.toFloat();
            float evEnd = speedEvents[i].endTime.toFloat();

            if (evEnd <= cursor) {
                lastSpeed = speedEvents[i].endValue;
                continue;
            }
            if (evStart >= t2Beat) break;

            if (cursor < evStart) {
                integral += integrateSpeedSeconds(cursor, evStart, lastSpeed, lastSpeed, chart);
                cursor = evStart;
            }

            float segEnd = (evEnd < t2Beat) ? evEnd : t2Beat;
            float v1 = speedValueAt(speedEvents[i], cursor);
            float v2 = speedValueAt(speedEvents[i], segEnd);
            integral += integrateSpeedSeconds(cursor, segEnd, v1, v2, chart);
            lastSpeed = speedEvents[i].endValue;
            cursor = segEnd;
            if (cursor >= t2Beat) break;
        }

        if (cursor < t2Beat) {
            integral += integrateSpeedSeconds(cursor, t2Beat, lastSpeed, lastSpeed, chart);
        }
    }

    return reversed ? -integral : integral;
}

float JudgeLine::integralHoldSpeed(float t1Beat, float t2Beat, bool officialPgr, const Chart& chart) const {
    float integral = integralSpeed(t1Beat, t2Beat, chart);
    if (!officialPgr || speedEvents.size() < 3 || t1Beat == t2Beat) return integral;

    const float direction = (t2Beat > t1Beat) ? 1.0f : -1.0f;
    const float rangeStart = (t1Beat < t2Beat) ? t1Beat : t2Beat;
    const float rangeEnd = (t1Beat < t2Beat) ? t2Beat : t1Beat;
    // 计算长条长度时忽略官谱中孤立的单 tick 瞬时速度尖峰。
    const float oneTick = 1.0f / 32.0f;
    const float minSpikeSpeed = 100.0f;
    const float spikeNeighborRatio = 10.0f;

    for (size_t i = 1; i + 1 < speedEvents.size(); ++i) {
        const LineEvent& event = speedEvents[i];
        const float eventStart = event.startTime.toFloat();
        const float eventEnd = event.endTime.toFloat();
        const float duration = eventEnd - eventStart;
        const float eventSpeed = (event.startValue + event.endValue) * 0.5f;
        if (duration <= 0.0f || duration > oneTick + 0.0001f ||
            std::fabs(eventSpeed) <= minSpikeSpeed) {
            continue;
        }

        const float previousSpeed = speedEvents[i - 1].endValue;
        const float nextSpeed = speedEvents[i + 1].startValue;
        const float neighborMagnitude =
            (std::fabs(previousSpeed) > std::fabs(nextSpeed))
                ? std::fabs(previousSpeed)
                : std::fabs(nextSpeed);
        if (std::fabs(eventSpeed) <= neighborMagnitude * spikeNeighborRatio) continue;

        float replacementSpeed = 0.5f * (previousSpeed + nextSpeed);
        if (neighborMagnitude == 0.0f) replacementSpeed = 0.0f;

        const float overlapStart = (rangeStart > eventStart) ? rangeStart : eventStart;
        const float overlapEnd = (rangeEnd < eventEnd) ? rangeEnd : eventEnd;
        if (overlapEnd > overlapStart) {
            const float evA = speedValueAt(event, overlapStart);
            const float evB = speedValueAt(event, overlapEnd);
            integral -= direction * integrateSpeedSeconds(
                overlapStart, overlapEnd, evA, evB, chart);
            integral += direction * integrateSpeedSeconds(
                overlapStart, overlapEnd, replacementSpeed, replacementSpeed, chart);
        }
    }
    return integral;
}

void JudgeLine::updateAllEvents(float timef) {
    // 增量更新所有事件类型 每帧只需一次调用
    moveXTracker.update(moveXEvents, timef, 0.0f);
    moveYTracker.update(moveYEvents, timef, 0.0f);
    rotateTracker.update(rotateEvents, timef, 0.0f);
    alphaTracker.update(alphaEvents, timef, 255.0f);
    speedTracker.update(speedEvents, timef, 10.0f);
    scaleXTracker.update(scaleXEvents, timef, 1.0f);
    scaleYTracker.update(scaleYEvents, timef, 1.0f);
    inclineTracker.update(inclineEvents, timef, 0.0f);
    colorTracker.update(colorEvents, timef);
    textTracker.update(textKeys, timef);
}

void JudgeLine::resetTrackers() {
    moveXTracker.reset();
    moveYTracker.reset();
    rotateTracker.reset();
    alphaTracker.reset();
    speedTracker.reset();
    scaleXTracker.reset();
    scaleYTracker.reset();
    inclineTracker.reset();
    colorTracker.reset();
    textTracker.reset();
}

static float getControlValueFast(const std::vector<NoteControlEvent>& controls, float x, float defaultVal) {
    if (controls.empty()) return defaultVal;
    // 二分查找
    int left = 0, right = (int)controls.size() - 1;
    int bestIdx = -1;
    while (left <= right) {
        int mid = (left + right) >> 1;
        if (controls[mid].x <= x) {
            bestIdx = mid;
            left = mid + 1;
        } else {
            right = mid - 1;
        }
    }
    return (bestIdx >= 0) ? controls[bestIdx].value : defaultVal;
}

float JudgeLine::getPosControl(float x) const { return getControlValueFast(posControl, x, 1.0f); }
float JudgeLine::getSizeControl(float x) const { return getControlValueFast(sizeControl, x, 1.0f); }
float JudgeLine::getSkewControl(float x) const { return getControlValueFast(skewControl, x, 0.0f); }
float JudgeLine::getYControl(float x) const { return getControlValueFast(yControl, x, 1.0f); }
float JudgeLine::getAlphaControl(float x) const { return getControlValueFast(alphaControl, x, 1.0f); }


// Chart 时间转换
float Chart::getBPM(const RPETime& t) const {
    if (bpmList.empty()) return 120.0f;
    float tf = t.toFloat();
    // 二分查找
    int left = 0, right = (int)bpmList.size() - 1;
    int bestIdx = 0;
    while (left <= right) {
        int mid = (left + right) >> 1;
        if (bpmList[mid].startTime.toFloat() <= tf) {
            bestIdx = mid;
            left = mid + 1;
        } else {
            right = mid - 1;
        }
    }
    return bpmList[bestIdx].bpm;
}

float Chart::timeToSeconds(const RPETime& t) const {
    float targetBeat = t.toFloat();
    if (targetBeat <= 0.0f) return 0.0f;
    if (bpmList.empty()) return targetBeat * 0.5f;
    float seconds = 0.0f, lastBeat = 0.0f, lastBPM = bpmList[0].bpm;
    for (size_t i = 1; i < bpmList.size(); ++i) {
        float beat = bpmList[i].startTime.toFloat();
        if (beat >= targetBeat) break;
        seconds += ((beat - lastBeat) * 60.0f) / lastBPM;
        lastBeat = beat; lastBPM = bpmList[i].bpm;
    }
    return seconds + ((targetBeat - lastBeat) * 60.0f) / lastBPM;
}

// beat转秒
void Chart::rebuildBeatTimeMap() {
    bpmSegments.clear();
    if (bpmList.empty()) return;

    const auto spbOf = [](const BPMInfo& b) {
        return 60.0f / (b.bpm > 0.0f ? b.bpm : 120.0f);
    };
    float accSec = 0.0f, lastBeat = 0.0f, lastSpb = spbOf(bpmList[0]);
    for (size_t i = 0; i < bpmList.size(); ++i) {
        float beat = bpmList[i].startTime.toFloat();
        accSec += (beat - lastBeat) * lastSpb;
        float spb = spbOf(bpmList[i]);
        bpmSegments.push_back({ beat, accSec, spb });
        lastBeat = beat;
        lastSpb = spb;
    }
}

float Chart::beatToSeconds(float beat) const {
    if (bpmSegments.empty()) return beat * 0.5f;   // 无 BPM 表 与 timeToSeconds 同口径
    if (beat <= 0.0f) return 0.0f;
    // 找到最后一个 startBeat <= beat 的段
    int left = 0, right = (int)bpmSegments.size() - 1, best = 0;
    while (left <= right) {
        int mid = (left + right) >> 1;
        if (bpmSegments[mid].startBeat <= beat) { best = mid; left = mid + 1; }
        else right = mid - 1;
    }
    const BpmSegment& seg = bpmSegments[best];
    return seg.secAtStart + (beat - seg.startBeat) * seg.secPerBeat;
}

RPETime Chart::secondsToTime(float seconds) const {
    if (seconds <= 0.0f) return RPETime();
    if (bpmList.empty()) {
        float beat = seconds * 2.0f;
        RPETime t; t.beat = (int)beat;
        float frac = beat - t.beat;
        t.numerator = (int)(frac * 1000); t.denominator = 1000;
        return t;
    }
    float accumulatedSec = 0.0f, lastBeat = 0.0f, lastBPM = bpmList[0].bpm;
    for (size_t i = 1; i < bpmList.size(); ++i) {
        float beat = bpmList[i].startTime.toFloat();
        float secDelta = ((beat - lastBeat) * 60.0f) / lastBPM;
        if (accumulatedSec + secDelta >= seconds) {
            float remainingSec = seconds - accumulatedSec;
            float totalBeat = lastBeat + remainingSec * lastBPM / 60.0f;
            RPETime t; t.beat = (int)totalBeat;
            t.numerator = (int)((totalBeat - t.beat) * 1000); t.denominator = 1000;
            return t;
        }
        accumulatedSec += secDelta; lastBeat = beat; lastBPM = bpmList[i].bpm;
    }
    float totalBeat = lastBeat + (seconds - accumulatedSec) * lastBPM / 60.0f;
    RPETime t; t.beat = (int)totalBeat;
    t.numerator = (int)((totalBeat - t.beat) * 1000); t.denominator = 1000;
    return t;
}

void Chart::sortAllEvents() {
    if (bpmList.size() >= 2) {
        bool sorted = true;
        for (size_t i = 1; i < bpmList.size(); ++i) {
            if (bpmList[i].startTime.toFloat() < bpmList[i - 1].startTime.toFloat()) {
                sorted = false; break;
            }
        }
        if (!sorted) {
            std::sort(bpmList.begin(), bpmList.end(),
                [](const BPMInfo& a, const BPMInfo& b) {
                    return a.startTime.toFloat() < b.startTime.toFloat();
                });
        }
    }
    for (auto& line : judgeLines) {
        line.sortEvents();
    }
    rebuildBeatTimeMap();
}


// JSON 解析器 高性能
static bool parseTimeArray(const char*& p, RPETime& out) {
    p = skipWS(p);
    if (*p != '[') { return false; }
    ++p; 
    p = skipWS(p);
    if (!parseIntFast(p, out.beat)) { return false; }
    while (*p && *p != ',') { ++p; }
    if (*p == ',') { ++p; p = skipWS(p); }
    if (!parseIntFast(p, out.numerator)) { out.numerator = 0; }
    while (*p && *p != ',') { ++p; }
    if (*p == ',') { ++p; p = skipWS(p); }
    if (!parseIntFast(p, out.denominator)) { out.denominator = 1; }
    while (*p && *p != ']') { ++p; }
    if (*p == ']') { ++p; }
    return true;
}

#define SKIP_TO_NEXT() do { p = skipWS(p); if (*p == ',') ++p; } while(0)
#define SKIP_KEY_COLON() do { ++p; p = skipWS(p); if (*p == ':') ++p; p = skipWS(p); } while(0)

// ============================================================
// RPEN (RPE-Next) blockAreaList
//   RPEN 用 RPE 像素坐标 (x:±675, y:±450) 和拍号时间，引擎 BlockArea
//   用归一化 [0,1] 坐标和秒；这里在解析期完成换算，不新增解析器文件。
// ============================================================
static const float RPEN_X_HALF = 675.0f;
static const float RPEN_Y_HALF = 450.0f;

static inline float rpenXToNorm(float px) { return (px + RPEN_X_HALF) / (RPEN_X_HALF * 2.0f); }
static inline float rpenYToNorm(float py) { return (py + RPEN_Y_HALF) / (RPEN_Y_HALF * 2.0f); }

// RPE easing id -> 官方 BlockArea easing id（game.cpp evaluateOfficialEaseRaw）
// 正弦/指数/圆形/弹力等官方集合没有一一对应，取最接近的幂次档位。
static int rpenEasingToOfficial(int rpeEase) {
    switch (rpeEase) {
        case EASE_LINEAR:       return 0;
        case EASE_IN_SINE:      return 1;
        case EASE_OUT_SINE:     return 2;
        case EASE_IN_OUT_SINE:  return 3;
        case EASE_IN_QUAD:      return 1;
        case EASE_OUT_QUAD:     return 2;
        case EASE_IN_OUT_QUAD:  return 3;
        case EASE_IN_CUBIC:     return 4;
        case EASE_OUT_CUBIC:    return 5;
        case EASE_IN_OUT_CUBIC: return 6;
        case EASE_IN_QUART:     return 7;
        case EASE_OUT_QUART:    return 8;
        case EASE_IN_OUT_QUART: return 9;
        case EASE_IN_QUINT:     return 10;
        case EASE_OUT_QUINT:    return 11;
        case EASE_IN_EXPO:      return 10;
        case EASE_OUT_EXPO:     return 11;
        case EASE_IN_CIRC:      return 10;
        case EASE_OUT_CIRC:     return 11;
        case EASE_IN_BACK:      return 10;
        case EASE_OUT_BACK:     return 11;
        case EASE_IN_ELASTIC:   return 10;
        case EASE_OUT_ELASTIC:  return 11;
        case EASE_IN_BOUNCE:    return 10;
        case EASE_OUT_BOUNCE:   return 11;
        case EASE_IN_OUT_CIRC:
        case EASE_IN_OUT_BACK:
        case EASE_IN_OUT_ELASTIC:
        case EASE_IN_OUT_BOUNCE:return 12;
        default:                return 0;
    }
}

// RPEN 的 {x,y} 是 RPE 像素坐标，读成引擎归一化坐标
static void parseRpenPixelCoord(const char*& p, float& outX, float& outY) {
    p = skipWS(p);
    if (*p != '{') return;
    ++p;
    float px = 0.0f, py = 0.0f;
    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') break;
        const char* ks = p + 1;
        p = skipString(p);
        size_t kl = p - ks;
        unsigned int h = hashString(ks, kl);
        SKIP_KEY_COLON();
        if (h == HASH_x) { parseFloatFast(p, px); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_y) { parseFloatFast(p, py); while (*p && *p != ',' && *p != '}') ++p; }
        else p = skipValue(p);
        SKIP_TO_NEXT();
    }
    outX = rpenXToNorm(px);
    outY = rpenYToNorm(py);
}

struct RpenBlockEvent {
    RPETime startTime;
    RPETime endTime;
    float start = 0.0f;
    float end = 0.0f;
    int easing = EASE_LINEAR;
    float anchorX = 0.5f;
    float anchorY = 0.5f;
};

static const char* parseRpenBlockEvents(const char* p,
                                        std::vector<RpenBlockEvent>& events,
                                        bool withAnchor) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') { p = skipValue(p); SKIP_TO_NEXT(); continue; }
        ++p;
        RpenBlockEvent ev;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashString(ks, kl);
            SKIP_KEY_COLON();
            if (h == HASH_startTime) { parseTimeArray(p, ev.startTime); }
            else if (h == HASH_endTime) { parseTimeArray(p, ev.endTime); }
            else if (h == HASH_start) { parseFloatFast(p, ev.start); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_end) { parseFloatFast(p, ev.end); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingType) { int v = EASE_LINEAR; parseIntFast(p, v); ev.easing = v; while (*p && *p != ',' && *p != '}') ++p; }
            else if (withAnchor && h == HASH_anchor) { parseRpenPixelCoord(p, ev.anchorX, ev.anchorY); }
            else p = skipValue(p);
            SKIP_TO_NEXT();
        }
        events.push_back(ev);
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

// 引擎只支持一段 Active 区间；RPEN 有多段时取最长的一段
static const char* parseRpenActiveIntervals(const char* p, const Chart& chart,
                                            float& outEnable, float& outDisable) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    float best = -1.0f;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') { p = skipValue(p); SKIP_TO_NEXT(); continue; }
        ++p;
        RPETime st, et;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashString(ks, kl);
            SKIP_KEY_COLON();
            if (h == HASH_startTime) { parseTimeArray(p, st); }
            else if (h == HASH_endTime) { parseTimeArray(p, et); }
            else p = skipValue(p);
            SKIP_TO_NEXT();
        }
        float s = chart.timeToSeconds(st), e = chart.timeToSeconds(et);
        if (e > s && e - s > best) { best = e - s; outEnable = s; outDisable = e; }
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}

struct RpenKey {
    float time = 0.0f;
    float value = 0.0f;
    int easing = 0;
    float anchorX = 0.5f;
    float anchorY = 0.5f;
};

enum RpenValueKind { RPEN_MOVE_X, RPEN_MOVE_Y, RPEN_RAW };

static void buildRpenKeyTrack(const std::vector<RpenBlockEvent>& src, const Chart& chart,
                              RpenValueKind kind, std::vector<RpenKey>& out) {
    for (size_t i = 0; i < src.size(); ++i) {
        const RpenBlockEvent& ev = src[i];
        RpenKey k0, k1;
        k0.time = chart.timeToSeconds(ev.startTime);
        k1.time = chart.timeToSeconds(ev.endTime);
        switch (kind) {
            case RPEN_MOVE_X: k0.value = rpenXToNorm(ev.start); k1.value = rpenXToNorm(ev.end); break;
            case RPEN_MOVE_Y: k0.value = rpenYToNorm(ev.start); k1.value = rpenYToNorm(ev.end); break;
            default:          k0.value = ev.start;               k1.value = ev.end;               break;
        }
        k0.easing = rpenEasingToOfficial(ev.easing);
        k1.easing = 0;   // 段间空隙保持线性，不会继承上一段缓动
        k0.anchorX = k1.anchorX = ev.anchorX;
        k0.anchorY = k1.anchorY = ev.anchorY;
        out.push_back(k0);
        out.push_back(k1);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const RpenKey& a, const RpenKey& b) { return a.time < b.time; });
}

static void mergeRpenMoveTracks(const std::vector<RpenKey>& xs,
                                const std::vector<RpenKey>& ys,
                                std::vector<BlockAreaMoveEvent>& out) {
    if (xs.empty() && ys.empty()) return;
    float cx = 0.5f, cy = 0.5f, ex = 0, ey = 0;
    size_t ix = 0, iy = 0;

    BlockAreaMoveEvent first;
    first.time = 0.0f; first.endX = cx; first.endY = cy;
    first.easingTypeX = ex; first.easingTypeY = ey;
    out.push_back(first);

    while (ix < xs.size() || iy < ys.size()) {
        float t;
        if (ix >= xs.size()) t = ys[iy].time;
        else if (iy >= ys.size()) t = xs[ix].time;
        else t = std::min(xs[ix].time, ys[iy].time);
        while (ix < xs.size() && xs[ix].time <= t + 1e-6f) { cx = xs[ix].value; ex = xs[ix].easing; ++ix; }
        while (iy < ys.size() && ys[iy].time <= t + 1e-6f) { cy = ys[iy].value; ey = ys[iy].easing; ++iy; }
        BlockAreaMoveEvent e;
        e.time = t; e.endX = cx; e.endY = cy;
        e.easingTypeX = ex; e.easingTypeY = ey;
        out.push_back(e);
    }
}

static void mergeRpenScaleTracks(const std::vector<RpenKey>& xs,
                                 const std::vector<RpenKey>& ys,
                                 std::vector<BlockAreaScaleEvent>& out) {
    if (xs.empty() && ys.empty()) return;
    float sx = 1.0f, sy = 1.0f, ex = 0, ey = 0, ax = 0.5f, ay = 0.5f;
    size_t ix = 0, iy = 0;

    BlockAreaScaleEvent first;
    first.time = 0.0f; first.scaleX = sx; first.scaleY = sy;
    first.easingTypeX = ex; first.easingTypeY = ey;
    first.anchorX = ax; first.anchorY = ay;
    out.push_back(first);

    while (ix < xs.size() || iy < ys.size()) {
        float t;
        if (ix >= xs.size()) t = ys[iy].time;
        else if (iy >= ys.size()) t = xs[ix].time;
        else t = std::min(xs[ix].time, ys[iy].time);
        while (ix < xs.size() && xs[ix].time <= t + 1e-6f) {
            sx = xs[ix].value; ex = xs[ix].easing; ax = xs[ix].anchorX; ay = xs[ix].anchorY; ++ix;
        }
        while (iy < ys.size() && ys[iy].time <= t + 1e-6f) {
            sy = ys[iy].value; ey = ys[iy].easing; ax = ys[iy].anchorX; ay = ys[iy].anchorY; ++iy;
        }
        BlockAreaScaleEvent e;
        e.time = t; e.scaleX = sx; e.scaleY = sy;
        e.easingTypeX = ex; e.easingTypeY = ey;
        e.anchorX = ax; e.anchorY = ay;
        out.push_back(e);
    }
}

static void buildRpenRotateEvents(const std::vector<RpenBlockEvent>& src, const Chart& chart,
                                  std::vector<BlockAreaRotateEvent>& out) {
    if (src.empty()) return;
    BlockAreaRotateEvent first;
    first.time = 0.0f; first.rotation = 0.0f; first.easingType = 0;
    first.anchorX = 0.5f; first.anchorY = 0.5f;
    out.push_back(first);
    for (size_t i = 0; i < src.size(); ++i) {
        const RpenBlockEvent& ev = src[i];
        BlockAreaRotateEvent k0, k1;
        k0.time = chart.timeToSeconds(ev.startTime);
        k1.time = chart.timeToSeconds(ev.endTime);
        k0.rotation = ev.start; k1.rotation = ev.end;
        k0.easingType = rpenEasingToOfficial(ev.easing);
        k1.easingType = 0;
        k0.anchorX = k1.anchorX = ev.anchorX;
        k0.anchorY = k1.anchorY = ev.anchorY;
        out.push_back(k0);
        out.push_back(k1);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const BlockAreaRotateEvent& a, const BlockAreaRotateEvent& b) { return a.time < b.time; });
}

static const char* parseRpenBlockAreaList(const char* p, const Chart& chart,
                                          std::vector<BlockArea>& areas) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') { p = skipValue(p); SKIP_TO_NEXT(); continue; }
        ++p;
        BlockArea area;
        std::vector<RpenBlockEvent> mvX, mvY, rot, scX, scY;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* ks = p + 1;
            p = skipString(p);
            size_t kl = p - ks;
            unsigned int h = hashString(ks, kl);
            SKIP_KEY_COLON();
            if (h == HASH_topRight) { parseRpenPixelCoord(p, area.topRightX, area.topRightY); }
            else if (h == HASH_bottomLeft) { parseRpenPixelCoord(p, area.bottomLeftX, area.bottomLeftY); }
            else if (h == HASH_appearTime) { RPETime t; parseTimeArray(p, t); area.appearTime = chart.timeToSeconds(t); }
            else if (h == HASH_disappearTime) { RPETime t; parseTimeArray(p, t); area.disappearTime = chart.timeToSeconds(t); }
            else if (h == HASH_isInvert) {
                if (strncmp(p, "true", 4) == 0) area.isSubtract = true;
                else if (strncmp(p, "false", 5) == 0) area.isSubtract = false;
                else { int v = 0; if (parseIntFast(p, v)) area.isSubtract = (v != 0); }
                while (*p && *p != ',' && *p != '}') ++p;
            }
            else if (h == HASH_activeIntervals) { p = parseRpenActiveIntervals(p, chart, area.enableTime, area.disableTime); }
            else if (h == HASH_moveXEvents) { p = parseRpenBlockEvents(p, mvX, false); }
            else if (h == HASH_moveYEvents) { p = parseRpenBlockEvents(p, mvY, false); }
            else if (h == HASH_rotateEvents) { p = parseRpenBlockEvents(p, rot, true); }
            else if (h == HASH_scaleXEvents) { p = parseRpenBlockEvents(p, scX, true); }
            else if (h == HASH_scaleYEvents) { p = parseRpenBlockEvents(p, scY, true); }
            else p = skipValue(p);
            SKIP_TO_NEXT();
        }
        if (area.enableTime == 0.0f && area.disableTime == 0.0f) {
            area.enableTime = area.appearTime;
            area.disableTime = area.appearTime;
        }
        std::vector<RpenKey> kx, ky;
        buildRpenKeyTrack(mvX, chart, RPEN_MOVE_X, kx);
        buildRpenKeyTrack(mvY, chart, RPEN_MOVE_Y, ky);
        mergeRpenMoveTracks(kx, ky, area.moveEvents);
        buildRpenRotateEvents(rot, chart, area.rotateEvents);
        kx.clear(); ky.clear();
        buildRpenKeyTrack(scX, chart, RPEN_RAW, kx);
        buildRpenKeyTrack(scY, chart, RPEN_RAW, ky);
        mergeRpenScaleTracks(kx, ky, area.scaleEvents);
        areas.push_back(std::move(area));
        p = skipWS(p);
        if (*p == ',') ++p;
    }
    return p;
}


// 快速字符串比较（不分配内存）
static inline bool keyEquals(const char* keyStart, size_t keyLen, unsigned int hash) {
    return hash == hashString(keyStart, keyLen);
}

// bezierPoints = [x1, y1, x2, y2]；形态不对保持全 0
static const char* parseBezierPoints(const char* p, float pts[4]) {
    p = skipWS(p);
    if (*p != '[') return skipValue(p);
    ++p;
    for (int i = 0; i < 4; ++i) {
        p = skipWS(p);
        if (i > 0 && *p == ',') { ++p; p = skipWS(p); }
        if (!parseFloatFast(p, pts[i])) break;
        while (*p && *p != ',' && *p != ']') ++p;
    }
    while (*p && *p != ']') ++p;
    if (*p == ']') ++p;
    return p;
}

// [r, g, b]（0-255）；形态不对整值跳过，保持调用方给的默认值
static const char* parseRgbTriple(const char* p, float out[3]) {
    p = skipWS(p);
    if (*p != '[') return skipValue(p);
    ++p;
    for (int i = 0; i < 3; ++i) {
        p = skipWS(p);
        if (i > 0 && *p == ',') { ++p; p = skipWS(p); }
        if (!parseFloatFast(p, out[i])) break;
        while (*p && *p != ',' && *p != ']') ++p;
    }
    while (*p && *p != ']') ++p;
    if (*p == ']') ++p;
    return p;
}

// true / false / 0 / 1
static const char* parseBoolValue(const char* p, bool& out) {
    p = skipWS(p);
    if (strncmp(p, "true", 4) == 0)  { out = true;  return p + 4; }
    if (strncmp(p, "false", 5) == 0) { out = false; return p + 5; }
    int v = 0;
    parseIntFast(p, v);
    out = (v != 0);
    while (*p && *p != ',' && *p != '}') ++p;
    return p;
}

static const char* parseLineEventsFast(const char* p, std::vector<LineEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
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
            std::cerr << "[ChartParser] WARN: LineEvent item unexpected: '" << *p << "'" << std::endl;
            p = skipValue(p);
            p = skipWS(p);
            if (*p == ',') ++p;
            continue;
        }
        ++p;
        LineEvent ev;
        bool hasStartTime = false, hasEndTime = false;
        float easingLeft = 0.0f, easingRight = 1.0f;
        int bezier = 0;
        float bezierPoints[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_startTime) { hasStartTime = parseTimeArray(p, ev.startTime); }
            else if (h == HASH_endTime) { hasEndTime = parseTimeArray(p, ev.endTime); }
            else if (h == HASH_start) { parseFloatFast(p, ev.startValue); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_end) { parseFloatFast(p, ev.endValue); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingType) { parseIntFast(p, ev.easingType); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingLeft) { parseFloatFast(p, easingLeft); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingRight) { parseFloatFast(p, easingRight); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezier) { parseIntFast(p, bezier); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezierPoints) { p = parseBezierPoints(p, bezierPoints); }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        if (hasStartTime && hasEndTime) {
            initTween(ev.tw, ev.easingType, easingLeft, easingRight, bezier, bezierPoints);
            events.push_back(ev);
        }
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseColorEventsFast(const char* p, std::vector<ColorEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        ColorEvent ev;
        bool hasStartTime = false, hasEndTime = false;
        float easingLeft = 0.0f, easingRight = 1.0f;
        int bezier = 0;
        float bezierPoints[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_startTime) { hasStartTime = parseTimeArray(p, ev.startTime); }
            else if (h == HASH_endTime) { hasEndTime = parseTimeArray(p, ev.endTime); }
            else if (h == HASH_easingType) { parseIntFast(p, ev.easingType); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingLeft) { parseFloatFast(p, easingLeft); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingRight) { parseFloatFast(p, easingRight); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezier) { parseIntFast(p, bezier); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezierPoints) { p = parseBezierPoints(p, bezierPoints); }
            else if (h == HASH_start) {
                if (*p == '[') { ++p; parseFloatFast(p, ev.startR); while (*p != ',') ++p; ++p;
                    parseFloatFast(p, ev.startG); while (*p != ',') ++p; ++p;
                    parseFloatFast(p, ev.startB); while (*p != ']') ++p; ++p; }
            } else if (h == HASH_end) {
                if (*p == '[') { ++p; parseFloatFast(p, ev.endR); while (*p != ',') ++p; ++p;
                    parseFloatFast(p, ev.endG); while (*p != ',') ++p; ++p;
                    parseFloatFast(p, ev.endB); while (*p != ']') ++p; ++p; }
            } else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        if (hasStartTime && hasEndTime) {
            initTween(ev.tw, ev.easingType, easingLeft, easingRight, bezier, bezierPoints);
            events.push_back(ev);
        }
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseTextEventsFast(const char* p, std::vector<TextEvent>& events) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        TextEvent ev;
        bool hasStartTime = false, hasEndTime = false;
        float easingLeft = 0.0f, easingRight = 1.0f;
        int bezier = 0;
        float bezierPoints[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_startTime) { hasStartTime = parseTimeArray(p, ev.startTime); }
            else if (h == HASH_endTime) { hasEndTime = parseTimeArray(p, ev.endTime); }
            else if (h == HASH_start) {
                if (*p == '"') { const char* vs = p + 1; p = skipString(p); ev.startText.assign(vs, p - vs); ++p; }
            } else if (h == HASH_end) {
                if (*p == '"') { const char* vs = p + 1; p = skipString(p); ev.endText.assign(vs, p - vs); ++p; }
            } else if (h == HASH_easingType) { parseIntFast(p, ev.easingType); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingLeft) { parseFloatFast(p, easingLeft); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_easingRight) { parseFloatFast(p, easingRight); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezier) { parseIntFast(p, bezier); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_bezierPoints) { p = parseBezierPoints(p, bezierPoints); }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        if (hasStartTime && hasEndTime) {
            initTween(ev.tw, ev.easingType, easingLeft, easingRight, bezier, bezierPoints);
            events.push_back(ev);
        }
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseNoteControlEventsFast(const char* p, std::vector<NoteControlEvent>& controls) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        NoteControlEvent ctrl;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_pos || h == HASH_size || h == HASH_skew || h == HASH_y || h == HASH_alpha) {
                parseFloatFast(p, ctrl.value); while (*p && *p != ',' && *p != '}') ++p;
            } else if (h == HASH_easing) { parseIntFast(p, ctrl.easing); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_x) { parseFloatFast(p, ctrl.x); while (*p && *p != ',' && *p != '}') ++p; }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        controls.push_back(ctrl);
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseNotesFast(const char* p, std::vector<ChartNote>& notes) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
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
            std::cerr << "[ChartParser] WARN: Note item unexpected: '" << *p << "'" << std::endl;
            p = skipValue(p);
            p = skipWS(p);
            if (*p == ',') ++p;
            continue;
        }
        ++p;
        ChartNote note;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_type) { parseIntFast(p, note.type); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_startTime) { parseTimeArray(p, note.startTime); }
            else if (h == HASH_endTime) { parseTimeArray(p, note.endTime); }
            else if (h == HASH_positionX) { parseFloatFast(p, note.positionX); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_speed) { parseFloatFast(p, note.speed); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_size) { parseFloatFast(p, note.size); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_alpha) { parseFloatFast(p, note.alpha); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_yOffset) { parseFloatFast(p, note.yOffset); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_above) { int v; parseIntFast(p, v); note.above = (v == 1); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_isFake) { int v; parseIntFast(p, v); note.isFake = (v == 1); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_visibleTime) { parseFloatFast(p, note.visibleTime); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_judgeArea) { parseFloatFast(p, note.judgeArea); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_hitsound) {
                if (*p == '"') { const char* vs = p + 1; p = skipString(p); note.hitsound.assign(vs, p - vs); ++p; }
                else { p = skipValue(p); }
            }
            // tint 早期版本叫 color，定义不变（Phira Document 5.1.4）；两者都可空
            else if (h == HASH_tint || h == HASH_color) {
                if (*p == '[') { p = parseRgbTriple(p, note.tint); note.hasTint = true; }
                else { p = skipValue(p); }
            }
            else if (h == HASH_tintHitEffects) {
                if (*p == '[') { p = parseRgbTriple(p, note.tintHitFx); note.hasTintHitFx = true; }
                else { p = skipValue(p); }
            }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        notes.push_back(note);
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseEventLayersFast(const char* p, JudgeLine& line) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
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
            std::cerr << "[ChartParser] WARN: eventLayers item unexpected: '" << *p << "'" << std::endl;
            p = skipValue(p);
            p = skipWS(p);
            if (*p == ',') ++p;
            continue;
        }
        ++p;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_moveXEvents) { p = parseLineEventsFast(p, line.moveXEvents); }
            else if (h == HASH_moveYEvents) { p = parseLineEventsFast(p, line.moveYEvents); }
            else if (h == HASH_rotateEvents) { p = parseLineEventsFast(p, line.rotateEvents); }
            else if (h == HASH_alphaEvents) { p = parseLineEventsFast(p, line.alphaEvents); }
            else if (h == HASH_speedEvents) { p = parseLineEventsFast(p, line.speedEvents); }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseExtendedFast(const char* p, JudgeLine& line) {
    p = skipWS(p);
    if (*p != '{') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') break;
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = p - keyStart;
        unsigned int h = hashString(keyStart, keyLen);
        SKIP_KEY_COLON();
        if (h == HASH_colorEvents) { p = parseColorEventsFast(p, line.colorEvents); }
        else if (h == HASH_scaleXEvents) { p = parseLineEventsFast(p, line.scaleXEvents); }
        else if (h == HASH_scaleYEvents) { p = parseLineEventsFast(p, line.scaleYEvents); }
        else if (h == HASH_inclineEvents) { p = parseLineEventsFast(p, line.inclineEvents); }
        else if (h == HASH_textEvents) { p = parseTextEventsFast(p, line.textEvents); }
        else { p = skipValue(p); }
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseJudgeLineFast(const char* p, JudgeLine& line) {
    p = skipWS(p);
    if (*p != '{') {
        std::cerr << "[ChartParser] ERROR: JudgeLine does not start with '{'" << std::endl;
        std::cerr << "[ChartParser]        Got char: '" << *p << "' (0x" << std::hex << (int)(unsigned char)*p << std::dec << ")" << std::endl;
        std::cerr << "[ChartParser]        Context: " << std::string(p, std::min((size_t)80, strlen(p))) << std::endl;
        return p;
    }
    ++p;
    
	line.moveXEvents.reserve(32);
    line.moveYEvents.reserve(32);
    line.rotateEvents.reserve(32);
    line.alphaEvents.reserve(32);
    line.speedEvents.reserve(32);
    line.scaleXEvents.reserve(16);
    line.scaleYEvents.reserve(16);
    line.inclineEvents.reserve(16);
    line.colorEvents.reserve(16);
    line.textEvents.reserve(8);
    line.posControl.reserve(16);
    line.sizeControl.reserve(16);
    line.skewControl.reserve(16);
    line.yControl.reserve(16);
    line.alphaControl.reserve(16);
    line.notes.reserve(256);
    
    
    int noteCount = 0;
    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') {
            std::cerr << "[ChartParser] ERROR: Expected key in JudgeLine at position " << (p - line.name.c_str()) << std::endl;
            break;
        }
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = p - keyStart;
        unsigned int h = hashString(keyStart, keyLen);
        SKIP_KEY_COLON();
        if (h == HASH_Name) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); line.name.assign(vs, p - vs); ++p; }
        } else if (h == HASH_Texture) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); line.texturePath.assign(vs, p - vs); ++p; }
        } else if (h == HASH_bpmfactor) { parseFloatFast(p, line.bpmFactor); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_zOrder) { parseIntFast(p, line.zOrder); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_father) { parseIntFast(p, line.father); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_isCover) { parseIntFast(p, line.isCover); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_isGif) { int v; parseIntFast(p, v); line.isGif = (v != 0); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_Group) { parseIntFast(p, line.group); while (*p && *p != ',' && *p != '}') ++p; }
        else if (h == HASH_attachUI) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); line.attachUI.assign(vs, p - vs); ++p; }
            else if (*p == '-' || (*p >= '0' && *p <= '9')) {
                int value = 0;
                if (parseIntFast(p, value)) line.attachUI = std::to_string(value);
                while (*p && *p != ',' && *p != '}') ++p;
            } else { p = skipValue(p); }
        }
        else if (h == HASH_rotateWithFather) { p = parseBoolValue(p, line.rotateWithFather); }
        else if (h == HASH_anchor) {
            if (*p == '[') { ++p; parseFloatFast(p, line.anchorX); while (*p != ',') ++p; ++p;
                parseFloatFast(p, line.anchorY); while (*p != ']') ++p; ++p; }
        }
        else if (h == HASH_eventLayers) { p = parseEventLayersFast(p, line); }
        else if (h == HASH_extended) { p = parseExtendedFast(p, line); }
        else if (h == HASH_notes) { 
            p = parseNotesFast(p, line.notes); 
            noteCount = (int)line.notes.size();
        }
        else if (h == HASH_posControl) { p = parseNoteControlEventsFast(p, line.posControl); }
        else if (h == HASH_sizeControl) { p = parseNoteControlEventsFast(p, line.sizeControl); }
        else if (h == HASH_skewControl) { p = parseNoteControlEventsFast(p, line.skewControl); }
        else if (h == HASH_yControl) { p = parseNoteControlEventsFast(p, line.yControl); }
        else if (h == HASH_alphaControl) { p = parseNoteControlEventsFast(p, line.alphaControl); }
        else { 
            std::string key(keyStart, keyLen);
            if (key != "numOfNotes") {
                std::cerr << "[ChartParser] WARN: Unrecognized JudgeLine key: " << key << std::endl;
            }
            p = skipValue(p); 
        }
        SKIP_TO_NEXT();
    }
    if (noteCount > 0) {
        std::cerr << "[ChartParser]   Line '" << line.name << "': " << noteCount << " notes" << std::endl;
    }
    return p;
}

static const char* parseBPMListFast(const char* p, std::vector<BPMInfo>& bpmList) {
    p = skipWS(p);
    if (*p != '[') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == ']') { ++p; break; }
        if (*p != '{') break;
        ++p;
        BPMInfo bpm;
        while (true) {
            p = skipWS(p);
            if (*p == '}') { ++p; break; }
            if (*p != '"') break;
            const char* keyStart = p + 1;
            p = skipString(p);
            size_t keyLen = p - keyStart;
            unsigned int h = hashString(keyStart, keyLen);
            SKIP_KEY_COLON();
            if (h == HASH_bpm) { parseFloatFast(p, bpm.bpm); while (*p && *p != ',' && *p != '}') ++p; }
            else if (h == HASH_startTime) { parseTimeArray(p, bpm.startTime); }
            else { p = skipValue(p); }
            SKIP_TO_NEXT();
        }
        bpmList.push_back(bpm);
        SKIP_TO_NEXT();
    }
    return p;
}

static const char* parseMETA(const char* p, ChartMeta& meta) {
    p = skipWS(p);
    if (*p != '{') return p;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') break;
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = p - keyStart;
        unsigned int h = hashString(keyStart, keyLen);
        SKIP_KEY_COLON();
        if (h == HASH_name) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.name.assign(vs, p - vs); ++p; }
        } else if (h == HASH_level) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.level.assign(vs, p - vs); ++p; }
        } else if (h == HASH_composer) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.composer.assign(vs, p - vs); ++p; }
        } else if (h == HASH_charter) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.charter.assign(vs, p - vs); ++p; }
        } else if (h == HASH_song) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.songPath.assign(vs, p - vs); ++p; }
        } else if (h == HASH_background) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.backgroundPath.assign(vs, p - vs); ++p; }
        } else if (h == HASH_duration) { parseFloatFast(p, meta.duration); while (*p && *p != ',' && *p != '}') ++p; }
        // RPE 的 META.offset 是毫秒，符号与引擎内部偏移约定相反
        else if (h == HASH_offset) { parseFloatFast(p, meta.offset); meta.offset /= -1000.0f; while (*p && *p != ',' && *p != '}') ++p; }
        // illustrator
        else if (h == HASH_illustrator || h == HASH_Illustrator) {
            if (*p == '"') { const char* vs = p + 1; p = skipString(p); meta.illustrator.assign(vs, p - vs); ++p; }
        }
        // difficulty（兼容数字/字符串）
        else if (h == HASH_difficulty || h == HASH_Difficulty) {
            if (*p == '"') {
                const char* vs = p + 1; p = skipString(p);
                meta.difficulty = atoi(std::string(vs, p - vs).c_str());
                ++p;
            } else {
                parseIntFast(p, meta.difficulty);
                while (*p && *p != ',' && *p != '}') ++p;
            }
        }
        // RPEVersion 数字/字符串都有，认不出来就保留默认 160
        else if (h == HASH_RPEVersion) {
            if (*p == '"') {
                const char* vs = p + 1; p = skipString(p);
                meta.rpeVersion = atoi(std::string(vs, p - vs).c_str());
                ++p;
            } else {
                parseIntFast(p, meta.rpeVersion);
                while (*p && *p != ',' && *p != '}') ++p;
            }
        }
        else { p = skipValue(p); }
        SKIP_TO_NEXT();
    }
    return p;
}

#undef SKIP_TO_NEXT
#undef SKIP_KEY_COLON

bool parseChartFromString(const std::string& jsonStr, Chart& outChart) {
    outChart = Chart();
    outChart.judgeLines.reserve(64);
    outChart.bpmList.reserve(16);

    const char* p = jsonStr.c_str();
    p = skipWS(p);
    if (*p != '{') {
        CHART_LOG_ERR("[ChartParser] ERROR: JSON does not start with '{'" << std::endl);
        return false;
    }
    ++p;
    bool hasBPMList = false;
    bool hasMETA = false;
    bool hasJudgeLineList = false;
    int lineCount = 0;

    while (true) {
        p = skipWS(p);
        if (*p == '}') { ++p; break; }
        if (*p != '"') {
            CHART_LOG_ERR("[ChartParser] ERROR: Expected key string" << std::endl);
            return false;
        }
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = p - keyStart;
        unsigned int h = hashString(keyStart, keyLen);
        ++p; p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);
        if (h == HASH_BPMList) {
            p = parseBPMListFast(p, outChart.bpmList);
            hasBPMList = true;
            CHART_LOG_INFO("[ChartParser] Parsed BPMList: "
                           << outChart.bpmList.size() << " entries" << std::endl);
        }
        else if (h == HASH_META) {
            p = parseMETA(p, outChart.meta);
            hasMETA = true;
            CHART_LOG_INFO("[ChartParser] Parsed META: name="
                           << outChart.meta.name << std::endl);
        }
        else if (h == HASH_judgeLineList) {
            hasJudgeLineList = true;
            p = skipWS(p);
            if (*p == '[') {
                ++p;
                int lineIdx = 0;
                while (true) {
                    p = skipWS(p);
                    if (*p == ']') { ++p; break; }
                    if (*p == '{') {
                        JudgeLine line;
                        p = parseJudgeLineFast(p, line);
                        outChart.judgeLines.push_back(std::move(line));
                        lineCount++;
                    } else if (*p == 'n' && strncmp(p, "null", 4) == 0) {
                        CHART_LOG_ERR("[ChartParser] WARN: JudgeLine["
                                      << lineIdx << "] is null" << std::endl);
                        p += 4;
                    } else {
                        CHART_LOG_ERR("[ChartParser] WARN: JudgeLine["
                                      << lineIdx << "] unexpected token: '"
                                      << *p << "'" << std::endl);
                        p = skipValue(p);
                    }
                    lineIdx++;
                    p = skipWS(p);
                    if (*p == ',') ++p;
                }
                CHART_LOG_INFO("[ChartParser] Parsed judgeLineList: "
                               << lineCount << " lines" << std::endl);
            } else {
                CHART_LOG_ERR("[ChartParser] ERROR: judgeLineList not array" << std::endl);
                return false;
            }
        }
        else if (h == HASH_blockAreaList) {
            p = parseRpenBlockAreaList(p, outChart, outChart.blockAreas);
            CHART_LOG_INFO("[ChartParser] Parsed RPEN blockAreaList: "
                           << outChart.blockAreas.size() << " areas" << std::endl);
        } else {
            std::string key(keyStart, keyLen);
            if (key != "formatVersion" && key != "offset" && key != "judgeLineGroup" &&
                key != "effects" && key != "rpeNextEditTime" && key != "noiseAreaLayers") {
                CHART_LOG_ERR("[ChartParser] WARN: Unrecognized key: "
                              << key << std::endl);
            }
            p = skipValue(p);
        }
        p = skipWS(p);
        if (*p == ',') ++p;
    }

    CHART_LOG_INFO("[ChartParser] Parse summary: BPMList=" << hasBPMList
                   << ", META=" << hasMETA
                   << ", judgeLineList=" << hasJudgeLineList
                   << ", lines=" << lineCount << std::endl);

    if (!outChart.judgeLines.empty()) {
        outChart.sortAllEvents();
    }

    if (outChart.meta.difficulty <= 0) {
        const std::string& lv = outChart.meta.level;
        int parsed = 0;
        bool found = false;
        for (char c : lv) {
            if (c >= '0' && c <= '9') { parsed = parsed * 10 + (c - '0'); found = true; }
            else if (found) break;
        }
        outChart.meta.difficulty = found ? parsed : 0;
    }

    if (outChart.judgeLines.empty()) {
        CHART_LOG_ERR("[ChartParser] ERROR: No judge lines found" << std::endl);
        return false;
    }
    return true;
}

bool parseChartFromFile(const std::string& jsonPath, Chart& outChart) {
    FILE* file = fopen(jsonPath.c_str(), "rb");
    if (!file) {
        std::cerr << "[ChartParser] ERROR: Failed to open file: "
                  << jsonPath << std::endl;
        return false;
    }

    PHI_FSEEK64(file, 0, SEEK_END);
    int64_t size = (int64_t)PHI_FTELL64(file);
    if (size <= 0) {
        std::cerr << "[ChartParser] ERROR: empty or unseekable file: "
                  << jsonPath << " (size=" << size << ")" << std::endl;
        fclose(file);
        return false;
    }
    if (size > MAX_CHART_FILE_SIZE_BYTES) {
        std::cerr << "[ChartParser] ERROR: file too large ("
                  << size << " bytes, limit=" << MAX_CHART_FILE_SIZE_BYTES
                  << "): " << jsonPath << std::endl;
        fclose(file);
        return false;
    }

    PHI_FSEEK64(file, 0, SEEK_SET);
    std::string jsonStr;
    try {
        jsonStr.resize((size_t)size);
    } catch (const std::bad_alloc&) {
        std::cerr << "[ChartParser] ERROR: out of memory reserving "
                  << size << " bytes" << std::endl;
        fclose(file);
        return false;
    }

    size_t readSize = fread(&jsonStr[0], 1, (size_t)size, file);
    fclose(file);

    if (readSize != (size_t)size) {
        std::cerr << "[ChartParser] ERROR: short read ("
                  << readSize << "/" << size << "): " << jsonPath << std::endl;
        return false;
    }

    const char* p = jsonStr.c_str();
    p = skipWS(p);
    if (*p != '{' && *p != '[') {
        std::cerr << "[ChartParser] ERROR: not valid JSON: "
                  << jsonPath << std::endl;
        return false;
    }

    return parseChartFromString(jsonStr, outChart);
}


// 谱面清单：PE 的 info.txt（逐行 Key:Value）
static bool parseInfoTxtFile(const std::string& infoPath, ChartMeta& outMeta) {
    FILE* file = fopen(infoPath.c_str(), "rb");
    if (!file) return false;

    // 跳过 UTF-8 BOM
    unsigned char bom[3] = {0};
    size_t n = fread(bom, 1, 3, file);
    if (!(n == 3 && bom[0] == 0xEF && bom[1] == 0xBB && bom[2] == 0xBF)) {
        fseek(file, 0, SEEK_SET);
    }

    std::cerr << "[InfoParser] Parsing: " << infoPath << std::endl;

    int recognized = 0;
    char line[1024];
    while (fgets(line, sizeof(line), file)) {
        char* colon = strchr(line, ':');
        if (!colon) continue;
        *colon = '\0';

        char* key = line;
        char* keyEnd = colon - 1;
        while (keyEnd > key && (*keyEnd == ' ' || *keyEnd == '\t')) *keyEnd-- = '\0';
        while (*key == ' ' || *key == '\t') ++key;

        char* value = colon + 1;
        while (*value == ' ' || *value == '\t') ++value;
        char* end = value + strlen(value) - 1;
        while (end >= value && (*end == '\n' || *end == '\r')) *end-- = '\0';

        std::string k(key);
        std::string v(value);

        // 用字符串比较，同时支持常见的大小写/别名
        bool matched = true;
        if      (k == "Name"        || k == "name")          outMeta.name           = v;
        else if (k == "Song"        || k == "song"  ||
                 k == "Path"        || k == "path"  ||
                 k == "Music"       || k == "music" ||
                 k == "Audio"       || k == "audio" ||
                 k == "BGM"         || k == "bgm")           outMeta.songPath       = v;
        else if (k == "Picture"     || k == "picture" ||
                 k == "Image"       || k == "image" ||
                 k == "Background"  || k == "background" ||
                 k == "Cover"       || k == "cover")         outMeta.backgroundPath = v;
        else if (k == "Chart"       || k == "chart")         outMeta.chartPath      = v;
        else if (k == "Level"       || k == "level")         outMeta.level          = v;
        else if (k == "Composer"    || k == "composer" ||
                 k == "Artist"      || k == "artist" ||
                 k == "Musician"    || k == "musician")      outMeta.composer       = v;
        else if (k == "Charter"     || k == "charter" ||
                 k == "Designer"    || k == "designer")      outMeta.charter        = v;
        else if (k == "Illustrator" || k == "illustrator" ||
                 k == "Illustration"|| k == "illustration" ||
                 k == "Ill"         || k == "ill")           outMeta.illustrator    = v;
        else if (k == "Difficulty"  || k == "difficulty")    outMeta.difficulty     = atoi(v.c_str());
        else if (k == "Offset"      || k == "offset")        outMeta.offset         = (float)atof(v.c_str());
        else if (k == "Duration"    || k == "duration")      outMeta.duration       = (float)atof(v.c_str());
        else if (k == "Tip"         || k == "tip")           outMeta.tip            = v;
        else if (!v.empty() && (k == "AspectRatio" || k == "aspectRatio"))
                                                              outMeta.aspectRatio    = (float)atof(v.c_str());
        else if (!v.empty() && (k == "LineLength"  || k == "lineLength"))
                                                              outMeta.lineLength     = (float)atof(v.c_str());
        else if (!v.empty() && (k == "BackgroundDim" || k == "backgroundDim"))
                                                              outMeta.backgroundDim  = (float)atof(v.c_str());
        else matched = false;

        if (matched) ++recognized;

        std::cerr << "[InfoParser]   " << (matched ? "OK " : "?? ")
                  << k << " = " << v << std::endl;
    }
    fclose(file);
    return recognized > 0;
}


// 谱面清单：Phira/prpr 的 info.yml（YAML 的 ChartInfo）
static std::string trimYml(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// 解出一个 YAML 标量。返回 false = 这个值不该覆盖 meta（null / ~ / 布尔 / 空 / 集合 / 块标记）
static bool readYmlScalar(const std::string& raw, std::string& out) {
    std::string v = trimYml(raw);
    if (v.empty()) return false;

    char c0 = v[0];
    if (c0 == '#' || c0 == '[' || c0 == '{' || c0 == '|' || c0 == '>' ||
        c0 == '&' || c0 == '*') return false;

    if (c0 == '"' || c0 == '\'') {
        std::string s;
        size_t i = 1;
        bool closed = false;
        for (; i < v.size(); ++i) {
            char c = v[i];
            if (c == c0) {
                // 单引号里 '' 才表示一个 '，双引号里遇到收尾引号即结束
                if (c0 == '\'' && i + 1 < v.size() && v[i + 1] == '\'') { s += '\''; ++i; continue; }
                closed = true;
                break;
            }
            if (c == '\\' && c0 == '"' && i + 1 < v.size()) {
                char e = v[++i];
                if      (e == 'n') s += '\n';
                else if (e == 't') s += '\t';
                else if (e == 'r') s += '\r';
                else               s += e;
                continue;
            }
            s += c;
        }
        if (!closed) return false;         // 引号没闭合：宁可当作没这条键
        out = s;
        return !out.empty();
    }

    // 无引号：空白后的 '#' 起是行尾注释
    for (size_t i = 0; i + 1 < v.size(); ++i) {
        if ((v[i] == ' ' || v[i] == '\t') && v[i + 1] == '#') { v.erase(i); break; }
    }
    v = trimYml(v);
    if (v.empty()) return false;

    std::string low;
    low.reserve(v.size());
    for (char c : v) low += (char)tolower((unsigned char)c);
    if (low == "null" || low == "~" || low == "true" || low == "false") return false;

    out = v;
    return true;
}

bool parseInfoYmlFile(const std::string& ymlPath, ChartMeta& outMeta) {
    FILE* file = fopen(ymlPath.c_str(), "rb");
    if (!file) return false;

    std::string text;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size > 0 && size < 4 * 1024 * 1024) {
        text.resize((size_t)size);
        text.resize(fread(&text[0], 1, (size_t)size, file));
    }
    fclose(file);
    if (text.empty()) return false;

    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text.erase(0, 3);
    }

    bool recognized = false;
    std::string v;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
        std::string line = text.substr(pos, lineEnd - pos);
        pos = lineEnd + 1;
        if (line.empty()) continue;

        char c0 = line[0];
        // 缩进行 = 嵌套结构；'-' 序列项；'#' 整行注释；'.' 文档结束符
        if (c0 == ' ' || c0 == '\t' || c0 == '#' || c0 == '-' || c0 == '.') continue;

        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;

        std::string key = trimYml(line.substr(0, colon));
        if (key.empty() || !readYmlScalar(line.substr(colon + 1), v)) continue;

        std::string k;
        k.reserve(key.size());
        for (char c : key) k += (char)tolower((unsigned char)c);

        if      (k == "name")        outMeta.name        = v;
        else if (k == "level")       outMeta.level       = v;
        else if (k == "charter")     outMeta.charter     = v;
        else if (k == "composer")    outMeta.composer    = v;
        else if (k == "illustrator") outMeta.illustrator = v;
        else if (k == "chart")       outMeta.chartPath   = v;
        else if (k == "music"  || k == "song" || k == "path" ||
                 k == "bgm"   || k == "audio")           outMeta.songPath       = v;
        else if (k == "illustration" || k == "background" ||
                 k == "picture" || k == "cover")         outMeta.backgroundPath = v;
        else if (k == "difficulty")  outMeta.difficulty  = (int)lround(atof(v.c_str()));
        else if (k == "offset")      outMeta.offset      = (float)atof(v.c_str());
        else if (k == "duration")    outMeta.duration    = (float)atof(v.c_str());
        else if (k == "tip")         outMeta.tip         = v;
        else if (k == "aspectratio")   { float f = (float)atof(v.c_str()); if (f > 0.0f) outMeta.aspectRatio   = f; }
        else if (k == "linelength")    { float f = (float)atof(v.c_str()); if (f > 0.0f) outMeta.lineLength    = f; }
        else if (k == "backgrounddim") outMeta.backgroundDim = (float)atof(v.c_str());
        // id / uploader / format / unlockVideo / previewStart / previewEnd / tags / intro /
        // holdPartialCover / noteUniformScale / forceAspectRatio / useRpe* / 时间戳：
        // 引擎没有对应字段，忽略
        else continue;
        recognized = true;
    }
    return recognized;
}

bool parseInfoFile(const std::string& infoPath, ChartMeta& outMeta) {
    size_t dot = infoPath.find_last_of('.');
    if (dot != std::string::npos) {
        std::string ext = infoPath.substr(dot);
        for (char& c : ext) c = (char)tolower((unsigned char)c);
        if (ext == ".yml" || ext == ".yaml") return parseInfoYmlFile(infoPath, outMeta);
    }
    return parseInfoTxtFile(infoPath, outMeta);
}

// 旧 info.txt 常缺字段（比如没有 Illustrator），只在没有 YAML 时才用。
bool parsePackInfo(const std::string& dir, ChartMeta& outMeta) {
    static const char* names[] = { "info.yml",  "Info.yml",  "info.yaml",
                                   "Info.yaml", "info.txt",  "Info.txt" };
    for (const char* name : names) {
        if (parseInfoFile(dir + "/" + name, outMeta)) return true;
    }
    return false;
}

// 判断谱面是官谱还是 RPE Json
static bool looksLikeOfficialFormat(const std::string& jsonStr) {
    size_t scanLen = jsonStr.size() < 65536 ? jsonStr.size() : 65536;
    // 只看 judgeLineList 开头附近
    // 官方特征：notesAbove / notesBelow / judgeLineMoveEvents
    // RPE 特征：eventLayers / extended / posControl
    // 谁先出现谁赢
    size_t posOfficial = std::string::npos;
    size_t posRpe      = std::string::npos;

    const char* keysOfficial[] = { "\"notesAbove\"", "\"notesBelow\"",
                                   "\"judgeLineMoveEvents\"", "\"judgeLineDisappearEvents\"" };
    const char* keysRpe[]      = { "\"eventLayers\"", "\"extended\"",
                                   "\"posControl\"", "\"sizeControl\"" };

    for (const char* k : keysOfficial) {
        size_t p = jsonStr.find(k, 0);
        if (p != std::string::npos && p < scanLen) {
            if (posOfficial == std::string::npos || p < posOfficial) posOfficial = p;
        }
    }
    for (const char* k : keysRpe) {
        size_t p = jsonStr.find(k, 0);
        if (p != std::string::npos && p < scanLen) {
            if (posRpe == std::string::npos || p < posRpe) posRpe = p;
        }
    }

    if (posOfficial == std::string::npos && posRpe == std::string::npos) {
        // 都找不到 → 默认走 RPE
        return false;
    }
    if (posOfficial == std::string::npos) return false;
    if (posRpe == std::string::npos)      return true;
    return posOfficial < posRpe;
}


// Extra 解析
//   这文件一般就几 KB，所以键名直接比长度+memcmp。
// ---- Anim 求值----

void ExtraAnim::eval(double timeSec, float* out) const {
    const int n = (kind == 2) ? 2 : (kind == 4 ? 4 : 1);
    for (int i = 0; i < 4; ++i) out[i] = 0.0f;

    if (fixed || keyframes.empty()) {
        for (int i = 0; i < n; ++i) out[i] = fixedValue[i];
        return;
    }
    const size_t count = keyframes.size();
    if (count == 1 || timeSec <= keyframes.front().time) {
        for (int i = 0; i < n; ++i) out[i] = keyframes.front().value[i];
        return;
    }
    if (timeSec >= keyframes.back().time) {
        for (int i = 0; i < n; ++i) out[i] = keyframes.back().value[i];
        return;
    }
    size_t idx = 0;
    while (idx + 2 < count && keyframes[idx + 1].time <= timeSec) ++idx;
    const ExtraKeyframe& a = keyframes[idx];
    const ExtraKeyframe& b = keyframes[idx + 1];

    double span = b.time - a.time;
    float p = (span > 0.0) ? (float)((timeSec - a.time) / span) : 1.0f;
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;

    float e = evalTween(a.tw, p);
    for (int i = 0; i < n; ++i) out[i] = a.value[i] + (b.value[i] - a.value[i]) * e;
}

// ---- 时基（BpmList::new + time_beats）----

double ChartExtra::timeToSeconds(const RPETime& t) const {
    double target = (double)t.toFloat();
    if (bpm.empty()) return target * 0.5;

    size_t i = 0;
    while (i + 1 < bpm.size() && bpm[i + 1].first <= target) ++i;

    double time = 0.0;
    for (size_t k = 1; k <= i; ++k) {
        time += (bpm[k].first - bpm[k - 1].first) * (60.0 / bpm[k - 1].second);
    }
    return time + (target - bpm[i].first) * (60.0 / bpm[i].second);
}

// ---- JSON 小工具 ----

static bool extraKeyIs(const char* start, size_t len, const char* name) {
    size_t n = strlen(name);
    return n == len && memcmp(start, name, n) == 0;
}

static const char* extraParseNumber(const char* p, double& out) {
    p = skipWS(p);
    char* end = NULL;
    out = strtod(p, &end);
    if (end == p) return NULL;
    return end;
}

// 命中 want 键就把 val 停在它的值上
static bool extraFindKeyValue(const char* p, const char* want, const char*& val) {
    if (*p != '{') return false;
    ++p;
    while (true) {
        p = skipWS(p);
        if (*p == '}' || !*p) return false;
        if (*p != '"') { p = skipValue(p); p = skipWS(p); if (*p == ',') ++p; continue; }
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = (size_t)(p - keyStart);
        ++p;
        p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);
        if (extraKeyIs(keyStart, keyLen, want)) { val = p; return true; }
        p = skipValue(p);
        p = skipWS(p);
        if (*p == ',') ++p;
    }
}

// 数字 / [x,y] / [r,g,b,a]；返回分量个数（0 = 形态不对）
static int extraParseScalars(const char*& p, float* out, int maxN) {
    p = skipWS(p);
    if (*p != '[') {
        double d;
        const char* q = extraParseNumber(p, d);
        if (!q) return 0;
        out[0] = (float)d;
        p = q;
        return 1;
    }
    const char* arrStart = p;
    ++p;
    int n = 0;
    bool closed = false;
    while (n < maxN) {
        double d;
        const char* q = extraParseNumber(p, d);
        if (!q) break;
        out[n++] = (float)d;
        p = skipWS(q);
        if (*p == ',') { ++p; continue; }
        break;
    }
    p = skipWS(p);
    if (*p == ']') { ++p; closed = true; }
    if (!closed) {
        p = skipValue(arrStart);      // 元素超标或压根不是数字数组，整段跳掉
        return 0;
    }
    return n;
}

// [beat, numerator, denominator]，也接受裸数字（有的导出会写成 550.5 这种）
static bool extraParseTime(const char*& p, RPETime& out) {
    p = skipWS(p);
    if (*p == '[') return parseTimeArray(p, out);
    double d;
    const char* q = extraParseNumber(p, d);
    if (!q) return false;
    double whole = floor(d);
    out.beat = (int)whole;
    double frac = d - whole;
    if (frac > 1e-9) {
        out.numerator = (int)(frac * 1000000.0 + 0.5);
        out.denominator = 1000000;
    } else {
        out.numerator = 0;
        out.denominator = 1;
    }
    p = q;
    return true;
}

// ---- bpm：单值或 {bpm, time} 列表 ----

static bool parseExtraBpmValue(const char* p, ChartExtra& out) {
    p = skipWS(p);
    if (*p == '[') {
        ++p;
        while (true) {
            p = skipWS(p);
            if (*p == ']' || !*p) { if (*p == ']') ++p; break; }
            if (*p != '{') { p = skipValue(p); p = skipWS(p); if (*p == ',') ++p; continue; }
            const char* val = NULL;
            double bpm = 0.0;
            RPETime t;
            if (extraFindKeyValue(p, "bpm", val)) {
                const char* q = extraParseNumber(val, bpm);
                if (!q) bpm = 0.0;
            }
            if (extraFindKeyValue(p, "time", val)) extraParseTime(val, t);
            out.bpm.push_back(std::make_pair((double)t.toFloat(), bpm));
            p = skipValue(p);
            p = skipWS(p);
            if (*p == ',') ++p;
        }
        std::sort(out.bpm.begin(), out.bpm.end(),
                  [](const std::pair<double,double>& a, const std::pair<double,double>& b) {
                      return a.first < b.first;
                  });
        return !out.bpm.empty();
    }
    double bpm;
    const char* q = extraParseNumber(p, bpm);
    if (!q) return false;
    out.bpm.push_back(std::make_pair(0.0, bpm));
    return true;
}

// ---- vars：一个变量（固定值或关键帧数组）----

struct RawExtKeyframe {
    RPETime startTime, endTime;
    double easingLeft = 0.0, easingRight = 1.0;
    int easingType = 1;
    float startV[4] = {0.0f,0.0f,0.0f,0.0f}, endV[4] = {0.0f,0.0f,0.0f,0.0f};
    int startN = 0, endN = 0;
};

// 形态 → kind：1 个 = float，2 个 = vec2，4 个 = vec4（0-255 存成 0..1）
static int extraKindFromCount(int n) {
    if (n == 1) return 1;
    if (n == 2) return 2;
    if (n == 4) return 4;
    return 0;
}

static void extraNormalizeColor(float* v, int kind) {
    if (kind == 4) {
        for (int i = 0; i < 4; ++i) v[i] /= 255.0f;
    }
}

static const char* parseExtraVarValue(const char* p, ExtraAnim& anim, const ChartExtra& extra) {
    p = skipWS(p);

    if (*p == '[') {
        const char* inside = skipWS(p + 1);
        if (*inside == '{') {
            // 关键帧数组
            std::vector<RawExtKeyframe> raws;
            ++p;
            while (true) {
                p = skipWS(p);
                if (*p == ']' || !*p) { if (*p == ']') ++p; break; }
                if (*p != '{') { p = skipValue(p); p = skipWS(p); if (*p == ',') ++p; continue; }
                RawExtKeyframe raw;
                const char* start = p;
                ++p;
                while (true) {
                    p = skipWS(p);
                    if (*p == '}' || !*p) { if (*p == '}') ++p; break; }
                    if (*p != '"') { p = skipValue(p); p = skipWS(p); if (*p == ',') ++p; continue; }
                    const char* keyStart = p + 1;
                    p = skipString(p);
                    size_t keyLen = (size_t)(p - keyStart);
                    ++p; p = skipWS(p);
                    if (*p == ':') ++p;
                    p = skipWS(p);

                    if (extraKeyIs(keyStart, keyLen, "startTime"))        extraParseTime(p, raw.startTime);
                    else if (extraKeyIs(keyStart, keyLen, "endTime"))     extraParseTime(p, raw.endTime);
                    else if (extraKeyIs(keyStart, keyLen, "easingType")) {
                        double d; const char* q = extraParseNumber(p, d);
                        if (q) { raw.easingType = (int)d; p = q; } else p = skipValue(p);
                    }
                    else if (extraKeyIs(keyStart, keyLen, "easingLeft")) {
                        double d; const char* q = extraParseNumber(p, d);
                        if (q) { raw.easingLeft = d; p = q; } else p = skipValue(p);
                    }
                    else if (extraKeyIs(keyStart, keyLen, "easingRight")) {
                        double d; const char* q = extraParseNumber(p, d);
                        if (q) { raw.easingRight = d; p = q; } else p = skipValue(p);
                    }
                    else if (extraKeyIs(keyStart, keyLen, "start"))
                        raw.startN = extraParseScalars(p, raw.startV, 4);
                    else if (extraKeyIs(keyStart, keyLen, "end"))
                        raw.endN = extraParseScalars(p, raw.endV, 4);
                    else p = skipValue(p);

                    p = skipWS(p);
                    if (*p == ',') ++p;
                }
                raws.push_back(raw);
                if (p == start) break;      // 防御：没推进就退出
            }

            int kind = 0;
            for (size_t i = 0; i < raws.size() && kind == 0; ++i) {
                kind = extraKindFromCount(raws[i].startN ? raws[i].startN : raws[i].endN);
            }
            if (kind == 0) {
                CHART_LOG_ERR("[Extra] WARN: cannot infer variable shape" << std::endl);
                anim.fixed = true;
                return p;
            }
            anim.kind = kind;
            anim.fixed = false;
            anim.keyframes.reserve(raws.size() * 2);

            const int comps = (kind == 2) ? 2 : (kind == 4 ? 4 : 1);
            for (size_t i = 0; i < raws.size(); ++i) {
                RawExtKeyframe& raw = raws[i];
                if (extraKindFromCount(raw.startN) != kind || extraKindFromCount(raw.endN) != kind) {
                    CHART_LOG_ERR("[Extra] WARN: keyframe shape mismatch, padded with 0" << std::endl);
                }
                if (kind == 4) { extraNormalizeColor(raw.startV, 4); extraNormalizeColor(raw.endV, 4); }

                ExtraKeyframe a, b;
                a.time = extra.timeToSeconds(raw.startTime);
                b.time = extra.timeToSeconds(raw.endTime);
                for (int c = 0; c < comps; ++c) { a.value[c] = raw.startV[c]; b.value[c] = raw.endV[c]; }
                for (int c = comps; c < 4; ++c)  { a.value[c] = 0.0f; b.value[c] = 0.0f; }

                // 出段缓动：a 用事件自带的曲线（含 easingLeft/easingRight 取段），
                // b 保持整段线性（与今天的 ExtraAnim::eval 行为一致）
                initTween(a.tw, raw.easingType, (float)raw.easingLeft, (float)raw.easingRight, 0, NULL);
                initTween(b.tw, 1, 0.0f, 1.0f, 0, NULL);
                anim.keyframes.push_back(a);
                anim.keyframes.push_back(b);
            }
            std::sort(anim.keyframes.begin(), anim.keyframes.end(),
                      [](const ExtraKeyframe& x, const ExtraKeyframe& y) { return x.time < y.time; });
            return p;
        }

        // 固定 vec2 / vec4
        float v[4] = {0.0f,0.0f,0.0f,0.0f};
        int n = extraParseScalars(p, v, 4);
        int kind = extraKindFromCount(n);
        if (kind == 0) {
            CHART_LOG_ERR("[Extra] WARN: bad fixed vector value" << std::endl);
            anim.fixed = true;
            return p;
        }
        extraNormalizeColor(v, kind);
        anim.kind = kind;
        anim.fixed = true;
        for (int i = 0; i < 4; ++i) anim.fixedValue[i] = v[i];
        return p;
    }

    double d;
    const char* q = extraParseNumber(p, d);
    if (!q) {
        CHART_LOG_ERR("[Extra] WARN: unsupported variable value: '" << *p << "'" << std::endl);
        anim.fixed = true;
        return skipValue(p);
    }
    anim.kind = 1;
    anim.fixed = true;
    anim.fixedValue[0] = (float)d;
    return q;
}

// ---- 一个特效 ----
static const char* parseExtraEffect(const char* p, ChartEffect& eff,
                                    const ChartExtra& extra, const std::string& rootDir) {
    p = skipWS(p);
    if (*p != '{') return skipValue(p);
    ++p;

    RPETime startT, endT;
    bool hasStart = false, hasEnd = false;
    const char* varsPos = NULL;

    while (true) {
        p = skipWS(p);
        if (*p == '}' || !*p) { if (*p == '}') ++p; break; }
        if (*p != '"') { p = skipValue(p); p = skipWS(p); if (*p == ',') ++p; continue; }
        const char* keyStart = p + 1;
        p = skipString(p);
        size_t keyLen = (size_t)(p - keyStart);
        ++p; p = skipWS(p);
        if (*p == ':') ++p;
        p = skipWS(p);

        if (extraKeyIs(keyStart, keyLen, "start"))      { hasStart = extraParseTime(p, startT); }
        else if (extraKeyIs(keyStart, keyLen, "end"))   { hasEnd = extraParseTime(p, endT); }
        else if (extraKeyIs(keyStart, keyLen, "global")) {
            eff.global = (*p == 't' && strncmp(p, "true", 4) == 0);
            p = skipValue(p);
        }
        else if (extraKeyIs(keyStart, keyLen, "shader")) {
            p = skipWS(p);
            if (*p == '"') {
                const char* text = p + 1;
                p = skipString(p);
                eff.shader.assign(text, (size_t)(p - text));
                ++p;
            } else p = skipValue(p);
        }
        else if (extraKeyIs(keyStart, keyLen, "vars"))   { varsPos = p; p = skipValue(p); }
        else p = skipValue(p);          // line / order 忽略

        p = skipWS(p);
        if (*p == ',') ++p;
    }

    if (!hasStart || !hasEnd) {
        CHART_LOG_ERR("[Extra] WARN: effect '" << eff.shader << "' has no time range" << std::endl);
        return p;
    }
    eff.startSec = extra.timeToSeconds(startT);
    eff.endSec   = extra.timeToSeconds(endT);

    // 自定义着色器：/name.glsl 相对谱面包根目录读成正文
    if (!eff.shader.empty() && eff.shader[0] == '/') {
        std::string path = rootDir.empty() ? eff.shader.substr(1)
                                           : rootDir + "/" + eff.shader.substr(1);
        if (!readChartFileToString(path, eff.fileSource) || eff.fileSource.empty()) {
            CHART_LOG_ERR("[Extra] WARN: cannot read shader: " << path << std::endl);
            eff.shader.clear();       // 渲染层据此丢掉这个特效
        }
    }

    if (varsPos) {
        varsPos = skipWS(varsPos);
        if (*varsPos == '{') {
            ++varsPos;
            while (true) {
                varsPos = skipWS(varsPos);
                if (*varsPos == '}' || !*varsPos) { if (*varsPos == '}') ++varsPos; break; }
                if (*varsPos != '"') { varsPos = skipValue(varsPos); varsPos = skipWS(varsPos); if (*varsPos == ',') ++varsPos; continue; }
                const char* nameStart = varsPos + 1;
                varsPos = skipString(varsPos);
                std::string name(nameStart, (size_t)(varsPos - nameStart));
                ++varsPos; varsPos = skipWS(varsPos);
                if (*varsPos == ':') ++varsPos;
                ExtraAnim anim;
                varsPos = parseExtraVarValue(varsPos, anim, extra);
                eff.vars.push_back(std::make_pair(name, std::move(anim)));
                varsPos = skipWS(varsPos);
                if (*varsPos == ',') ++varsPos;
            }
        }
    }
    return p;
}

// ---- 对外 ----

bool parseExtraFromString(const std::string& json, ChartExtra& out,
                          const std::string& rootDir, const Chart& chart) {
    out = ChartExtra();
    const char* root = skipWS(json.c_str());
    if (*root != '{') {
        CHART_LOG_ERR("[Extra] ERROR: extra.json is not an object" << std::endl);
        return false;
    }

    // 第一趟 bpm。特效的时间要按它换算，而 JSON 里键序不保证，所以单独先扫。
    const char* val = NULL;
    bool hasBpm = extraFindKeyValue(root, "bpm", val) && parseExtraBpmValue(val, out);
    if (!hasBpm) {
        for (size_t i = 0; i < chart.bpmList.size(); ++i) {
            out.bpm.push_back(std::make_pair((double)chart.bpmList[i].startTime.toFloat(),
                                             (double)chart.bpmList[i].bpm));
        }
        if (out.bpm.empty()) out.bpm.push_back(std::make_pair(0.0, 120.0));
        CHART_LOG_ERR("[Extra] WARN: no bpm, falling back to chart BPMList" << std::endl);
    }

    // 第二趟 effects
    val = NULL;
    if (extraFindKeyValue(root, "effects", val) && *skipWS(val) == '[') {
        ++val;
        while (true) {
            val = skipWS(val);
            if (*val == ']' || !*val) { if (*val == ']') ++val; break; }
            if (*val != '{') {
                if (*val == 'n' && strncmp(val, "null", 4) == 0) val += 4;
                else val = skipValue(val);
                val = skipWS(val);
                if (*val == ',') ++val;
                continue;
            }
            ChartEffect eff;
            val = parseExtraEffect(val, eff, out, rootDir);
            if (!eff.shader.empty()) out.effects.push_back(std::move(eff));
            val = skipWS(val);
            if (*val == ',') ++val;
        }
    }

    // videos：本构建没有视频解码器，跳过
    val = NULL;
    if (extraFindKeyValue(root, "videos", val)) {
        val = skipWS(val);
        if (*val == '[' && *skipWS(val + 1) != ']') {
            CHART_LOG_ERR("[Extra] WARN: video is disabled in this build" << std::endl);
        }
    }
    return true;
}

bool parseExtraFromFile(const std::string& jsonPath, ChartExtra& out,
                        const std::string& rootDir, const Chart& chart) {
    std::string text;
    if (!readChartFileToString(jsonPath, text)) return false;
    // 导出工具偶尔带 UTF-8 BOM
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text.erase(0, 3);
    }
    return parseExtraFromString(text, out, rootDir, chart);
}
