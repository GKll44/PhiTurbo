#include "config.h"
#include "game.h"
#include "render.h"
#include "resource_pack.h"
#include "player_data.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

// 桌面有完整 GLFW 键盘回调；移动端 glfw_compat.h 只提供鼠标/按键子集，
// 这里给出缺省常量，保证三端都能编译（移动端不接文本输入）。
#ifndef GLFW_KEY_BACKSPACE
#define GLFW_KEY_BACKSPACE 259
#endif
#ifndef GLFW_KEY_KP_ENTER
#define GLFW_KEY_KP_ENTER 335
#endif
#ifndef GLFW_REPEAT
#define GLFW_REPEAT 2
#endif

// 跨平台：绘制只用 glfwGetCurrentContext / glfwGetCursorPos /
// glfwGetMouseButton / glfwGetTime 加 GL 立即模式兼容层；
// 文本输入由桌面端的 char/key 回调转发进来（移动端不接键盘）。

// ============================================================
// 开始界面音量滑动条：长矩形轨道 + 正方形滑块
// ============================================================

enum StartSlider { SLIDER_MUSIC, SLIDER_SFX, SLIDER_COUNT };

struct SliderGeom {
	float trackX;
	float trackW;
	float trackH;
	float knob;
	float centerY;
};

static SliderGeom s_sliders[SLIDER_COUNT];

// 与按钮同宽同列，排在按钮组下方（y 轴向上）
static void layoutStartSliders() {
	float btnW = START_BTN_W_PX * uiScale;
	float btnH = START_BTN_H_PX * uiScale;
	float gap  = START_BTN_GAP_PX * uiScale;
	float folderBtnY = (windowHeight - (btnH * 2.0f + gap)) * 0.5f;

	for (int i = 0; i < SLIDER_COUNT; ++i) {
		SliderGeom& s = s_sliders[i];
		s.trackX  = (windowWidth - btnW) * 0.5f;
		s.trackW  = btnW;
		s.trackH  = START_SLIDER_TRACK_H_PX * uiScale;
		s.knob    = START_SLIDER_KNOB_PX * uiScale;
		s.centerY = folderBtnY - START_SLIDER_TOP_GAP_PX * uiScale
							 - (float)i * START_SLIDER_ROW_GAP_PX * uiScale;
	}
}

static float sliderValue(int index) {
	return index == SLIDER_MUSIC ? musicVolume : sfxVolume;
}

// 整条轨道线性映射 0..1
static void setSliderValue(int index, float mx) {
	const SliderGeom& s = s_sliders[index];
	float v = (mx - s.trackX) / s.trackW;
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;

	if (index == SLIDER_MUSIC) {
		musicVolume = v;
		applyMusicVolume();
	} else {
		sfxVolume = v;
	}
}

static int s_draggedSlider = -1;

bool startScreenSliderPress(double mx, double my) {
	layoutStartSliders();

	for (int i = 0; i < SLIDER_COUNT; ++i) {
		const SliderGeom& s = s_sliders[i];
		if (mx < s.trackX || mx > s.trackX + s.trackW) continue;
		if (my < s.centerY - s.knob * 0.5f || my > s.centerY + s.knob * 0.5f) continue;

		setSliderValue(i, (float)mx);
		s_draggedSlider = i;
		playerDataSave();          // 点击定位也存一次
		return true;
	}
	return false;
}

// 左键按住期间滑块跟随光标
static void updateSliderDrag() {
	if (s_draggedSlider < 0) return;

	GLFWwindow* window = glfwGetCurrentContext();
	if (window == NULL ||
		glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) != GLFW_PRESS) {
		playerDataSave();          // 松手时保存最终值
		s_draggedSlider = -1;
		return;
	}

	double mx, my;
	glfwGetCursorPos(window, &mx, &my);
	(void)my;

	setSliderValue(s_draggedSlider, (float)mx);
}

// ============================================================
// 开始界面勾选框：方框 + 标签
// ============================================================

// 用当前颜色画实心矩形（y 轴向上）
static void drawRect(float x, float y, float w, float h) {
	glBegin(GL_QUADS);
		glVertex2f(x,     y);
		glVertex2f(x + w, y);
		glVertex2f(x + w, y + h);
		glVertex2f(x,     y + h);
	glEnd();
}

enum StartCheck { CHECK_AP_FC, CHECK_DOUBLE_HINT, CHECK_AUTOPLAY, CHECK_COUNT };

struct CheckGeom {
	float boxX;
	float box;
	float centerY;
	float labelX;
};

static CheckGeom s_checks[CHECK_COUNT];
static const char* s_checkLabels[CHECK_COUNT] = { "AP/FC hint", "Multi hint", "Autoplay" };

static bool& checkValue(int index) {
	if (index == CHECK_AP_FC) return apFcIndicator;
	if (index == CHECK_DOUBLE_HINT) return doubleHint;
	return Autoplay;
}

// 与滑动条同列，接在最后一行滑动条下方（y 轴向上）
static void layoutStartChecks() {
	float btnW = START_BTN_W_PX * uiScale;
	float btnH = START_BTN_H_PX * uiScale;
	float gap  = START_BTN_GAP_PX * uiScale;
	float folderBtnY = (windowHeight - (btnH * 2.0f + gap)) * 0.5f;
	float lastSliderY = folderBtnY - START_SLIDER_TOP_GAP_PX * uiScale
								  - (float)(SLIDER_COUNT - 1) * START_SLIDER_ROW_GAP_PX * uiScale;

	for (int i = 0; i < CHECK_COUNT; ++i) {
		CheckGeom& c = s_checks[i];
		c.box     = START_SLIDER_KNOB_PX * uiScale;
		c.boxX    = (windowWidth - btnW) * 0.5f;
		c.centerY = lastSliderY - START_CHECK_TOP_GAP_PX * uiScale
							  - (float)i * START_CHECK_ROW_GAP_PX * uiScale;
		c.labelX  = c.boxX + c.box + START_CHECK_LABEL_GAP_PX * uiScale;
	}
}

