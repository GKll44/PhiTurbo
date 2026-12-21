#include "game.h"
#include "config.h"
#include "pointer_input.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <iostream>
#include <vector>

// 添加了·多指判定

#define PHI_TOUCH_SLOTS PHI_MAX_POINTERS

struct TouchSlot {
    int   id = -1;
    bool  active = false;

    float screenX = 0.0f, screenYFromTop = 0.0f;
    float worldX = 0.0f, worldY = 0.0f;
    float normX = 0.0f, normY = 0.0f;
    bool  insidePlayfield = false;

    // 噪域屏蔽（以手指生命周期为单位）
    bool  blockInfected = false;
    bool  blockActive = false;
    float blockTouchScale = 0.0f;
    float lastBlockX = 0.0f, lastBlockY = 0.0f;

    // flick 手势（每个槽位独立追踪速度与停顿）
    bool   flicked = false;
    bool   flickHasLastDelta = false;
    bool   flickStopped = true;
    double flickLastTime = 0.0;
    float  flickLastDeltaX = 0.0f, flickLastDeltaY = 0.0f;
};

static TouchSlot s_touches[PHI_TOUCH_SLOTS];
static std::vector<BlockTouchPoint> s_blockTouchPoints;
static float s_hoverX = 0.0f, s_hoverY = 0.0f;   // 兼容旧的单光标接口
static const float MANUAL_FLICK_THRESHOLD = 0.8f * 275.0f / 386.0f;

static TouchSlot* findSlot(int id) {
    for (TouchSlot& t : s_touches) {
        if (t.active && t.id == id) return &t;
    }
    return nullptr;
}

static TouchSlot* acquireSlot(int id) {
    if (TouchSlot* t = findSlot(id)) return t;    // 同 id 重复 DOWN：复用
    for (TouchSlot& t : s_touches) {
        if (!t.active && t.blockTouchScale <= 0.0f) {
            t = TouchSlot();                     // 整个槽位重置
            t.id = id;
            return &t;
        }
    }
    for (TouchSlot& t : s_touches) {              // 特效还在渐隐也允许抢占
        if (!t.active) {
            t = TouchSlot();
            t.id = id;
            return &t;
        }
    }
    return nullptr;                              // 超过 PHI_MAX_POINTERS，忽略
}

// ============================================================
// 噪域（BlockArea）挡判定：官方 even-odd 规则 + inset 内缩
//   落在 Active 噪域内的触点会被从输入列表移除，其下方音符自然 miss。
//   "感染"以手指生命周期为单位：一旦被挡，直到松开都保持屏蔽。
// ============================================================

static const float BLOCK_TOUCH_INSET_LOCAL = 0.05f;   // maxBlockTouchInsetLocal
static const float BLOCK_TOUCH_INSET_CLAMP = 0.25f;   // blockTouchInsetScreenHeightRatio
static const float BLOCK_TOUCH_FADE_SEC    = 0.1f;    // 官方 TouchHover Show/Hide
// 在官方 inset 之上再收一点点判定范围：普通块更难挡、减法块更容易抵消，
// 让噪域边缘的触点不被误判为屏蔽（渲染范围不变，只影响判定）。
static const float BLOCK_HIT_SHRINK_LOCAL  = 0.02f;

struct BlockRect {
    float cx, cy, cosA, sinA, halfW, halfH;
    bool  subtract;
};

// 与 block_area_render.cpp 的 makeNoiseRect 完全一致的几何（世界坐标）
static bool makeBlockRect(const BlockArea& area,
                          const BlockAreaRenderState& st, BlockRect& out) {
    float left = area.bottomLeftX, right = area.topRightX;
    float bottom = area.bottomLeftY, top = area.topRightY;
    if (right < left) std::swap(left, right);
    if (top < bottom) std::swap(bottom, top);
    out.halfW = (right - left) * (orthoRight - orthoLeft) * 0.5f * fabsf(st.scaleX);
    out.halfH = (top - bottom) * (orthoTop - orthoBottom) * 0.5f * fabsf(st.scaleY);
    const float rad = st.rotation * 3.14159265359f / 180.0f;
    out.cosA = cosf(rad);
    out.sinA = sinf(rad);
    out.cx = st.centerX;
    out.cy = st.centerY;
    out.subtract = area.isSubtract;
    return out.halfW > 0.0f && out.halfH > 0.0f;
}