// 命中方框或标签整行则切换，返回 true = 该次点击已消费
bool startScreenCheckPress(double mx, double my) {
	layoutStartChecks();
	float labelSize = START_SLIDER_LABEL_PX * uiScale;

	for (int i = 0; i < CHECK_COUNT; ++i) {
		const CheckGeom& c = s_checks[i];
		if (my < c.centerY - c.box * 0.5f || my > c.centerY + c.box * 0.5f) continue;
		if (mx < c.boxX || mx > c.labelX + getTextWidth(s_checkLabels[i], labelSize)) continue;

		checkValue(i) = !checkValue(i);
		playerDataSave();
		return true;
	}
	return false;
}

// 未勾选 = 白色空心框，勾选 = 白框内实心
static void drawCheck(int index) {
	const CheckGeom& c = s_checks[index];
	float top = c.centerY - c.box * 0.5f;
	float border = 2.0f * uiScale;
	float inner = c.box - border * 2.0f;

	glColor3f(1.0f, 1.0f, 1.0f);
	drawRect(c.boxX, top, c.box, c.box);

	if (!checkValue(index)) {
		glColor3f(0.35f, 0.35f, 0.35f);
		drawRect(c.boxX + border, top + border, inner, inner);
		glColor3f(1.0f, 1.0f, 1.0f);
	}

	renderText(s_checkLabels[index], c.labelX, c.centerY,
			   START_SLIDER_LABEL_PX * uiScale);
}

// ============================================================
// 开始界面资源包按钮（右上角）
// ============================================================

struct ResPackButtonGeom {
	float x, y, w, h;
	float fontSize;
};

static ResPackButtonGeom getResPackButtonGeom() {
	ResPackButtonGeom g;
	g.fontSize = START_SLIDER_LABEL_PX * uiScale;
	const float padX = 16.0f * uiScale;
	const float padY = 9.0f * uiScale;
	g.w = getTextWidth("ResPack", g.fontSize) + padX * 2.0f;
	g.h = g.fontSize + padY * 2.0f;
	g.x = (float)windowWidth - g.w - 18.0f * uiScale;
	g.y = (float)windowHeight - g.h - 18.0f * uiScale;
	return g;
}

bool startScreenResourcePackPress(double mx, double my) {
	const ResPackButtonGeom g = getResPackButtonGeom();
	return mx >= g.x && mx <= g.x + g.w && my >= g.y && my <= g.y + g.h;
}

static void drawResPackButton() {
	const ResPackButtonGeom g = getResPackButtonGeom();

	glColor3f(0.22f, 0.22f, 0.22f);
	drawRect(g.x, g.y, g.w, g.h);

	glColor3f(1.0f, 1.0f, 1.0f);
	renderText("ResPack",
			   g.x + (g.w - getTextWidth("ResPack", g.fontSize)) * 0.5f,
			   g.y + g.h * 0.5f, g.fontSize);

	// 按钮左侧显示当前资源包名（支持中文）
	const float nameSize = g.fontSize * 0.85f;
	primeUTF8TextAtlas(nameSize, g_resourcePack.name.c_str());
	const float nameW = getUTF8TextWidth(g_resourcePack.name.c_str(), nameSize);
	glColor3f(0.8f, 0.8f, 0.8f);
	renderUTF8Text(g_resourcePack.name.c_str(),
				   g.x - 14.0f * uiScale - nameW,
				   g.y + g.h * 0.5f, nameSize);
	glColor3f(1.0f, 1.0f, 1.0f);
}

// ============================================================
// 开始界面玩家信息条（与 result_screen.cpp 的 Phigros 玩家卡同款排版）
//   靠右上角：一条黑色斜切平行四边形主条，从左到右是
//   「白色名字（右对齐）→ 斜切头像（+ 编辑图标）」，
//   右端上半叠课题模式段位贴图 + 等级，下半叠白色斜切 RKS 条 + 数字。
//   所有块同向斜切（顶边右移 h × 0.25，与结算界面 SLOPE 一致）。
//   头像用 cover + 平行四边形裁剪（内容不变形，不是斜向拉伸）；
//   段位贴图 / RKS 条按原始宽高比绘制（不横向拉伸）；
//   名字面板按字长自动伸缩，字号固定不缩放。
//   名字 / 等级 / RKS 都是"隐形输入框"：平时只有文字没有框，
//   点击后才显示细框与光标进入编辑。
// ============================================================

enum PlayerField { FIELD_NONE = -1, FIELD_NAME = 0, FIELD_CLASS, FIELD_RKS };

struct PlayerLayout {
	float x, y, w, h;              // 整条卡片外接矩形（左边缘随名字伸缩）
	float slope, off;              // 斜切比例（0.25）/ 主条偏移 = h*slope
	float barX, barW;             // 黑色主条（斜切平行四边形）
	float nameX, nameY, nameW, nameH; // 名字面板（宽度随字长）
	float nameRight, nameFs;      // 文字右端（贴头像左缘）/ 固定字号
	float avX, avY, avW, avH, avOff; // 头像斜切平行四边形
	float tagX, tagY, tagW, tagH; // 头像右上角编辑图标
	float lvX, lvY, lvW, lvH;    // 课题模式段位贴图（右端上半）
	float numX, numY, numW, numH; // 等级数字隐形输入框
	float rksX, rksY, rksW, rksH, rksOff; // 白色 RKS 条（右端下半，斜切）
};

static int         s_editField = FIELD_NONE;
static std::string s_editBuf;

// 两张贴图：课题模式段位底图沿用结算界面的 assets/UI/challenge.png，
// 编辑图标是 assets/UI/avatar_edit.png。都只在第一次绘制时懒加载。
static GLuint s_texChallenge = 0;
static int    s_texChallengeW = 0, s_texChallengeH = 0;
static GLuint s_texAvatarEdit = 0;
static GLuint s_texDefaultAvatar = 0;       // 未选头像时沿用结算界面的 player.png
static int    s_texDefaultAvatarW = 0, s_texDefaultAvatarH = 0;
static GLuint s_texStartButton = 0;         // 预览页右下角 Start 贴图（assets/StartButton.png）

static float playerScale() {
	return uiScale > 0.0f ? uiScale : 1.0f;
}

// 玩家信息条整体缩小：所有元件尺寸乘该系数，顶缘 / 右缘仍按基础缩放锚定
static float playerPanelScale() {
	return playerScale() * PLAYER_PANEL_SCALE;
}

// 图集按整数字号缓存，先取整避免小数撞 key
static float playerPx(float size) {
	float v = floorf(size + 0.5f);
	return v < 6.0f ? 6.0f : v;
}

static bool s_texturesTried = false;

static void playerLoadTextures() {
	if (s_texturesTried) return;   // 缺图时也别每帧重试刷日志
	s_texturesTried = true;
	if (s_texChallenge == 0)
		s_texChallenge = loadTexture("assets/UI/challenge.png",
									 &s_texChallengeW, &s_texChallengeH);
	if (s_texAvatarEdit == 0)
		s_texAvatarEdit = loadTexture("assets/UI/avatar_edit.png");
	if (s_texDefaultAvatar == 0)
		s_texDefaultAvatar = loadTexture("assets/player.png",
										 &s_texDefaultAvatarW, &s_texDefaultAvatarH);
	if (s_texStartButton == 0)
		s_texStartButton = loadTexture("assets/StartButton.png");
}

static PlayerLayout playerLayout() {
	const float s = playerPanelScale();
	const float W = (float)windowWidth;
	const float H = (float)windowHeight;
	PlayerLayout L;

	// 斜切比例与结算界面 result_screen.cpp 的 SLOPE = 0.25 一致
	L.slope = 0.25f;
	L.h = PLAYER_PANEL_H_PX * s;
	L.off = L.h * L.slope;
	// 顶缘锚定不变（避开 ResPack、贴住预览叠加带下沿），只把整条往内缩
	L.y = H - PLAYER_PANEL_TOP_GAP_PX * playerScale() - L.h;

	// 段位贴图尺寸由 drawPlayerPanel() 里的 playerLoadTextures() 先备好；
	// 布局函数本身不做任何 GL 操作（避免污染渲染状态）。
	const float right = W - 18.0f * playerScale();      // 右边缘固定
	const float fixedX = right - PLAYER_FIXED_W_PX * s; // 右段（头像+段位+RKS）固定
	const float minLeft = 12.0f * s;

	// 名字：字号固定，按实际字长决定名字面板宽度（不缩放文字）
	const std::string nameRaw = (s_editField == FIELD_NAME) ? s_editBuf : playerName;
	L.nameFs = playerPx(PLAYER_NAME_FONT_PX * s);
	float nameTextW = getUTF8TextWidth(nameRaw.c_str(), L.nameFs);
	const float maxNameW = fixedX - minLeft - 24.0f * s;
	if (nameTextW > maxNameW) nameTextW = maxNameW;
	if (nameTextW < 0.0f) nameTextW = 0.0f;

	L.nameRight = fixedX - 8.0f * s;        // 文字右端贴头像左缘
	L.nameW = nameTextW + 16.0f * s;        // 名字面板 = 字长 + 内边距
	L.nameX = L.nameRight - L.nameW;
	L.nameY = L.y + L.h * 0.14f;
	L.nameH = L.h * 0.72f;

	// 黑色主条：左端随名字伸缩，右端固定
	L.x = L.nameX - 16.0f * s;
	if (L.x < minLeft) L.x = minLeft;
	L.w = right - L.x;
	L.barX = L.x;
	L.barW = L.w;

	// 头像：位置固定，几何做斜切裁剪（内容不变形，不是斜向拉伸）
	L.avX = fixedX;
	L.avW = PLAYER_AVATAR_W_PX * s;
	L.avH = L.h + 6.0f * s;
	L.avY = L.y - 3.0f * s;
	L.avOff = L.avH * L.slope;
	L.tagW = 24.0f * s;
	L.tagH = 24.0f * s;
	L.tagX = L.avX + L.avW + L.avOff - L.tagW - 4.0f * s;
	L.tagY = L.avY + L.avH - L.tagH - 6.0f * s;

	// 课题模式段位：按 challenge.png 原始宽高比绘制，不横向拉伸
	L.lvH = L.h * 0.48f;
	const float challengeAspect = (s_texChallengeW > 0 && s_texChallengeH > 0)
		? (float)s_texChallengeW / (float)s_texChallengeH : 2.08f;
	L.lvW = L.lvH * challengeAspect;
	L.lvX = right - 12.0f * s - L.lvW;
	L.lvY = L.y + L.h * 0.46f;
	L.numX = L.lvX + 6.0f * s;
	L.numY = L.lvY + 4.0f * s;
	L.numW = L.lvW - 12.0f * s;
	L.numH = L.lvH - 8.0f * s;

	// RKS 白条：按结算界面 subW/subH = 0.135/0.036 的比例，不拉长
	L.rksH = L.h * 0.34f;
	L.rksW = L.rksH * (0.135f / 0.036f);
	L.rksX = right - 8.0f * s - L.rksW;
	L.rksY = L.y + L.h * 0.08f;
	L.rksOff = L.rksH * L.slope;
	return L;
}

// 任意四边形（斜切块 / 渐变）：逐顶点给色，兼容层支持 per-vertex color
static void playerQuad(float x0, float y0, float x1, float y1,
					   float x2, float y2, float x3, float y3,
					   float r0, float g0, float b0,
					   float r1, float g1, float b1, float a) {
	glDisable(GL_TEXTURE_2D);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glBegin(GL_QUADS);
		glColor4f(r0, g0, b0, a); glVertex2f(x0, y0);
		glColor4f(r1, g1, b1, a); glVertex2f(x1, y1);
		glColor4f(r1, g1, b1, a); glVertex2f(x2, y2);
		glColor4f(r0, g0, b0, a); glVertex2f(x3, y3);
	glEnd();
}

// 斜切平行四边形：底边 (x, x+w)，顶边整体右移 h*slope
static void playerPara(float x, float y, float w, float h,
					   float r, float g, float b, float a, float slope) {
	const float off = h * slope;
	playerQuad(x, y,
			   x + w, y,
			   x + w + off, y + h,
			   x + off,     y + h,
			   r, g, b, r, g, b, a);
}

// 指定颜色的 ASCII 文本（RKS 深色字用）
static void playerTextRGB(const char* text, float x, float y, float size,
						  float r, float g, float b, float a) {
	if (!text || !*text || a <= 0.003f) return;
	glColor4f(r, g, b, a);
	renderText(text, x, y, playerPx(size));
}