// inset=true 时按官方 TryGetBlockTouchHalfSize 收缩 / 扩张：
//   普通块缩小、减法块扩大，local inset 夹在 [0, 0.25]。
static bool blockRectContains(const BlockRect& r, float px, float py, bool inset) {
    const float dx = px - r.cx;
    const float dy = py - r.cy;
    // 渲染用 R(+angle)，逆变换是 R(-angle)
    const float lx =  dx * r.cosA + dy * r.sinA;
    const float ly = -dx * r.sinA + dy * r.cosA;
    // C++ 以屏幕高度归一化世界坐标，等价于官方 0.05 * (2/aspect)。
    // 判定额外再收 BLOCK_HIT_SHRINK_LOCAL，缩小噪域的实际屏蔽范围。
    const float insetLocal = (inset ? BLOCK_TOUCH_INSET_LOCAL : 0.0f)
                           + BLOCK_HIT_SHRINK_LOCAL;
    const float insetWorld = insetLocal * (orthoTop - orthoBottom);
    const float ix = std::min(insetWorld,
                              BLOCK_TOUCH_INSET_CLAMP * 2.0f * r.halfW);
    const float iy = std::min(insetWorld,
                              BLOCK_TOUCH_INSET_CLAMP * 2.0f * r.halfH);
    const float sign = r.subtract ? 1.0f : -1.0f;
    const float hx = r.halfW + sign * ix;
    const float hy = r.halfH + sign * iy;
    if (hx <= 0.0f || hy <= 0.0f) return false;
    return fabsf(lx) <= hx && fabsf(ly) <= hy;
}

static bool isTouchBlockedByBlockAreas(float px, float py) {
    if (!chartState.chartLoaded || chartState.currentChart.blockAreas.empty()) return false;
    const size_t count = std::min(chartState.currentChart.blockAreas.size(),
                                  chartState.blockAreaStates.size());
    bool origNormal = false, insNormal = false;
    int  origSubtract = 0, insSubtract = 0;
    for (size_t i = 0; i < count; ++i) {
        const BlockArea& area = chartState.currentChart.blockAreas[i];
        const BlockAreaRenderState& st = chartState.blockAreaStates[i];
        if (!st.isActive) continue;   // == 官方 enableTime <= t < disableTime
        BlockRect r;
        if (!makeBlockRect(area, st, r)) continue;
        if (blockRectContains(r, px, py, false)) {
            if (r.subtract) ++origSubtract; else origNormal = true;
        }
        if (blockRectContains(r, px, py, true)) {
            if (r.subtract) ++insSubtract; else insNormal = true;
        }
    }
    // even-odd：完整矩形与内缩矩形都必须"有普通块 XOR 奇数个减法块"
    return (origNormal != (origSubtract & 1)) && (insNormal != (insSubtract & 1));
}

void updateBlockTouchInput(float deltaTime) {
    const bool playing = chartState.chartLoaded && !Autoplay &&
                         pauseState == PAUSE_NONE;

    for (TouchSlot& t : s_touches) {
        if (!t.active) t.blockInfected = false;
        if (!playing) {
            t.blockInfected = false;
        } else if (t.active && t.insidePlayfield && !t.blockInfected) {
            if (isTouchBlockedByBlockAreas(t.worldX, t.worldY)) {
                t.blockInfected = true;
            }
        }
        t.blockActive = playing && t.active && t.blockInfected;

        // 只在触点位于演奏区内时更新亮光位置。移出演奏区后 worldX/Y 会被
        // updateSlotGeometry 清零（恰好是演奏区中心），若照常写入会让 hover
        // 亮光突然闪到画面中间；此时保留最后一次有效位置，等渐隐即可。
        if (t.blockActive && t.insidePlayfield) {
            t.lastBlockX = t.worldX;
            t.lastBlockY = t.worldY;
        }

        const float target = t.blockActive ? 1.0f : 0.0f;
        if (deltaTime > 0.0f) {
            const float step = deltaTime / BLOCK_TOUCH_FADE_SEC;
            if (t.blockTouchScale < target)
                t.blockTouchScale = std::min(target, t.blockTouchScale + step);
            else if (t.blockTouchScale > target)
                t.blockTouchScale = std::max(target, t.blockTouchScale - step);
        }
    }

    s_blockTouchPoints.clear();
    for (const TouchSlot& t : s_touches) {
        if (t.blockTouchScale > 0.0f) {
            BlockTouchPoint p;
            p.x = t.lastBlockX;
            p.y = t.lastBlockY;
            p.scale = t.blockTouchScale;
            s_blockTouchPoints.push_back(p);
        }
    }
}