// 贴图矩形（斜切头像 / 段位贴图 / 编辑图标都走这里）
static void playerTexRect(GLuint tex, float x, float y, float w, float h, float a) {
	if (tex == 0 || w <= 0.0f || h <= 0.0f || a <= 0.003f) return;
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, tex);
	glColor4f(1.0f, 1.0f, 1.0f, a);
	glBegin(GL_QUADS);
		glTexCoord2f(0.0f, 0.0f); glVertex2f(x,     y);
		glTexCoord2f(1.0f, 0.0f); glVertex2f(x + w, y);
		glTexCoord2f(1.0f, 1.0f); glVertex2f(x + w, y + h);
		glTexCoord2f(0.0f, 1.0f); glVertex2f(x,     y + h);
	glEnd();
	glDisable(GL_TEXTURE_2D);
}

static bool playerHit(double mx, double my, float x, float y, float w, float h) {
	return mx >= x && mx <= x + w && my >= y && my <= y + h;
}

// 半透明实心矩形 / 描边（颜色 alpha 只用于控件淡入，开始界面恒为 1）
static void playerFill(float x, float y, float w, float h,
					   float r, float g, float b, float a) {
	if (w <= 0.0f || h <= 0.0f || a <= 0.001f) return;
	glDisable(GL_TEXTURE_2D);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glColor4f(r, g, b, a);
	drawRect(x, y, w, h);
}

static void playerFrame(float x, float y, float w, float h, float t,
						float r, float g, float b, float a) {
	playerFill(x,         y,         w, t, r, g, b, a);
	playerFill(x,         y + h - t, w, t, r, g, b, a);
	playerFill(x,         y + t,     t, h - t * 2.0f, r, g, b, a);
	playerFill(x + w - t, y + t,     t, h - t * 2.0f, r, g, b, a);
}

static void playerText(const char* text, float x, float y, float size, float a) {
	if (!text || !*text || a <= 0.003f) return;
	glColor4f(1.0f, 1.0f, 1.0f, a);
	renderText(text, x, y, playerPx(size));
}

static void playerUTF8(const char* text, float x, float y, float size, float a) {
	if (!text || !*text || a <= 0.003f) return;
	const float px = playerPx(size);
	primeUTF8TextAtlas(px, text);
	glColor4f(1.0f, 1.0f, 1.0f, a);
	renderUTF8Text(text, x, y, px);
}

static float playerUTF8Width(const char* text, float size) {
	const float px = playerPx(size);
	return getUTF8TextWidth(text, px);
}

// 输入过长时从左侧按 UTF-8 码点裁掉，保证尾部 + 光标留在框内
static std::string playerFitText(const std::string& text, float size, float maxW) {
	std::string out = text;
	while (!out.empty() && playerUTF8Width(out.c_str(), size) > maxW) {
		const unsigned char c0 = (unsigned char)out[0];
		size_t len = 1;
		if ((c0 >> 5) == 0x6) len = 2;
		else if ((c0 >> 4) == 0xE) len = 3;
		else if ((c0 >> 3) == 0x1E) len = 4;
		if (len > out.size()) len = out.size();
		out.erase(0, len);
	}
	return out;
}

// ---- 隐形输入框：编辑缓冲 ----

static void playerCommitEdit() {
	if (s_editField == FIELD_NONE) return;

	if (s_editField == FIELD_NAME) {
		playerName = s_editBuf;
		if (playerName.size() > PLAYER_NAME_MAX_BYTES)
			playerName.resize(PLAYER_NAME_MAX_BYTES);
	} else if (s_editField == FIELD_CLASS) {
		// 输入阶段已限制最多两位数字（0..99），clamp 只是兜底
		int v = atoi(s_editBuf.c_str());
		if (v < 0) v = 0;
		if (v > PLAYER_CLASS_MAX) v = PLAYER_CLASS_MAX;
		classModeLevel = v;
	} else if (s_editField == FIELD_RKS) {
		float v = (float)atof(s_editBuf.c_str());
		if (v < 0.0f) v = 0.0f;
		if (v > PLAYER_RKS_MAX) v = PLAYER_RKS_MAX;
		playerRks = v;
	}
	s_editField = FIELD_NONE;
	s_editBuf.clear();
	playerDataSave();          // 每次提交都落盘
}

static void playerBeginEdit(int field) {
	if (s_editField == field) return;
	playerCommitEdit();              // 换字段 / 点别处前先把上一处提交
	s_editField = field;
	char buf[32];
	if (field == FIELD_NAME) {
		s_editBuf = playerName;
	} else if (field == FIELD_CLASS) {
		snprintf(buf, sizeof(buf), "%d", classModeLevel);
		s_editBuf = buf;
	} else {
		snprintf(buf, sizeof(buf), "%.2f", playerRks);
		s_editBuf = buf;
	}
}

// 该字段当前应显示的字符串（编辑中显示缓冲，否则显示格式化后的值）
static std::string playerFieldText(int field) {
	if (s_editField == field) return s_editBuf;
	char buf[32];
	if (field == FIELD_NAME) return playerName;
	if (field == FIELD_CLASS) {
		snprintf(buf, sizeof(buf), "%d", classModeLevel);
		return buf;
	}
	snprintf(buf, sizeof(buf), "%.2f", playerRks);
	return buf;
}


// ---- 绘制 ----

// 编辑态反馈：轻微底色 + 细框（平时完全隐形）
static void playerEditFrame(float x, float y, float w, float h, bool dark) {
	const float s = playerPanelScale();
	if (dark) {
		playerFill(x, y, w, h, 0.10f, 0.10f, 0.12f, 0.16f);
		playerFrame(x, y, w, h, 1.5f * s, 0.10f, 0.10f, 0.12f, 0.75f);
	} else {
		playerFill(x, y, w, h, 1.0f, 1.0f, 1.0f, 0.12f);
		playerFrame(x, y, w, h, 1.5f * s, 1.0f, 1.0f, 1.0f, 0.85f);
	}
}

static void playerCaret(float x, float y, float h, float r, float g, float b) {
	if (std::fmod(glfwGetTime(), 1.0) >= 0.55) return;
	playerFill(x, y, 2.0f * playerPanelScale(), h, r, g, b, 0.9f);
}