const std::vector<BlockTouchPoint>& getBlockTouchPoints() {
    return s_blockTouchPoints;
}

bool hasActiveBlockedTouch() {
    for (const TouchSlot& t : s_touches) {
        if (t.blockActive) return true;
    }
    return false;
}

void getNoteHitPosition(const Note& note, float hitTime,
						float& outX, float& outY, float* outRotationDeg);
void updateHoldHitFx(Note& note, float deltaTime, float beatToSec);

// 晚按补偿：只对晚按一侧放宽，早按保持对称；默认 0 与 judge.rs 一致。
static float manualJudgeDistance(float offset) {
	if (offset > 0.0f) return std::max(offset - MANUAL_LATE_LENIENCY_SEC, 0.0f);
	return -offset;
}

static JudgeType manualJudgeForDistance(float d) {
	if (d <= MANUAL_PERFECT_PLUS_WINDOW_SEC) return JUDGE_PERFECT_PLUS;
	if (d <= MANUAL_PERFECT_WINDOW_SEC) return JUDGE_PERFECT;
	if (d <= MANUAL_GOOD_WINDOW_SEC) return JUDGE_GOOD;
	if (d <= MANUAL_BAD_WINDOW_SEC) return JUDGE_BAD;
	return JUDGE_MISS;
}

static JudgeType manualJudgeForOffset(float offset) {
	return manualJudgeForDistance(manualJudgeDistance(offset));
}

static JudgeType manualHoldJudgeForOffset(float offset) {
	const JudgeType type = manualJudgeForOffset(offset);
	return (type == JUDGE_BAD) ? JUDGE_MISS : type;
}

// 所有判定都走统一入口：计数 / 连击 / 分数 / 偏差统计 / 血条。
// recordOffset 只在有真实击打计时的音符上为 true。
static void awardManualJudge(JudgeType type, float offset = 0.0f, bool recordOffset = false) {
	commitJudge(type, offset, recordOffset);
}

void addManualJudge(JudgeType type) {
	awardManualJudge(type);
}

static void createManualHitEffect(Note& note, float hitTime) {
	float hitX, hitY, rotationDeg;
	getNoteHitPosition(note, hitTime, hitX, hitY, &rotationDeg);
	createHitEffect(hitX, hitY, note.fxR, note.fxG, note.fxB, hitTime,
					rotationDeg * (float)(M_PI / 180.0));
}

static void createHitEffectAt(Note& note, float hitTime, float r, float g, float b) {
	float hitX, hitY, rotationDeg;
	getNoteHitPosition(note, hitTime, hitX, hitY, &rotationDeg);
	createHitEffect(hitX, hitY, r, g, b, hitTime,
					rotationDeg * (float)(M_PI / 180.0));
}

// 被噪域挡住的触点等于从输入列表移除：这根手指所有音符都够不着，
// 但不影响其它手指。
static float manualNoteDistance(const Note& note, const TouchSlot& t) {
	if (t.blockActive) return 1e30f;
	if (!t.insidePlayfield ||
		note.judgeLineIdx < 0 || note.judgeLineIdx >= chartState.activeLineCount) {
		return 1e30f;
	}

	const JudgeLineRenderState& line = chartState.lineStates[note.judgeLineIdx];
	const float worldHalfWidth = (orthoRight - orthoLeft) * 0.5f;
	if (worldHalfWidth <= 0.0f) return 1e30f;

	const float deltaX = t.worldX - line.waveOffsetX;
	const float deltaY = t.worldY - line.waveOffsetY;
	const float cursorLocalX =
		(deltaX * line.lineDirX + deltaY * line.lineDirY) / worldHalfWidth;
	const float noteLocalX = note.activationPosX / RPE_PIXEL_SCALE;
	const float judgeArea = note.judgeArea > 0.0f ? note.judgeArea : 1.0f;
	return fabsf(cursorLocalX - noteLocalX) / judgeArea;
}

// hold / drag 只要任意一根"有效"手指在音符附近就算按着。
// 黑条外的触点 worldX/Y 会被清零（恰好映射到演奏区中心），噪域感染的手指也不该
// 继续按住音符，两者都必须排除，否则手机上误触 / 噪域屏蔽会莫名续上 hold。
static bool anyTouchNear(const Note& note) {
	for (const TouchSlot& t : s_touches) {
		if (!t.active || !t.insidePlayfield || t.blockActive) continue;
		if (manualNoteDistance(note, t) <= MANUAL_X_DIFF_MAX) return true;
	}
	return false;
}

static void startManualHold(Note& note, float offset) {
	note.headJudged = true;
	note.headOffset = offset;
	const JudgeType head = manualJudgeForOffset(offset);
	note.headPerfect = (head == JUDGE_PERFECT || head == JUDGE_PERFECT_PLUS);
	note.holdHeadJudge = manualHoldJudgeForOffset(offset);
	note.judgeResult = note.holdHeadJudge;
	note.holdStarted = true;
	note.holdReleased = false;
	note.manualHoldUpTime = 0.0f;
	note.manualPreJudged = false;
	note.holdFinished = false;
	note.holdTimer = 0.0f;
	note.holdFxTimer = 0.0f;
	note.holdPulseCount = 0;
	note.dist = 0.0f;
	if (!note.hitSoundHandled) playHitSound(NOTE_TYPE_HOLD);
	if (note.holdHeadJudge == JUDGE_GOOD) {
		createHitEffectAt(note, (float)chartState.chartCurrentTime,
						  GOOD_FX_RGB[0], GOOD_FX_RGB[1], GOOD_FX_RGB[2]);
	} else {
		createManualHitEffect(note, (float)chartState.chartCurrentTime);
	}
}

static void finishManualHold(Note& note, bool releasedTooEarly) {
	const JudgeType result = releasedTooEarly ? JUDGE_MISS : note.holdHeadJudge;
	note.judgeResult = result;
	note.holdReleased = true;
	note.holdFinished = true;
	awardManualJudge(result, note.headOffset, result != JUDGE_MISS);
	if (result == JUDGE_MISS) {
		note.holdMissGhost = true;
		note.judgedVisual = false;
		note.positionFrozen = false;
	}
}

static void judgeManualTapOrDrag(Note& note, float hitTime) {
	const float offset = hitTime - note.chartTime;
	const JudgeType type = manualJudgeForOffset(offset);
	note.headJudged = true;
	note.judgeResult = type;
	awardManualJudge(type, offset, type != JUDGE_MISS);

	if (type == JUDGE_MISS) {
		note.judgedVisual = true;
		note.judgeFadeTimer = 0.0f;
		note.judgeFadeDuration = JUDGE_FADE_DURATION_SEC;
		note.positionFrozen = false;
	} else if (type == JUDGE_BAD) {
		note.judgedVisual = true;
		note.judgeFadeTimer = 0.0f;
		note.judgeFadeDuration = JUDGE_FADE_DURATION_SEC;
		note.positionFrozen = true;
		note.frozenDist = note.dist;
	} else {
		note.active = false;
		if (!note.hitSoundHandled) playHitSound(note.type);
		if (type == JUDGE_GOOD) {
			createHitEffectAt(note, hitTime, GOOD_FX_RGB[0], GOOD_FX_RGB[1], GOOD_FX_RGB[2]);
		} else {
			createManualHitEffect(note, hitTime);
		}
	}
}

// ============================================================
// 指针事件入口
// ============================================================

static void updateSlotGeometry(TouchSlot& t, float screenX, float screenYFromTop) {
	t.screenX = screenX;
	t.screenYFromTop = screenYFromTop;
	t.normX = windowWidth > 0
		? screenX / (float)windowWidth * 2.0f - 1.0f : 0.0f;
	t.normY = windowHeight > 0
		? screenYFromTop / (float)windowHeight * 2.0f - 1.0f : 0.0f;

	const float screenY = (float)windowHeight - screenYFromTop;
	const float playfieldX = screenX - (float)playfieldViewportX;
	t.insidePlayfield =
		playfieldX >= 0.0f && playfieldX <= (float)playfieldViewportW &&
		screenY >= 0.0f && screenY <= (float)windowHeight;
	if (!t.insidePlayfield || playfieldViewportW <= 0 || windowHeight <= 0) {
		t.worldX = t.worldY = 0.0f;
		return;
	}
	const float xRatio = playfieldX / (float)playfieldViewportW;
	const float yRatio = screenY / (float)windowHeight;
	t.worldX = orthoLeft + xRatio * (orthoRight - orthoLeft);
	t.worldY = orthoBottom + yRatio * (orthoTop - orthoBottom);
}