// 头像：平行四边形裁剪，不是斜向拉伸。
//   纹理按 cover 铺满外接矩形 (w+off, h)，四个顶点的 UV 由它们在
//   外接矩形中的线性位置算出 —— 图片保持原本比例与形状，
//   只是被左右斜边裁掉两个三角。与 result_screen.cpp 的
//   drawTextureClippedToPara（stencil 版）效果等价，但不需要 stencil 状态。
static void playerDrawAvatar(const PlayerLayout& L) {
	const float s = playerPanelScale();
	const float x = L.avX, y = L.avY, w = L.avW, h = L.avH, off = L.avOff;
	const float blX = x,            blY = y;
	const float brX = x + w,        brY = y;
	const float trX = x + w + off,  trY = y + h;
	const float tlX = x + off,      tlY = y + h;
	const float rectW = w + off;    // 外接矩形宽

	// 无头像时的占位底色
	playerQuad(blX, blY, brX, brY, trX, trY, tlX, tlY,
			   0.12f, 0.12f, 0.15f, 0.22f, 0.22f, 0.26f, 1.0f);

	const GLuint avatarTex = (playerAvatarTexture != 0)
						   ? playerAvatarTexture : s_texDefaultAvatar;
	const int    avatarTexW = (playerAvatarTexture != 0)
						   ? playerAvatarW : s_texDefaultAvatarW;
	const int    avatarTexH = (playerAvatarTexture != 0)
						   ? playerAvatarH : s_texDefaultAvatarH;
	if (avatarTex != 0 && avatarTexW > 0 && avatarTexH > 0) {
		// cover：按外接矩形的宽高比裁 UV（居中）
		const float boxAspect = rectW / h;
		const float texAspect = (float)avatarTexW / (float)avatarTexH;
		float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
		if (texAspect > boxAspect) {
			const float fr = boxAspect / texAspect;
			u0 = (1.0f - fr) * 0.5f; u1 = 1.0f - u0;
		} else if (texAspect < boxAspect) {
			const float fr = texAspect / boxAspect;
			v0 = (1.0f - fr) * 0.5f; v1 = 1.0f - v0;
		}

		const float uSpan = u1 - u0, vSpan = v1 - v0;
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glEnable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, avatarTex);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glBegin(GL_QUADS);
			glTexCoord2f(u0 + uSpan * ((blX - x) / rectW), v0); glVertex2f(blX, blY);
			glTexCoord2f(u0 + uSpan * ((brX - x) / rectW), v0); glVertex2f(brX, brY);
			glTexCoord2f(u0 + uSpan * ((trX - x) / rectW), v1); glVertex2f(trX, trY);
			glTexCoord2f(u0 + uSpan * ((tlX - x) / rectW), v1); glVertex2f(tlX, tlY);
		glEnd();
		glDisable(GL_TEXTURE_2D);
	} else {
		const float fs = playerPx(14.0f * s);
		playerText("Avatar", x + (w - getTextWidth("Avatar", fs)) * 0.5f,
				   y + h * 0.5f, fs, 0.55f);
	}

	// 右上角编辑图标（点击头像即可换图）
	if (s_texAvatarEdit != 0)
		playerTexRect(s_texAvatarEdit, L.tagX, L.tagY, L.tagW, L.tagH, 1.0f);
}

// 名字：黑条左段的白色大字，右对齐贴头像左缘。
//   字号固定（名字面板已在 playerLayout 里按字长伸缩）；
//   只有长到屏幕放不下时才从左侧裁字符，绝不缩放文字。
static void playerDrawName(const PlayerLayout& L) {
	const float s = playerPanelScale();
	const bool editing = (s_editField == FIELD_NAME);
	const std::string raw = playerFieldText(FIELD_NAME);
	const float maxTextW = (L.nameW - 16.0f * s > 1.0f)
						 ? L.nameW - 16.0f * s : 1.0f;
	const std::string text = playerFitText(raw, L.nameFs, maxTextW);
	const float fs = L.nameFs;
	const float cy = L.nameY + L.nameH * 0.5f;
	const float tw = text.empty() ? 0.0f : playerUTF8Width(text.c_str(), fs);
	const float right = L.nameRight;
	const float tx = right - tw;

	if (editing) {
		float frameW = tw + 26.0f * s;
		if (frameW < 70.0f * s) frameW = 70.0f * s;
		if (frameW > L.nameW + 12.0f * s) frameW = L.nameW + 12.0f * s;
		playerEditFrame(right - frameW + 8.0f * s, L.nameY,
						frameW, L.nameH, false);
	}

	if (text.empty()) {
		const float ph = playerPx(16.0f * s);
		playerText("Player name", right - getTextWidth("Player name", ph),
				   cy, ph, 0.3f);
	} else {
		playerUTF8(text.c_str(), tx, cy, fs, 0.98f);
	}
	if (editing)
		playerCaret(tx + tw + 2.0f * s, cy - fs * 0.45f,
					fs * 0.9f, 1.0f, 1.0f, 1.0f);
}

// 课题模式段位：结算界面同款 challenge.png 贴图，等级数字叠在上面
static void playerDrawClass(const PlayerLayout& L) {
	const float s = playerPanelScale();
	const bool editing = (s_editField == FIELD_CLASS);
	const std::string text = playerFieldText(FIELD_CLASS);
	const float fs = playerPx(26.0f * s);
	const float cy = L.numY + L.numH * 0.5f;
	const float tw = getTextWidth(text.c_str(), fs);
	const float tx = L.numX + (L.numW - tw) * 0.5f;

	if (editing) playerEditFrame(L.numX, L.numY, L.numW, L.numH, false);
	playerText(text.c_str(), tx, cy, fs, 0.98f);
	if (editing)
		playerCaret(tx + tw + 2.0f * s, cy - fs * 0.45f, fs * 0.9f,
					1.0f, 1.0f, 1.0f);
}

// RKS：右下白色斜切条里的深色小字（平行四边形几何中心偏右 off/2）
static void playerDrawRks(const PlayerLayout& L) {
	const float s = playerPanelScale();
	const bool editing = (s_editField == FIELD_RKS);
	const std::string text = playerFieldText(FIELD_RKS);
	const float fs = playerPx(16.0f * s);
	const float cy = L.rksY + L.rksH * 0.5f;
	const float tw = getTextWidth(text.c_str(), fs);
	const float cx = L.rksX + L.rksW * 0.5f + L.rksOff * 0.5f;
	const float tx = cx - tw * 0.5f;

	if (editing) playerEditFrame(L.rksX, L.rksY, L.rksW, L.rksH, true);
	playerTextRGB(text.c_str(), tx, cy, fs, 0.08f, 0.08f, 0.10f, 1.0f);
	if (editing)
		playerCaret(tx + tw + 2.0f * s, cy - fs * 0.45f, fs * 0.9f,
					0.10f, 0.10f, 0.12f);
}