// 归一化坐标下的速度检测：只有当前手指在移动时才更新它的 flick 状态
static void updateSlotFlick(TouchSlot& t, float oldNormX, float oldNormY) {
	if (!chartState.chartLoaded || Autoplay || pauseState != PAUSE_NONE) return;
	const double now = glfwGetTime();
	const double deltaTime = now - t.flickLastTime;
	const float deltaX = t.normX - oldNormX;
	const float deltaY = t.normY - oldNormY;
	const float distanceSquared = deltaX * deltaX + deltaY * deltaY;
	t.flickLastTime = now;

	if (deltaTime <= 0.0 || !std::isfinite(deltaTime)) return;
	if (distanceSquared <= FLT_EPSILON * FLT_EPSILON) {
		t.flickStopped = true;
	} else {
		const float distance = sqrtf(distanceSquared);
		if (t.flickHasLastDelta) {
			const float speed =
				(deltaX * t.flickLastDeltaX + deltaY * t.flickLastDeltaY) /
				(float)deltaTime;
			if (speed < MANUAL_FLICK_THRESHOLD) t.flickStopped = true;
			if (t.flickStopped && !t.flicked) {
				t.flicked = distance / (float)deltaTime >=
					MANUAL_FLICK_THRESHOLD * 2.0f;
			}
		}
		t.flickLastDeltaX = deltaX / distance;
		t.flickLastDeltaY = deltaY / distance;
		t.flickHasLastDelta = true;
	}
}

static void judgeTapOrHoldForSlot(const TouchSlot& t) {
	if (!chartState.chartLoaded || Autoplay) return;
	if (pauseState != PAUSE_NONE) return;
	// 黑条外（屏幕边缘 / 挖孔屏手势区）不参与判定
	if (!t.insidePlayfield || t.blockActive) return;

	const float now = (float)chartState.chartCurrentTime;
	int bestNoteIndex = -1;
	float bestKey = 1e30f;
	float bestOffset = 0.0f;
	for (int i = 0; i < chartState.noteCount; ++i) {
		Note& note = notes[i];
		if (note.headJudged ||
			(note.type != NOTE_TYPE_TAP && note.type != NOTE_TYPE_HOLD)) continue;
		const float rawOffset = now - note.chartTime;
		const float d = manualJudgeDistance(rawOffset);
		const float distance = manualNoteDistance(note, t);
		if (distance > MANUAL_X_DIFF_MAX) continue;
		const float timeLimit = note.type == NOTE_TYPE_HOLD
			? MANUAL_GOOD_WINDOW_SEC
			: MANUAL_BAD_WINDOW_SEC - MANUAL_PERFECT_WINDOW_SEC *
				std::max(distance - 0.9f, 0.0f);
		if (d > timeLimit) continue;

		const float key = d +
			std::max(distance / MANUAL_NOTE_WIDTH_RATIO_BASE - 1.0f, 0.0f) *
				MANUAL_DISTANCE_FACTOR;
		if (key < bestKey) {
			bestKey = key;
			bestNoteIndex = i;
			bestOffset = rawOffset;
		}
	}

	// 点击保护：默认关闭，与 config.rs 的 drag_protect / flick_protect 一致。
	// 一次点击若落在更早（>=10ms）的 Drag/Flick 上，就消耗掉这次点击保护它：
	// Drag 直接预判定；Flick 只是消耗点击，仍需真正的滑动才命中。
	if (MANUAL_DRAG_PROTECT || MANUAL_FLICK_PROTECT) {
		int protectIndex = -1;
		float protectAbs = 0.0f;
		for (int i = 0; i < chartState.noteCount; ++i) {
			const Note& note = notes[i];
			if (note.headJudged || note.manualPreJudged) continue;
			const bool drag = note.type == NOTE_TYPE_DRAG;
			const bool flick = note.type == NOTE_TYPE_FLICK;
			if (!(drag || flick)) continue;
			if (drag && !MANUAL_DRAG_PROTECT) continue;
			if (flick && !MANUAL_FLICK_PROTECT) continue;
			const float rawOffset = now - note.chartTime;
			if (rawOffset >= 0.0f) continue;   // 只拦截 early 键
			const float absOffset = -rawOffset;
			if (manualJudgeDistance(rawOffset) > MANUAL_GOOD_WINDOW_SEC) continue;
			if (manualNoteDistance(note, t) > MANUAL_X_DIFF_MAX) continue;
			if (bestNoteIndex >= 0) {
				if (bestOffset >= 0.0f) continue;
				if (-bestOffset - absOffset + 1e-6f < MANUAL_CLICK_PROTECTION_GAP_SEC) continue;
			}
			if (protectIndex < 0 || absOffset > protectAbs) {
				protectIndex = i;
				protectAbs = absOffset;
			}
		}
		if (protectIndex >= 0) {
			if (notes[protectIndex].type == NOTE_TYPE_DRAG) notes[protectIndex].manualPreJudged = true;
			return;
		}
	}

	if (bestNoteIndex >= 0) {
		Note& note = notes[bestNoteIndex];
		if (note.type == NOTE_TYPE_HOLD) startManualHold(note, bestOffset);
		else judgeManualTapOrDrag(note, now);
	}
}

void setManualPointerDown(int pointerId, float screenX, float screenYFromTop) {
	TouchSlot* t = acquireSlot(pointerId);
	if (!t) return;
	// 不在按下回调里写日志：手机上多指连打时高频 I/O 本身就会造成掉帧。
	// 需要排查输入时定义 PHI_DEBUG_TOUCH 再编译。
#ifdef PHI_DEBUG_TOUCH
	std::cerr << "[Touch] down id=" << pointerId
	          << " at " << (int)screenX << "," << (int)screenYFromTop << std::endl;
#endif
	t->active = true;

	// 新手势：清掉上一根手指的 flick / 噪域状态
	t->flicked = false;
	t->flickHasLastDelta = false;
	t->flickStopped = true;
	t->flickLastTime = glfwGetTime();
	t->blockInfected = false;
	t->blockActive = false;
	t->blockTouchScale = 0.0f;

	updateSlotGeometry(*t, screenX, screenYFromTop);

	// 按下当帧就要判定是否落在 Active 噪域里（输入回调不走固定步循环）。
	// deltaTime=0 只刷新几何状态，不改变 hover 的 0.1s 出现动画。
	updateBlockTouchInput(0.0f);
	judgeTapOrHoldForSlot(*t);
}

void setManualPointerMove(int pointerId, float screenX, float screenYFromTop) {
	TouchSlot* t = findSlot(pointerId);
	if (!t || !t->active) return;
	const float oldNormX = t->normX, oldNormY = t->normY;
	updateSlotGeometry(*t, screenX, screenYFromTop);
	updateSlotFlick(*t, oldNormX, oldNormY);
}

void setManualPointerUp(int pointerId) {
	TouchSlot* t = findSlot(pointerId);
	if (!t) return;
	t->active = false;
	t->id = -1;
	t->blockActive = false;
	t->blockInfected = false;
	t->flicked = false;
	t->flickHasLastDelta = false;
	t->insidePlayfield = false;
	// blockTouchScale 保留 → hover 特效渐隐，位置停在最后被挡的地方
}

void resetManualJudgmentState() {
	for (TouchSlot& t : s_touches) t = TouchSlot();
	s_blockTouchPoints.clear();
	pfResetPointers();
}

// ---- 旧的单光标接口：保留给 UI 与桌面兼容，不再驱动判定 ----

void setManualCursorPosition(float screenX, float screenYFromTop) {
	s_hoverX = screenX;
	s_hoverY = screenYFromTop;
}

void setManualInputDown(bool down) {
	if (down) setManualPointerDown(PHI_POINTER_ID_LEFT, s_hoverX, s_hoverY);
	else      setManualPointerUp(PHI_POINTER_ID_LEFT);
}