static void drawPlayerPanel() {
	playerLoadTextures();
	const PlayerLayout L = playerLayout();

	// 黑色主条：一条斜切平行四边形（结算界面 drawParaR 同款）
	playerPara(L.barX, L.y, L.barW, L.h, 0.03f, 0.03f, 0.04f, 1.0f, L.slope);

	// 头像：斜切裁图盖在黑条中段，编辑图标在右上角
	playerDrawAvatar(L);

	// 右上：课题模式段位贴图（与结算界面同一张 challenge.png，自带斜切形状）
	if (s_texChallenge != 0) {
		playerTexRect(s_texChallenge, L.lvX, L.lvY, L.lvW, L.lvH, 1.0f);
	} else {
		playerPara(L.lvX, L.lvY, L.lvW, L.lvH,
				   0.95f, 0.32f, 0.22f, 1.0f, L.slope);
	}

	// 右下：白色斜切 RKS 条
	playerPara(L.rksX, L.rksY, L.rksW, L.rksH,
			   0.97f, 0.97f, 0.97f, 1.0f, L.slope);

	playerDrawName(L);
	playerDrawClass(L);
	playerDrawRks(L);

	glDisable(GL_BLEND);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}


// ---- 对外接口 ----

StartPlayerHit startScreenPlayerPress(double mx, double my) {
	const PlayerLayout L = playerLayout();
	const float s = playerPanelScale();

	// 斜切区域用外接矩形判定（含顶边右移量，够用）
	if (playerHit(mx, my, L.avX, L.avY, L.avW + L.avOff, L.avH)) {
		playerCommitEdit();
		return START_PLAYER_AVATAR;
	}
	if (playerHit(mx, my, L.nameX - 8.0f * s, L.nameY,
				  L.nameW + 8.0f * s, L.nameH)) {
		playerBeginEdit(FIELD_NAME);
		return START_PLAYER_HANDLED;
	}
	if (playerHit(mx, my, L.lvX, L.lvY,
				  L.lvW + L.lvH * L.slope, L.lvH)) {
		playerBeginEdit(FIELD_CLASS);
		return START_PLAYER_HANDLED;
	}
	if (playerHit(mx, my, L.rksX, L.rksY,
				  L.rksW + L.rksOff, L.rksH)) {
		playerBeginEdit(FIELD_RKS);
		return START_PLAYER_HANDLED;
	}

	playerCommitEdit();   // 点到别处：提交并失焦
	if (playerHit(mx, my, L.x, L.y, L.w + L.off, L.h))
		return START_PLAYER_HANDLED;
	return START_PLAYER_NONE;
}

void startScreenPlayerChar(unsigned int codepoint) {
	if (s_editField == FIELD_NONE) return;
	if (codepoint < 0x20u || codepoint == 0x7Fu) return;

	if (s_editField != FIELD_NAME) {
		// 数字字段：等级只收整数且最多两位（0..99），RKS 允许一个小数点
		const char c = (char)codepoint;
		if (c < '0' || c > '9') {
			const bool dotOk = (s_editField == FIELD_RKS && c == '.' &&
								s_editBuf.find('.') == std::string::npos);
			if (!dotOk) return;
		}
		const size_t maxLen = (s_editField == FIELD_CLASS) ? 2u : 6u;
		if (s_editBuf.size() >= maxLen) return;
		s_editBuf.push_back(c);
		return;
	}

	char buf[5] = { 0 };
	int n = 0;
	if (codepoint < 0x80u) {
		buf[n++] = (char)codepoint;
	} else if (codepoint < 0x800u) {
		buf[n++] = (char)(0xC0 | (codepoint >> 6));
		buf[n++] = (char)(0x80 | (codepoint & 0x3F));
	} else if (codepoint < 0x10000u) {
		buf[n++] = (char)(0xE0 | (codepoint >> 12));
		buf[n++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
		buf[n++] = (char)(0x80 | (codepoint & 0x3F));
	} else {
		buf[n++] = (char)(0xF0 | (codepoint >> 18));
		buf[n++] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
		buf[n++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
		buf[n++] = (char)(0x80 | (codepoint & 0x3F));
	}
	if (s_editBuf.size() + (size_t)n > PLAYER_NAME_MAX_BYTES) return;
	s_editBuf.append(buf, (size_t)n);
}

void startScreenPlayerKey(int key, int action) {
	if (s_editField == FIELD_NONE) return;
	if (action != GLFW_PRESS && action != GLFW_REPEAT) return;

	if (key == GLFW_KEY_BACKSPACE) {
		if (s_editField == FIELD_NAME) {
			// 退格删一个完整码点，别把多字节字符切成半个
			while (!s_editBuf.empty() &&
				   ((unsigned char)s_editBuf.back() & 0xC0) == 0x80)
				s_editBuf.pop_back();
		}
		if (!s_editBuf.empty()) s_editBuf.pop_back();
	} else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
		playerCommitEdit();
	}
}

bool startScreenPlayerTextFocused() { return s_editField != FIELD_NONE; }
void startScreenPlayerBlurText()   { playerCommitEdit(); }
std::string startScreenPlayerEditText() {
    return s_editField == FIELD_NONE ? std::string() : s_editBuf;
}


// ============================================================
// 选谱预览：info + 曲绘已就绪，谱面正文（json / pec…）尚未解析
//   不切换页面 —— 保持当前开始界面，只把背景淡入为模糊曲绘，
//   顶部空白带叠加「歌名 / 难度」两行文字；
//   Start 用 assets/StartButton.png 贴图，右缘贴屏幕（无右边距），
//   在加载 / 淡入完成后以 easeOutSine 从右侧划入
// ============================================================

static bool        s_previewActive   = false;
static float       s_previewFade     = 0.0f;
static float       s_startSlide      = 0.0f;   // Start 划入进度 0..1（fade 完成后才推进）
static std::string s_previewChartName;
static std::string s_previewDifficulty;

struct PreviewLayout {
	float bandY, bandH, bandW;          // 玩家面板上方的空白带（暗底，避开右上资源包名）
	float titleX, titleY, titleMaxW;    // 第一行：歌名
	float diffX, diffY, diffMaxW;       // 第二行：难度
	float startX, startY, startW, startH; // 右下角 Start 贴图（右缘贴屏，无右边距）
};

// 预览不改原有布局：顶部空白带放歌名 + 难度，Start 移到窗口右下角
static PreviewLayout previewLayout() {
	const float s = playerScale();
	const float W = (float)windowWidth;
	const float H = (float)windowHeight;
	PreviewLayout L;

	L.bandH = PLAYER_PANEL_TOP_GAP_PX * s;
	L.bandY = H - L.bandH;

	// 右上角 ResPack 按钮左边还显示资源包名，文字 / 暗底都不能压到它
	const ResPackButtonGeom rg = getResPackButtonGeom();
	const float nameSize = rg.fontSize * 0.85f;
	const float nameW = getUTF8TextWidth(g_resourcePack.name.c_str(), nameSize);
	const float nameLeft = rg.x - 14.0f * s - nameW;

	L.titleX = 20.0f * s;
	L.titleY = L.bandY + L.bandH * 0.62f;
	L.diffX  = 20.0f * s;
	L.diffY  = L.bandY + L.bandH * 0.26f;
	L.titleMaxW = nameLeft - L.titleX - 20.0f * s;
	if (L.titleMaxW < 60.0f * s) L.titleMaxW = 60.0f * s;
	L.diffMaxW = L.titleMaxW;

	// 暗底只铺到资源包名之前，别把右上角控件压暗
	L.bandW = nameLeft - 6.0f * s;
	if (L.bandW < L.titleX + 160.0f * s) L.bandW = L.titleX + 160.0f * s;
	if (L.bandW < 0.0f) L.bandW = 0.0f;
	if (L.bandW > W) L.bandW = W;

	// Start 贴图：按 256:128 原始比例，右缘贴屏幕（不留右边距）
	L.startW = PREVIEW_START_BTN_W_PX * s;
	L.startH = L.startW * 0.5f;
	L.startX = W - L.startW;
	L.startY = 24.0f * s;
	return L;
}

static float previewSmooth(float t) {
	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;
	return t * t * (3.0f - 2.0f * t);
}

// easeOutSine：起步快、末尾减速，用于 Start 贴图从右侧划入
static float previewStartEase() {
	float t = s_startSlide;
	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;
	return sinf(t * 1.57079632679f);   // sin(t * PI/2)
}

// Start 当前实际横坐标：从屏幕右侧外划到贴右边缘的最终位置。
// 绘制与点击命中都走这里，保证动画过程中"所见即所点"。
static float previewStartDrawX(const PreviewLayout& L) {
	const float W = (float)windowWidth;
	const float fromX = W + L.startW * 0.4f;   // 完全在窗口右侧外
	const float toX   = L.startX;               // 最终右缘贴屏
	return fromX + (toX - fromX) * previewStartEase();
}

void startScreenBeginPreview(const char* chartName, const char* difficulty) {
	s_previewChartName = (chartName && *chartName) ? chartName : "Unknown";
	s_previewDifficulty = (difficulty && *difficulty) ? difficulty : "?";
	s_previewActive = true;
	s_previewFade = 0.0f;
	s_startSlide = 0.0f;         // 等加载 / 淡入完成后才开始划入
	playerCommitEdit();          // 进预览页前把正在编辑的字段提交掉
	playerLoadTextures();        // 提前备好 Start 贴图，避免划入首帧卡顿

	// 预建两行文字的图集，避免淡入首帧卡顿
	primeUTF8TextAtlas(playerPx(START_BTN_FONT_PX * playerScale()),
					   s_previewChartName.c_str());
	primeUTF8TextAtlas(playerPx(START_BTN_FONT_PX * 0.6f * playerScale()),
					   s_previewDifficulty.c_str());
}

void startScreenExitPreview() {
	s_previewActive = false;
	s_previewFade = 0.0f;
	s_startSlide = 0.0f;
}

bool startScreenPreviewActive() { return s_previewActive; }

void startScreenPreviewUpdate(float deltaTime) {
	if (!s_previewActive) {
		s_previewFade = 0.0f;
		s_startSlide = 0.0f;
		return;
	}
	// 先淡入背景 / 曲名（= 加载收尾），完成后 Start 才开始划入
	if (s_previewFade < 1.0f) {
		s_previewFade += deltaTime / PREVIEW_FADE_SEC;
		if (s_previewFade > 1.0f) s_previewFade = 1.0f;
		return;
	}
	if (s_startSlide < 1.0f) {
		s_startSlide += deltaTime / PREVIEW_START_SLIDE_SEC;
		if (s_startSlide > 1.0f) s_startSlide = 1.0f;
	}
}

StartPreviewHit startScreenPreviewPress(double mx, double my) {
	// 划入动画期间不接管点击，避免滑过的按钮误触
	if (!s_previewActive || s_startSlide < 1.0f) return START_PREVIEW_UI;
	const PreviewLayout L = previewLayout();
	if (playerHit(mx, my, previewStartDrawX(L), L.startY, L.startW, L.startH))
		return START_PREVIEW_START;
	return START_PREVIEW_UI;
}

// 预览叠加层：顶部两行文字 + 划入的 Start 贴图，不替换任何原有控件
static void drawPreviewOverlay() {
	float uiA = (s_previewFade - 0.22f) / 0.78f;
	if (uiA < 0.0f) uiA = 0.0f;
	if (uiA > 1.0f) uiA = 1.0f;
	if (uiA <= 0.002f) return;

	const PreviewLayout L = previewLayout();
	const float s = playerScale();

	// 顶部空白带压一层暗底（只到资源包名之前，别盖住右上角控件）
	if (L.bandW > 0.0f)
		playerFill(0.0f, L.bandY, L.bandW, L.bandH,
				   0.0f, 0.0f, 0.0f, 0.34f * uiA);

	// 第一行：歌名（无 Selected: 前缀，过长时缩字号）
	float titleSize = playerPx(START_BTN_FONT_PX * s);
	primeUTF8TextAtlas(titleSize, s_previewChartName.c_str());
	for (int i = 0; i < 24 &&
		 getUTF8TextWidth(s_previewChartName.c_str(), titleSize) > L.titleMaxW; ++i) {
		titleSize = playerPx(titleSize * 0.92f);
		if (titleSize <= playerPx(12.0f * s)) { titleSize = playerPx(12.0f * s); break; }
		primeUTF8TextAtlas(titleSize, s_previewChartName.c_str());
	}

	// 第二行：难度（小一号、稍淡，与歌名形成层级）
	float diffSize = playerPx(START_BTN_FONT_PX * 0.6f * s);
	primeUTF8TextAtlas(diffSize, s_previewDifficulty.c_str());
	while (diffSize > playerPx(10.0f * s) &&
		   getUTF8TextWidth(s_previewDifficulty.c_str(), diffSize) > L.diffMaxW) {
		diffSize = playerPx(diffSize * 0.92f);
		primeUTF8TextAtlas(diffSize, s_previewDifficulty.c_str());
	}

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glColor4f(1.0f, 1.0f, 1.0f, uiA);
	renderUTF8Text(s_previewChartName.c_str(), L.titleX, L.titleY, titleSize);
	glColor4f(0.82f, 0.86f, 0.94f, uiA);
	renderUTF8Text(s_previewDifficulty.c_str(), L.diffX, L.diffY, diffSize);

	// Start 贴图：加载 / 淡入完成后从右侧 easeOutSine 划入，右缘贴屏（无右边距）
	if (s_startSlide > 0.0f) {
		const float drawX = previewStartDrawX(L);
		if (s_texStartButton != 0) {
			playerTexRect(s_texStartButton, drawX, L.startY,
						  L.startW, L.startH, uiA);
		} else {
			// 贴图缺失时兜底：白底黑字，保证按钮仍然可点
			playerFill(drawX, L.startY, L.startW, L.startH,
					   1.0f, 1.0f, 1.0f, 0.95f * uiA);
			const float fs = playerPx(START_BTN_FONT_PX * s);
			glColor4f(0.0f, 0.0f, 0.0f, uiA);
			renderText("Start",
					   drawX + (L.startW - getTextWidth("Start", fs)) * 0.5f,
					   L.startY + L.startH * 0.5f, fs);
		}
	}

	glDisable(GL_BLEND);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// 预览不换页：背景 + 全部原有控件仍由 renderStartScreen() 画，
// 它内部检测到预览激活时会换成模糊曲绘背景，并叠加歌名 / 难度与划入的 Start 贴图。
void renderChartPreviewScreen() {
	renderStartScreen();
}

// ============================================================
// 开始界面
// ============================================================

void renderStartScreen() {
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0, windowWidth, 0, windowHeight, -1, 1);

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	glDisable(GL_TEXTURE_2D);
	if (s_previewActive) {
		// 预览：深色底 + 模糊曲绘淡入；下面所有控件仍是开始界面原样
		glDisable(GL_BLEND);
		glColor4f(0.06f, 0.06f, 0.08f, 1.0f);
		drawRect(0.0f, 0.0f, (float)windowWidth, (float)windowHeight);
		const float bgA = previewSmooth(s_previewFade);
		if (bgTexture != 0 && bgA > 0.001f) {
			renderBlurredFullscreenBackground(bgA, 0.40f * bgA);
			glMatrixMode(GL_MODELVIEW);   // 它内部把矩阵模式留在 PROJECTION
		}
	} else {
		glColor3f(0.35f, 0.35f, 0.35f);
		glBegin(GL_QUADS);
			glVertex2f(0, 0);
			glVertex2f(windowWidth, 0);
			glVertex2f(windowWidth, windowHeight);
			glVertex2f(0, windowHeight);
		glEnd();
	}

	float btnW = START_BTN_W_PX * uiScale;
	float btnH = START_BTN_H_PX * uiScale;
	float gap  = START_BTN_GAP_PX * uiScale;
	float btnX = (windowWidth - btnW) * 0.5f;
	// y 轴向上：整组居中，"or Folder" 在文件按钮下方
	float folderBtnY = (windowHeight - (btnH * 2.0f + gap)) * 0.5f;
	float fileBtnY   = folderBtnY + btnH + gap;

	float fontSize = START_BTN_FONT_PX * uiScale;

	auto drawBtn = [&](const char* text, float btnY) {
		glColor3f(1.0f, 1.0f, 1.0f);
		glBegin(GL_QUADS);
			glVertex2f(btnX,        btnY);
			glVertex2f(btnX + btnW, btnY);
			glVertex2f(btnX + btnW, btnY + btnH);
			glVertex2f(btnX,        btnY + btnH);
		glEnd();

		float textX = btnX + (btnW - getTextWidth(text, fontSize)) * 0.5f;
		glColor3f(0.0f, 0.0f, 0.0f);
		renderText(text, textX, btnY + btnH * 0.5f, fontSize);
	};

	drawBtn("Select pez/zip", fileBtnY);
	drawBtn("or Folder",      folderBtnY);

	// ---- 音量滑动条 ----
	layoutStartSliders();
	updateSliderDrag();

	const char* sliderLabels[SLIDER_COUNT] = { "Music", "SFX" };
	float labelSize = START_SLIDER_LABEL_PX * uiScale;

	for (int i = 0; i < SLIDER_COUNT; ++i) {
		const SliderGeom& s = s_sliders[i];
		float knobX = s.trackX + s.knob * 0.5f +
					  sliderValue(i) * (s.trackW - s.knob);

		glColor3f(0.55f, 0.55f, 0.55f);
		drawRect(s.trackX, s.centerY - s.trackH * 0.5f, s.trackW, s.trackH);

		glColor3f(1.0f, 1.0f, 1.0f);
		drawRect(s.trackX, s.centerY - s.trackH * 0.5f, knobX - s.trackX, s.trackH);
		drawRect(knobX - s.knob * 0.5f, s.centerY - s.knob * 0.5f, s.knob, s.knob);

		renderText(sliderLabels[i], s.trackX,
				   s.centerY + s.knob * 0.5f + labelSize * 0.5f, labelSize);
	}

	// ---- 勾选框 ----
	layoutStartChecks();
	for (int i = 0; i < CHECK_COUNT; ++i) {
		drawCheck(i);
	}

	// ---- 玩家信息（按钮组上方：名字 / 课堂模式 / RKS / 头像）----
	drawPlayerPanel();

	// ---- 资源包按钮（右上角；左键选择 zip，右键恢复默认）----
	drawResPackButton();

	// ---- 选谱预览：只叠加一层 UI，其余控件原样保留 ----
	if (s_previewActive) drawPreviewOverlay();

	glColor3f(1.0f, 1.0f, 1.0f);

	glMatrixMode(GL_MODELVIEW);
	glPopMatrix();
	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
}