void updateManualJudgments(float deltaTime) {
	if (!chartState.chartLoaded || Autoplay) return;

	const RPETime curTime = chartState.currentChart.secondsToTime(chartState.chartCurrentTime);
	const float beatToSec = 60.0f / chartState.currentChart.getBPM(curTime);
	const float now = (float)chartState.chartCurrentTime;

	// flick：每根手指独立判定，命中后只清掉那根手指的 flick 标记
	for (TouchSlot& t : s_touches) {
		if (!t.active || !t.flicked || !t.insidePlayfield || t.blockActive) continue;
		int bestFlickIndex = -1;
		float bestFlickKey = 1e30f;
		for (int i = 0; i < chartState.noteCount; ++i) {
			const Note& note = notes[i];
			if (note.type != NOTE_TYPE_FLICK || note.headJudged || note.manualPreJudged) continue;
			const float d = manualJudgeDistance(now - note.chartTime);
			if (d > MANUAL_GOOD_WINDOW_SEC) continue;

			const float distance = manualNoteDistance(note, t);
			if (distance > MANUAL_X_DIFF_MAX) continue;
			const float key = d + MANUAL_GOOD_WINDOW_SEC +
				std::max(distance / MANUAL_NOTE_WIDTH_RATIO_BASE - 1.0f, 0.0f) *
					MANUAL_DISTANCE_FACTOR;
			if (key < bestFlickKey) {
				bestFlickKey = key;
				bestFlickIndex = i;
			}
		}
		if (bestFlickIndex >= 0) {
			notes[bestFlickIndex].manualPreJudged = true;
			t.flicked = false;
		}
	}

	for (int i = 0; i < chartState.noteCount; ++i) {
		Note& note = notes[i];
		if (note.headJudged) {
			if (note.judgedVisual) {
				note.judgeFadeTimer += deltaTime;
				if (note.judgeFadeTimer >= note.judgeFadeDuration) {
					note.judgedVisual = false;
					note.holdMissGhost = false;
					note.positionFrozen = false;
					note.active = false;
					continue;
				}
			}
			if (note.type == NOTE_TYPE_HOLD && note.holdStarted && !note.holdFinished) {
				note.holdTimer += deltaTime;
				updateHoldHitFx(note, deltaTime, beatToSec);
				const float holdEndTime = note.chartTime + note.holdDuration;
				const bool onNote = anyTouchNear(note);
				if (onNote) {
					note.holdReleased = false;
				} else if (!note.holdReleased) {
					note.holdReleased = true;
					note.manualHoldUpTime = now;
				}
				const bool inTailGrace = now >= holdEndTime - HOLD_TAIL_GRACE;
				if (note.holdReleased &&
					now - note.manualHoldUpTime >= HOLD_TAIL_GRACE) {
					finishManualHold(note, true);
				}
				else if (inTailGrace) finishManualHold(note, false);
			}
			continue;
		}

		if (note.type == NOTE_TYPE_DRAG && !note.manualPreJudged && anyTouchNear(note) &&
			now >= note.chartTime - MANUAL_BAD_WINDOW_SEC &&
			now <= note.chartTime + MANUAL_BAD_WINDOW_SEC) {
			// 取离得最近的那根手指算时间窗，避免远处手指把容差放宽
			float bestDistance = 1e30f;
			for (const TouchSlot& t : s_touches) {
				if (t.active && t.insidePlayfield && !t.blockActive)
					bestDistance = std::min(bestDistance, manualNoteDistance(note, t));
			}
			const float timeLimit = MANUAL_BAD_WINDOW_SEC - MANUAL_PERFECT_WINDOW_SEC *
				std::max(bestDistance - 0.9f, 0.0f);
			if (manualJudgeDistance(now - note.chartTime) <= timeLimit) {
				note.manualPreJudged = true;
			}
		}

		if ((note.type == NOTE_TYPE_DRAG || note.type == NOTE_TYPE_FLICK) &&
			note.manualPreJudged && now >= note.chartTime) {
			note.headJudged = true;
			note.active = false;
			// 拖拽/滑动的偏移是补齐出来的合成值，按 judge.rs 不进偏差统计。
			awardManualJudge(JUDGE_PERFECT);
			if (!note.hitSoundHandled) playHitSound(note.type);
			createManualHitEffect(note, note.chartTime);
			continue;
		}

		if (now > note.chartTime + MANUAL_BAD_WINDOW_SEC + MANUAL_LATE_LENIENCY_SEC) {
			note.headJudged = true;
			note.judgeResult = JUDGE_MISS;
			if (note.type == NOTE_TYPE_HOLD) {
				note.holdFinished = true;
				note.holdStarted = true;
				note.holdMissGhost = true;
				note.judgedVisual = false;
			} else {
				note.judgedVisual = true;
				note.judgeFadeTimer = 0.0f;
				note.judgeFadeDuration = JUDGE_FADE_DURATION_SEC;
			}
			note.positionFrozen = false;
			awardManualJudge(JUDGE_MISS);
		}
	}
}
