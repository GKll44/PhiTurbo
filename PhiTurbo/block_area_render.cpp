// ============================================================
// BlockArea（噪域）渲染 —— 从 render.cpp 拆出的独立实现
// ============================================================

//   Phigros 4.0.0+ 官方噪域：覆盖累加 → 合成 / 位移 / 膨胀 → 材质层
//   本文件只依赖 game.h / render.h / render_internal.h 暴露的接口，
//   与主渲染管线互不持有对方的内部状态。

#include "block_area_render.h"
#include "config.h"
#include "game.h"
#include "render.h"
#include "render_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
    #include <windows.h>
#endif

// ============================================================
// 噪域管线持有的 GL 资源（释放见 cleanupBlockAreas）
// ============================================================

// 噪域遮罩管线的 GL 对象（1/4 分辨率网格 + 材质），释放见 cleanupBlockAreas
static GLuint s_noiseSceneTex = 0;
static int    s_noiseSceneTexW = 0, s_noiseSceneTexH = 0;

static GLuint s_blkCovAFbo = 0,  s_blkCovATex = 0;
static GLuint s_blkCovDFbo = 0,  s_blkCovDTex = 0;
static GLuint s_blkCompFbo = 0,  s_blkCompTex = 0;
static GLuint s_blkBaseFbo = 0,  s_blkBaseTex = 0;
static GLuint s_blkH1Fbo   = 0,  s_blkH1Tex   = 0;
static GLuint s_blkH2Fbo   = 0,  s_blkH2Tex   = 0;
static int    s_blkGridW = 0, s_blkGridH = 0;
static bool   s_blkMaskFailed = false;   // 着色器/FBO/贴图任一失败即粘住降级
static bool   s_blkPrepared = false;     // 管线已预热（加载界面里做过一次）
static double s_blkClock = -1.0;         // 本帧唯一时钟，两层共用

static GLuint s_blkComposeProg = 0, s_blkWarpProg = 0, s_blkDilateProg = 0;
static GLuint s_blkActiveProg = 0,  s_blkDisabledProg = 0;
// 最终遮罩是最后一轮膨胀的落点（ping-pong 奇偶决定是 H1 还是 H2），构建时记录
static GLuint s_blkMaskTex = 0, s_blkMaskFbo = 0;
static GLint  s_blkCovALoc = -1, s_blkCovDLoc = -1;
static GLint  s_blkCompLoc = -1, s_blkDispLoc = -1;
static GLint  s_blkTimeLoc = -1, s_blkPrevLoc = -1, s_blkTexelLoc = -1;
static GLint  s_blkWeightLoc = -1, s_blkSeedLoc = -1;
static GLint  s_blkMasksLoc = -1, s_blkSceneLoc = -1, s_blkSparkLoc = -1;
static GLint  s_blkADispLoc = -1, s_blkASparkDispLoc = -1;
static GLint  s_blkUnityTimeLoc = -1, s_blkScreenLoc = -1, s_blkRtLoc = -1;
static GLint  s_blkViewLoc = -1;
static GLint  s_blkDMasksLoc = -1, s_blkDDispLoc = -1, s_blkDSparkLoc = -1;
static GLint  s_blkDSparkDispLoc = -1;
static GLint  s_blkDUnityLoc = -1, s_blkDRtLoc = -1, s_blkDViewLoc = -1;
// Active 层 hover 触点（官方 TouchEffect / TouchPos 光效，见 NoiseField 拆解）
static GLint  s_blkTouchCountLoc = -1, s_blkTouchDataLoc = -1;
static GLint  s_blkTouchShineLoc = -1, s_blkTouchTimeLoc = -1, s_blkTouchAspectLoc = -1;
static GLint  s_blkTouchPressLoc = -1;
static GLint  s_blkTouchNoiseLoc = -1;
static GLint  s_blkTouchHoverLoc = -1;
static GLuint s_blkDisplaceTex = 0, s_blkSparkTex = 0, s_blkSparkDispTex = 0;
static GLuint s_blkTouchNoiseTex = 0;   // FD_Noise.png：细胞 SDF 的位移场
static GLuint s_blkTouchHoverTex = 0;   // TouchHover.png：hover 径向包络（形状）
static bool   s_blkAssetsTried = false;
static bool   s_blkAssetViaExeDir = false;   // 贴图只能从 exe 同级找到 = CWD 不是工程目录

// ============================================================
// 噪域
// ============================================================

// 构建期 pass 与 blurPass 共用 BLUR_VS：drawFullscreenQuad 的 0..1 角点让
// 片元落在 (i+0.5)/w 上，正好是参考 CPU 光栅化用的纹素中心约定。

static const char* BLOCK_COMPOSE_FS =
    "#version 120\n"
    "uniform sampler2D uCovA;\n"
    "uniform sampler2D uCovD;\n"
    "varying vec2 vTexCoord;\n"
    // 官方 SubtractBlockBlender：R8 落在 [.09,.12) 的采样恰是字节 23..=30
    "float windowed(float plane) {\n"
    "    float b = floor(plane * 255.0 + 0.5);\n"
    "    return (b >= 23.0 && b <= 30.0) ? 1.0 : 0.0;\n"
    "}\n"
    // 非负 R8 取整，与参考的 unorm() 一致
    "float unorm(float v) {\n"
    "    return floor(clamp(v, 0.0, 1.0) * 255.0 + 0.5) / 255.0;\n"
    "}\n"
    "void main() {\n"
    "    vec4 a = texture2D(uCovA, vTexCoord);\n"
    "    vec4 d = texture2D(uCovD, vTexCoord);\n"
    "    float r = abs(a.r - windowed(a.g));\n"
    // Disabled compose：sg 用的是未量化的 red 表达式，两处取整都要还原
    "    float g = d.b;\n"
    "    float t = clamp((g - 0.2) * -10.0, 0.0, 1.0);\n"
    "    float red = windowed(d.g) + t * t * (3.0 - 2.0 * t);\n"
    "    float alpha = abs(unorm(red) * unorm(g * red * 10.0) - d.r);\n"
    "    gl_FragColor = vec4(r, 0.0, 0.0, alpha);\n"
    "}\n";

static const char* BLOCK_WARP_FS =
    "#version 120\n"
    "uniform sampler2D uComp;\n"
    "uniform sampler2D uDisplace;\n"
    "uniform float uTime;\n"
    "varying vec2 vTexCoord;\n"
    "void main() {\n"
    // d 是 1/sqrt(2) 的 f16 取整，必须硬编码，否则位移量与参考不一致
    "    float d = 0.70703125;\n"
    "    float dt = d * (uTime / 20.0 * 2.59);\n"
    "    vec2 uv = vTexCoord;\n"
    "    vec2 st = vec2(uv.x * 2.13, uv.y * 1.02);\n"
    "    float a = texture2D(uDisplace, vec2(dt + st.x, dt + st.y)).r - 0.5;\n"
    "    float b = texture2D(uDisplace, vec2(-dt + st.x, dt + st.y)).r - 0.5;\n"
    "    vec2 disp = vec2((d * a - d * b) * 0.1, (d * a + d * b) * 0.1);\n"
    "    gl_FragColor = vec4(texture2D(uComp, uv + disp).r, 0.0, 0.0,\n"
    "                        texture2D(uComp, uv).a);\n"
    "}\n";

static const char* BLOCK_DILATE_FS =
    "#version 120\n"
    "uniform sampler2D uPrev;\n"
    "uniform vec2 uTexel;\n"
    "uniform float uWeight;\n"
    "uniform float uSeedEdge;\n"
    "varying vec2 vTexCoord;\n"
    "float reached(vec4 p) {\n"
    "    return (p.r > 0.0 || p.b > 0.0) ? 1.0 : 0.0;\n"
    "}\n"
    "void main() {\n"
    "    vec4 c = texture2D(uPrev, vTexCoord);\n"
    "    float m = 0.0;\n"
    "    for (int dy = -1; dy <= 1; ++dy) {\n"
    "        for (int dx = -1; dx <= 1; ++dx) {\n"
    "            vec2 o = vec2(float(dx), float(dy)) * uTexel;\n"
    "            m = max(m, reached(texture2D(uPrev, vTexCoord + o)));\n"
    "        }\n"
    "    }\n"
    "    float entered = (m > 0.0 && reached(c) <= 0.0) ? 1.0 : 0.0;\n"
    "    gl_FragColor = vec4(c.r, c.g + entered * uSeedEdge,\n"
    "                        max(c.b, entered * uWeight), c.a);\n"
    "}\n";

// 材质共用顶点着色器：ST 留在顶点级算（点采样会因精度差异挑到不同纹素）
static const char* BLOCK_MATERIAL_VS =
    "#version 120\n"
    "uniform vec3 uView;\n"
    "varying vec2 vFieldUV;\n"
    "varying vec2 vDisplaceUV;\n"
    "varying vec2 vSparkUV;\n"
    "varying vec2 vDisabledUV;\n"
    "varying float vClipHalfWidth;\n"
    "void main() {\n"
    "    gl_Position = gl_Vertex;\n"
    "    vFieldUV = gl_Vertex.xy * 0.5 + 0.5;\n"
    "    vDisplaceUV = vFieldUV * vec2(0.8, 0.3);\n"
    "    vSparkUV = vFieldUV * vec2(3.0, 1.2);\n"
    "    vDisabledUV = vFieldUV * vec2(0.5, 0.2);\n"
    "    vClipHalfWidth = uView.y * 0.888888896 / uView.x;\n"
    "}\n";

static const char* BLOCK_ACTIVE_FS =
    "#version 120\n"
    "uniform sampler2D uMasks;\n"
    "uniform sampler2D uScene;\n"
    "uniform sampler2D uDisplaceTex;\n"
    "uniform sampler2D uSparkTex;\n"
    "uniform sampler2D uSparkDispTex;\n"
    "uniform vec4 uUnityTime;\n"
    "uniform vec4 uScreenParams;\n"
    "uniform vec4 uRtTexel;\n"
    // 被噪域挡住的触点：xy = 演奏区 UV，z = 0.1s Show/Hide 缩放
    "uniform int uTouchCount;\n"
    "uniform vec3 uTouchData[4];\n"
    "uniform float uTouchShine;\n"          // mix(0.63,1,pulse)*2，官方 TouchPos strength
    "uniform float uTouchTime;\n"
    "uniform float uTouchPress;\n"          // 仍在按下（TouchPos 宽幅高亮只作用于按下中）
    "uniform vec2 uTouchAspect;\n"          // 演奏区像素宽 / 高
    "uniform sampler2D uTouchNoiseTex;\n"   // FD_Noise：细胞 SDF 位移
    "uniform sampler2D uTouchHoverTex;\n"   // TouchHover.png：径向包络
    "varying vec2 vFieldUV;\n"
    "varying vec2 vDisplaceUV;\n"
    "varying vec2 vSparkUV;\n"
    "varying float vClipHalfWidth;\n"
    "const float _EdgeOpacity = 0.8;\n"
    "const float _FillStrength = 0.667;\n"
    "const float _FillOpacity = 0.667;\n"
    "const float _GlowIntensity = 0.8;\n"
    "const float _SparkMapOpacity = 5.69;\n"
    "const float _SparkHueShiftAmount = 0.2;\n"
    "const float _SparkDisplaceIntensity = 2.39;\n"
    "const float _DisplaceBlendIntensity = 0.411;\n"
    "const float _DisplaceSpeed = 1.5;\n"
    "const float _DisplaceStrength = 0.15;\n"
    "const float _BackgroundPixelScale = 6.0;\n"
    "const vec3 _EdgeColor = vec3(1.0, 0.33018857, 0.33018857);\n"
    "const vec3 _FillColor = vec3(0.7132075, 0.23549296, 0.23549296);\n"
    "const vec3 _GlowColor = vec3(1.0, 0.17924517, 0.17924517);\n"
    "const vec3 _SparkTint = vec3(1.0, 0.28490567, 0.28490567);\n"
    "const vec2 _DisplaceDirection = vec2(1.0, 1.0);\n"
    "vec2 rtCenter(vec2 uv) {\n"
    "    return (floor(uv * uRtTexel.zw) + 0.5) / uRtTexel.zw;\n"
    "}\n"
    "vec2 snap6(vec2 uv) {\n"
    "    float scale = max(_BackgroundPixelScale, 1.0);\n"
    "    return (floor(uv * uScreenParams.xy / scale) * scale + scale * 0.5)\n"
    "           / uScreenParams.xy;\n"
    "}\n"
    // BlockRender.Start 用 /6 格心取快照（整块位移，不是连续折射）
    "vec4 snapshotSample(vec2 uv) {\n"
    "    vec2 size = max(floor(uScreenParams.xy / 6.0), vec2(1.0));\n"
    "    uv = (floor(clamp(uv, 0.0, 1.0) * size) + 0.5) / size;\n"
    "    return texture2D(uScene, uv);\n"
    "}\n"
    // spark 段：listing 里是 Unity 的 RgbToHsv/HsvToRgb 再加一层 overlay 混合。
    // 那段的寄存器 swizzle 无法逐条还原，这里按这两个函数的规范写法等价移植，
    // 并保留 v>=0.5 分支的 1-2(1-v)(1-map)-2vm 组合（与 listing 的 clamp 结果一致）。
    "vec3 sparkShift(vec3 scene, vec3 map) {\n"
    "    vec4 k = vec4(0.0, -0.333333333, 0.666666667, -1.0);\n"
    "    vec4 p = mix(vec4(scene.bg, k.wz), vec4(scene.gb, k.xy),\n"
    "                 step(scene.b, scene.g));\n"
    "    vec4 q = mix(vec4(p.xyw, scene.r), vec4(scene.r, p.yzx),\n"
    "                 step(p.x, scene.r));\n"
    "    float d = q.x - min(q.w, q.y);\n"
    "    float e = 1.00000001e-10;\n"
    "    vec3 hsv = vec3(abs(q.z + (q.w - q.y) / (6.0 * d + e)),\n"
    "                    d / (q.x + e), q.x) + map * _SparkHueShiftAmount;\n"
    "    vec4 m = vec4(1.0, 0.666666687, 0.333333343, 3.0);\n"
    "    vec3 v = hsv.z * mix(vec3(1.0),\n"
    "                 clamp(abs(fract(hsv.xxx + m.xyz) * 6.0 - m.www) - 1.0,\n"
    "                       0.0, 1.0), hsv.y);\n"
    "    vec3 far = 1.0 - 2.0 * (1.0 - v) * (1.0 - map) - 2.0 * v * map;\n"
    "    return clamp(mix(2.0 * v * map, far, step(vec3(0.5), v)), 0.0, 1.0);\n"
    "}\n"
    // ---- 官方 ActiveBlock 触碰光效（NoiseField/touchMask.glsl + main.glsl 拆解）----
    // 包络由 TouchHover.png 提供，半径 touchRadius=0.25（屏幕高度比例）；
    // 发光主体是 FD_Noise 驱动的细胞 SDF + Overlay，而不是一团干净光晕。
    "const float TH_TOUCH_RADIUS   = 0.25;\n"
    "const float TH_NOISE_RADIUS   = 0.48;\n"
    "const float TH_NOISE_SMOOTH   = 1.0;\n"
    "const vec2  TH_FIELD_ST       = vec2(1.5, 1.46);\n"
    "const float TH_EVO_SPEED      = 0.03;\n"
    "const float TH_CELL_SIZE      = 0.11;\n"
    "const float TH_MOVE_SPEED     = 9.3;\n"
    "const float TH_SDF_FALLOFF    = 0.34;\n"
    "const float TH_SDF_SMOOTH     = 0.63;\n"
    "const vec2  TH_TOUCH_MAP_ST   = vec2(0.55, 0.30);\n"
    "const float TH_TOUCH_SPEED    = 2.9;\n"
    "const float TH_TOUCH_DISPLACE = 0.08;\n"
    "const float TH_POS_RADIUS     = 0.5;\n"
    "const float TH_POS_SMOOTH     = 0.47;\n"
    "const float TH_POS_FALLOFF    = 0.41;\n"
    "float thSmooth(float x) {\n"
    "    x = clamp(x, 0.0, 1.0);\n"
    "    return x * x * (3.0 - 2.0 * x);\n"
    "}\n"
    // 官方 TouchEffect 的 hash（.38147/.93821 种子不乘 .1031）
    "float thHash(vec2 coord) {\n"
    "    vec2 p = fract(coord * 0.1031);\n"
    "    float d = dot(vec3(p.x, p.y, p.x), vec3(p.y, p.x, p.x) + 33.3300018);\n"
    "    vec2 q = p + d;\n"
    "    return fract(q.x * (q.x + q.y));\n"
    "}\n"
    "float thDirHash(float tick, float seed) {\n"
    "    float a = fract(tick * 0.1031);\n"
    "    float d = dot(vec3(a, seed, a), vec3(seed, a, a) + 33.3300018);\n"
    "    vec2 q = vec2(a, seed) + d;\n"
    "    return fract(q.x * (q.x + q.y));\n"
    "}\n"
    "vec2 thNoiseFlow(float t) {\n"
    "    float tick = floor(t);\n"
    "    float u = thSmooth(fract(t));\n"
    "    vec2 before = vec2(thDirHash(tick, 0.381470025),\n"
    "                       thDirHash(tick, 0.93821007)) * 2.0 - 1.0;\n"
    "    vec2 after = vec2(thDirHash(tick + 1.0, 0.381470025),\n"
    "                      thDirHash(tick + 1.0, 0.93821007)) * 2.0 - 1.0;\n"
    "    return mix(before, after, u);\n"
    "}\n"
    "vec3 thOverlay(vec3 n, vec3 g) {\n"
    "    vec3 low = 2.0 * n * g;\n"
    "    vec3 high = 1.0 - 2.0 * (1.0 - n) * (1.0 - g);\n"
    "    return clamp(mix(low, high, step(vec3(0.5), n)), 0.0, 1.0);\n"
    "}\n"
    "vec2 thPixelCenter(vec2 p, float scale) {\n"
    "    float s = max(scale, 1.0);\n"
    "    return (floor(p * uScreenParams.xy / s) * s + s * 0.5)\n"
    "           / uScreenParams.xy;\n"
    "}\n"
    // 包络：官方 touchMask.glsl 的 1-smoothstep(0,r,d)。这里用 prefab sprite
    // (TouchHover.png) 的 red*alpha 代替程序化近似，形状连续且无平顶。
    "float thHoverMask(vec2 uv) {\n"
    "    float acc = 0.0;\n"
    "    for (int i = 0; i < 4; ++i) {\n"
    "        if (i >= uTouchCount) break;\n"
    "        vec3 t = uTouchData[i];\n"
    "        if (t.z <= 0.001) continue;\n"
    "        vec2 d = (uv - t.xy) * vec2(uTouchAspect.x, 1.0);\n"
    "        float r = max(TH_TOUCH_RADIUS * t.z, 0.0001);\n"
    "        vec2 suv = d / (2.0 * r) + 0.5;\n"
    "        suv.y = 1.0 - suv.y;\n"   // PNG top-down -> GL bottom-up
    "        if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;\n"
    "        vec4 src = texture2D(uTouchHoverTex, suv);\n"
    "        float m = clamp(src.r * src.a * t.z, 0.0, 1.0);\n"
    "        acc = m + acc * (1.0 - m);\n"   // 官方多触点 source-over
    "    }\n"
    "    return acc;\n"
    "}\n"
    // 官方用 BlockNoise1 扰动 hover 采样（不是 FD_Noise）
    "float thHover(vec2 p) {\n"
    "    vec2 dir = vec2(0.70710678);\n"
    "    vec2 perp = vec2(-dir.y, dir.x);\n"
    "    float t = (uTouchTime / 20.0) * TH_TOUCH_SPEED;\n"
    "    vec2 texUV = p * TH_TOUCH_MAP_ST;\n"
    "    float a = texture2D(uDisplaceTex, thPixelCenter(texUV + dir * t, 8.0)).r;\n"
    "    float b = texture2D(uDisplaceTex, thPixelCenter(texUV + perp * t, 8.0)).r;\n"
    "    vec2 disp = dir * (a - 0.5) + perp * (b - 0.5);\n"
    "    return thHoverMask(p + disp * TH_TOUCH_DISPLACE);\n"
    "}\n"
    // 发光主体：hover 只做 gate/core 门控，FD_Noise + hash 细胞 SDF 才是形状
    "vec3 thTouchEffect(vec2 p, float hover) {\n"
    "    float gate = thSmooth((hover - (TH_NOISE_RADIUS - TH_NOISE_SMOOTH))\n"
    "                          / max(2.0 * TH_NOISE_SMOOTH, 1e-5));\n"
    "    float core = thSmooth(hover);\n"
    "    vec2 flow = thNoiseFlow(uTouchTime * 60.0);\n"
    "    vec2 mapUV = p * TH_FIELD_ST + flow * TH_EVO_SPEED;\n"
    "    vec2 fd = texture2D(uTouchNoiseTex, mapUV).rg * 2.0 - 1.0;\n"
    "    float cellPx = max(uScreenParams.y * TH_CELL_SIZE, 1e-5);\n"
    "    vec2 cell = p * uScreenParams.xy / cellPx + fd;\n"
    "    vec2 c = floor(cell);\n"
    "    vec2 f = fract(cell);\n"
    "    float anim = uTouchTime * TH_MOVE_SPEED;\n"
    "    float tick = floor(anim);\n"
    "    float w = thSmooth(fract(anim));\n"
    "    vec2 key = c + vec2(tick);\n"
    "    vec2 s0 = vec2(thHash(key), thHash(key + vec2(17.1700001)));\n"
    "    vec2 s1 = vec2(thHash(key + vec2(1.0)), thHash(key + vec2(18.1700001)));\n"
    "    float dist = length(f - mix(s0, s1, w));\n"
    "    float sdf = thSmooth((dist - TH_SDF_FALLOFF) / max(TH_SDF_SMOOTH, 1e-5));\n"
    "    vec3 tint = vec3(1.0, 0.0, 0.0);\n"   // _NoiseTint / _TouchGlowColor = 纯红
    "    vec3 cellColor = clamp(vec3(sdf) * (vec3(1.0) + tint), 0.0, 1.0);\n"
    "    vec3 n = gate * cellColor;\n"
    "    vec3 g = core * tint;\n"
    "    return thOverlay(n, g) + 0.5 * g;\n"
    "}\n"
    // 官方 TouchPos：独立于小 hover 块的宽幅径向脉动，只作用于按下中的触点
    "float thTouchShine(vec2 uv, vec2 displacement) {\n"
    "    if (uTouchPress < 0.5) return 0.0;\n"
    "    vec2 p = (uv + displacement) * vec2(uTouchAspect.x, 1.0);\n"
    "    float d = 1.0;\n"
    "    for (int i = 0; i < 4; ++i) {\n"
    "        if (i >= uTouchCount) break;\n"
    "        vec2 c = uTouchData[i].xy * vec2(uTouchAspect.x, 1.0);\n"
    "        float e = length(p - c);\n"
    "        float k = max(TH_POS_SMOOTH - abs(d - e), 0.0) / TH_POS_SMOOTH;\n"
    "        k = k * k * TH_POS_SMOOTH;\n"
    "        d = min(d, e) - 0.25 * k;\n"
    "    }\n"
    "    float x = thSmooth((d - TH_POS_RADIUS) / (-TH_POS_RADIUS));\n"
    "    x = pow(max(x, 1e-6), TH_POS_FALLOFF);\n"
    "    return x * uTouchShine;\n"
    "}\n"
    "void main() {\n"
    // 顶点级裁剪：16:9 下 clipHalfWidth 约 0.5 不生效，只有超宽屏才收窄
    "    if (vClipHalfWidth - abs(vFieldUV.x - 0.5) < 0.0) discard;\n"
    "    vec2 snap = rtCenter(vFieldUV);\n"
    "    float compose = texture2D(uMasks, snap).r;\n"
    "    float edge = texture2D(uMasks, snap).g;\n"
    "    float glow = texture2D(uMasks, vFieldUV).b;\n"
    "    float hover = thHover(vFieldUV);\n"
    // 有 hover 时即使噪域遮罩为空也不能丢弃（触点光效独立可见）
    "    if (glow + edge + compose + hover - 9.99999975e-05 < 0.0) discard;\n"
    "    vec2 dir = inversesqrt(dot(_DisplaceDirection, _DisplaceDirection))\n"
    "               * _DisplaceDirection;\n"
    "    vec2 perp = vec2(-dir.y, dir.x);\n"
    "    float flow = uUnityTime.x * _DisplaceSpeed;\n"
    "    float n1 = texture2D(uDisplaceTex, snap6(vDisplaceUV + dir * flow)).r;\n"
    "    float n2 = texture2D(uDisplaceTex, snap6(vDisplaceUV + perp * flow)).r;\n"
    "    float avg = (n1 + n2) * 0.5;\n"
    "    vec2 disp = dir * (n1 - 0.5) + perp * (n2 - 0.5);\n"
    "    vec3 scene = snapshotSample(snap6(vFieldUV) + disp * _DisplaceStrength).rgb;\n"
    // spark 位移走 uSparkDispTex，背景折射与 hover 采样扰动都走 uDisplaceTex（BlockNoise1）；
    // FD_Noise.png 是 unit 5，只供 hover 的细胞 SDF 位移使用
    "    float s1 = texture2D(uSparkDispTex, snap6(vDisplaceUV + dir * flow)).r;\n"
    "    float s2 = texture2D(uSparkDispTex, snap6(vDisplaceUV + perp * flow)).r;\n"
    "    vec2 sparkDisp = dir * (s1 - 0.5) + perp * (s2 - 0.5);\n"
    "    float spark = texture2D(uSparkTex,\n"
    "                           vSparkUV + sparkDisp * _SparkDisplaceIntensity).r;\n"
    "    vec3 map = avg * spark * _SparkTint * _SparkMapOpacity;\n"
    // 每格只落在 填充/描边/辉光 之一上，所以 edge+compose 是 0 或 1
    "    float glowMix = glow * (1.0 - (edge + compose)) * _GlowIntensity;\n"
    "    float edgeMix = edge * _EdgeOpacity;\n"
    "    vec3 fill = mix(_FillColor - avg * _DisplaceBlendIntensity,\n"
    "                    sparkShift(scene, map), _FillStrength);\n"
    "    vec3 rgb = fill * compose + _EdgeColor * edgeMix + _GlowColor * glowMix;\n"
    "    float alpha = glowMix + compose * _FillOpacity + edgeMix;\n"
    // 官方 TouchPos 宽幅脉动提亮整层；TouchEffect 是纯加色，不改 alpha。
    // 本层 One / OneMinusSrcAlpha 预乘混合，保持 alpha 不变即等于纯叠加。
    "    rgb *= 1.0 + thTouchShine(vFieldUV, disp * _DisplaceStrength);\n"
    "    if (hover > 0.0001) rgb += thTouchEffect(vFieldUV, hover);\n"
    "    gl_FragColor = vec4(rgb, alpha);\n"
    "}\n";

static const char* BLOCK_DISABLED_FS =
    "#version 120\n"
    "uniform sampler2D uMasks;\n"
    "uniform sampler2D uDisplaceTex;\n"
    "uniform sampler2D uSparkTex;\n"
    "uniform sampler2D uSparkDispTex;\n"
    "uniform vec4 uUnityTime;\n"
    "uniform vec4 uRtTexel;\n"
    "varying vec2 vFieldUV;\n"
    "varying vec2 vSparkUV;\n"
    "varying vec2 vDisabledUV;\n"
    "const float uDisabledFillOpacity = 0.4;\n"
    "const float uDisabledSparkOpacity = 3.5;\n"
    "const float uDisabledSparkIntensity = 2.29;\n"
    "const float uDisabledSpeed = 0.3;\n"
    "const vec3 uDisabledFillColor = vec3(0.497, 0.13766898, 0.13766898);\n"
    "const vec3 uDisabledSparkTint = vec3(0.31132078, 0.077830195, 0.077830195);\n"
    "const vec2 _DisplaceDirection = vec2(1.0, 1.0);\n"
    "vec2 rtCenter(vec2 uv) {\n"
    "    return (floor(uv * uRtTexel.zw) + 0.5) / uRtTexel.zw;\n"
    "}\n"
    "void main() {\n"
    "    float mask = texture2D(uMasks, rtCenter(vFieldUV)).a;\n"
    "    if (mask - 9.99999975e-05 < 0.0) discard;\n"
    // Disabled 层没有 6 像素吸附、没有折射快照，只有一路位移驱动的 spark；
    // 移位与 spark 位移当前都由 BlockNoise1 驱动（s_blkSparkDispTex 已换回 BlockNoise1）
    "    vec2 dir = inversesqrt(dot(_DisplaceDirection, _DisplaceDirection))\n"
    "               * _DisplaceDirection;\n"
    "    vec2 perp = vec2(-dir.y, dir.x);\n"
    "    float flow = uUnityTime.x * uDisabledSpeed;\n"
    "    float n1 = texture2D(uDisplaceTex, vDisabledUV + dir * flow).r;\n"
    "    float n2 = texture2D(uDisplaceTex, vDisabledUV + perp * flow).r;\n"
    "    float s1 = texture2D(uSparkDispTex, vDisabledUV + dir * flow).r;\n"
    "    float s2 = texture2D(uSparkDispTex, vDisabledUV + perp * flow).r;\n"
    "    vec2 disp = dir * (s1 - 0.5) + perp * (s2 - 0.5);\n"
    "    float spark = texture2D(uSparkTex,\n"
    "                           vSparkUV + disp * uDisabledSparkIntensity).r;\n"
    "    vec3 rgb = (n1 + n2) * 0.5 * spark * uDisabledSparkTint * uDisabledSparkOpacity\n"
    "             + uDisabledFillColor * uDisabledFillOpacity;\n"
    "    gl_FragColor = vec4(rgb * mask, 1.0);\n"
    "}\n";

static bool initBlockShaders() {
    if (s_blkActiveProg != 0) return true;

    s_blkComposeProg  = linkShaderPair(BLUR_VS, BLOCK_COMPOSE_FS, "BlockCompose");
    s_blkWarpProg     = linkShaderPair(BLUR_VS, BLOCK_WARP_FS, "BlockWarp");
    s_blkDilateProg   = linkShaderPair(BLUR_VS, BLOCK_DILATE_FS, "BlockDilate");
    s_blkActiveProg   = linkShaderPair(BLOCK_MATERIAL_VS, BLOCK_ACTIVE_FS, "BlockActive");
    s_blkDisabledProg = linkShaderPair(BLOCK_MATERIAL_VS, BLOCK_DISABLED_FS, "BlockDisabled");
    if (s_blkComposeProg == 0 || s_blkWarpProg == 0 || s_blkDilateProg == 0 ||
        s_blkActiveProg == 0 || s_blkDisabledProg == 0) {
        return false;
    }

    s_blkCovALoc   = glGetUniformLocation(s_blkComposeProg, "uCovA");
    s_blkCovDLoc   = glGetUniformLocation(s_blkComposeProg, "uCovD");
    s_blkCompLoc   = glGetUniformLocation(s_blkWarpProg, "uComp");
    s_blkDispLoc   = glGetUniformLocation(s_blkWarpProg, "uDisplace");
    s_blkTimeLoc   = glGetUniformLocation(s_blkWarpProg, "uTime");
    s_blkPrevLoc   = glGetUniformLocation(s_blkDilateProg, "uPrev");
    s_blkTexelLoc  = glGetUniformLocation(s_blkDilateProg, "uTexel");
    s_blkWeightLoc = glGetUniformLocation(s_blkDilateProg, "uWeight");
    s_blkSeedLoc   = glGetUniformLocation(s_blkDilateProg, "uSeedEdge");
    s_blkMasksLoc  = glGetUniformLocation(s_blkActiveProg, "uMasks");
    s_blkSceneLoc  = glGetUniformLocation(s_blkActiveProg, "uScene");
    s_blkADispLoc  = glGetUniformLocation(s_blkActiveProg, "uDisplaceTex");
    s_blkASparkDispLoc = glGetUniformLocation(s_blkActiveProg, "uSparkDispTex");
    s_blkSparkLoc  = glGetUniformLocation(s_blkActiveProg, "uSparkTex");
    s_blkUnityTimeLoc = glGetUniformLocation(s_blkActiveProg, "uUnityTime");
    s_blkScreenLoc = glGetUniformLocation(s_blkActiveProg, "uScreenParams");
    s_blkRtLoc     = glGetUniformLocation(s_blkActiveProg, "uRtTexel");
    s_blkViewLoc   = glGetUniformLocation(s_blkActiveProg, "uView");
    s_blkDMasksLoc = glGetUniformLocation(s_blkDisabledProg, "uMasks");
    s_blkDDispLoc  = glGetUniformLocation(s_blkDisabledProg, "uDisplaceTex");
    s_blkDSparkDispLoc = glGetUniformLocation(s_blkDisabledProg, "uSparkDispTex");
    s_blkDSparkLoc = glGetUniformLocation(s_blkDisabledProg, "uSparkTex");
    s_blkDUnityLoc = glGetUniformLocation(s_blkDisabledProg, "uUnityTime");
    s_blkDRtLoc    = glGetUniformLocation(s_blkDisabledProg, "uRtTexel");
    s_blkDViewLoc  = glGetUniformLocation(s_blkDisabledProg, "uView");
    s_blkTouchCountLoc  = glGetUniformLocation(s_blkActiveProg, "uTouchCount");
    s_blkTouchDataLoc   = glGetUniformLocation(s_blkActiveProg, "uTouchData[0]");
    s_blkTouchShineLoc  = glGetUniformLocation(s_blkActiveProg, "uTouchShine");
    s_blkTouchTimeLoc   = glGetUniformLocation(s_blkActiveProg, "uTouchTime");
    s_blkTouchAspectLoc = glGetUniformLocation(s_blkActiveProg, "uTouchAspect");
    s_blkTouchPressLoc  = glGetUniformLocation(s_blkActiveProg, "uTouchPress");
    s_blkTouchNoiseLoc  = glGetUniformLocation(s_blkActiveProg, "uTouchNoiseTex");
    s_blkTouchHoverLoc  = glGetUniformLocation(s_blkActiveProg, "uTouchHoverTex");
    return s_blkCovALoc >= 0 && s_blkCompLoc >= 0 && s_blkPrevLoc >= 0 &&
           s_blkMasksLoc >= 0 && s_blkDMasksLoc >= 0;
}

#ifdef _WIN32
static std::string blockExePrefix() {
    char buf[MAX_PATH] = {0};
    DWORD n = GetModuleFileNameA(NULL, buf, MAX_PATH);
    if (n == 0) return std::string();
    std::string exe(buf, buf + n);
    size_t slash = exe.find_last_of("\\/");
    if (slash == std::string::npos) return std::string();
    return exe.substr(0, slash + 1);
}
#else
static std::string blockExePrefix() { return std::string(); }
#endif

// stbi 按当前工作目录解析相对路径：从快捷方式 / IDE 启动时 CWD 未必是工程目录，
// 读不到贴图就把降级粘住了。找不到就退回 exe 同级的绝对路径再试一次。
static GLuint loadBlockTexture(const char* rel) {
    int tw = 0, th = 0;
    GLuint t = loadTexture(rel, &tw, &th);
    if (t != 0) return t;
#ifdef _WIN32
    std::string exe = blockExePrefix();
    if (!exe.empty()) {
        std::string alt = exe;
        for (size_t i = 0; rel[i] != '\0'; ++i) alt += (rel[i] == '/' ? '\\' : rel[i]);
        t = loadTexture(alt.c_str(), &tw, &th);
        if (t != 0) s_blkAssetViaExeDir = true;
    }
#endif
    return t;
}

static bool loadBlockAssets() {
    if (s_blkAssetsTried) {
        return s_blkDisplaceTex != 0 && s_blkSparkTex != 0 &&
               s_blkSparkDispTex != 0 && s_blkTouchNoiseTex != 0 &&
               s_blkTouchHoverTex != 0;
    }
    s_blkAssetsTried = true;

    s_blkDisplaceTex = loadBlockTexture(BLOCK_NOISE_DIR "BlockNoise1.png");
    s_blkSparkTex    = loadBlockTexture(BLOCK_NOISE_DIR "PointNoise.png");
    s_blkSparkDispTex = loadBlockTexture(BLOCK_NOISE_DIR "BlockNoise1.png"); // 已换回BlockNoise1
    // FD_Noise 驱动 hover 细胞 SDF 的位移场；缺图时退回 BlockNoise1，不让管线降级
    s_blkTouchNoiseTex = loadBlockTexture(BLOCK_NOISE_DIR "FD_Noise.png");
    if (s_blkTouchNoiseTex == 0) s_blkTouchNoiseTex = s_blkDisplaceTex;
    // 官方 TouchHover.png：44x44 纯白 + 径向 alpha，提供 hover 的径向包络（形状），
    // 不直接当最终辉光——发光主体是细胞 SDF + Overlay。
    s_blkTouchHoverTex = loadBlockTexture(BLOCK_NOISE_DIR "TouchHover.png");
    if (s_blkTouchHoverTex == 0) s_blkTouchHoverTex = s_blkDisplaceTex;
    if (s_blkDisplaceTex == 0 || s_blkSparkTex == 0 ||
        s_blkSparkDispTex == 0 || s_blkTouchNoiseTex == 0 ||
        s_blkTouchHoverTex == 0) return false;
    const bool touchNoiseIsAlias = (s_blkTouchNoiseTex == s_blkDisplaceTex);
    GLuint pair[4] = { s_blkDisplaceTex, s_blkSparkTex,
                       s_blkSparkDispTex, s_blkTouchNoiseTex };
    GLint wrap[4] = { GL_MIRRORED_REPEAT, GL_REPEAT,
                      GL_MIRRORED_REPEAT, GL_MIRRORED_REPEAT };
    for (int i = 0; i < 4; ++i) {
        // 回退情况下第 4 张与第 1 张是同一句柄，重复设置同一个纹理参数是安全的
        if (i == 3 && touchNoiseIsAlias) continue;
        glBindTexture(GL_TEXTURE_2D, pair[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap[i]);
    }
    // TouchHover 用官方 bilinear/clamp，不能套用上面噪声纹理的 NEAREST/MIRRORED
    if (s_blkTouchHoverTex != s_blkDisplaceTex) {
        glBindTexture(GL_TEXTURE_2D, s_blkTouchHoverTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return true;
}

// 遮罩网格：官方 bw=(W/8)*2、bh=(H/8)*2，非 2 次幂，完整性必须逐张确认
static bool ensureBlockGrid(int w, int h) {
    const int bw = (w / 8 > 0 ? w / 8 : 1) * 2;
    const int bh = (h / 8 > 0 ? h / 8 : 1) * 2;
    if (s_blkGridW == bw && s_blkGridH == bh && s_blkCovAFbo != 0) return true;

    deleteFbo(s_blkCovAFbo, s_blkCovATex);
    deleteFbo(s_blkCovDFbo, s_blkCovDTex);
    deleteFbo(s_blkCompFbo, s_blkCompTex);
    deleteFbo(s_blkBaseFbo, s_blkBaseTex);
    deleteFbo(s_blkH1Fbo, s_blkH1Tex);
    deleteFbo(s_blkH2Fbo, s_blkH2Tex);
    s_blkGridW = s_blkGridH = 0;
    s_blkMaskTex = s_blkMaskFbo = 0;

    bool ok = createPlainFbo(s_blkCovAFbo, s_blkCovATex, bw, bh, true) &&
              createPlainFbo(s_blkCovDFbo, s_blkCovDTex, bw, bh, true) &&
              createPlainFbo(s_blkCompFbo, s_blkCompTex, bw, bh, true) &&
              createPlainFbo(s_blkBaseFbo, s_blkBaseTex, bw, bh, true) &&
              createPlainFbo(s_blkH1Fbo, s_blkH1Tex, bw, bh, true) &&
              createPlainFbo(s_blkH2Fbo, s_blkH2Tex, bw, bh, true);
    if (ok) {
        s_blkGridW = bw;
        s_blkGridH = bh;
    }
    return ok;
}

// 把当前帧缓冲抓成折射要用的背景快照。抓取范围就是材质四边形覆盖的演奏区，
// 纹理按该矩形分配，材质才能沿用"屏幕像素 == 纹素"的 1:1 映射。
static bool captureNoiseScene(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0 || windowWidth <= 0 || windowHeight <= 0) return false;
    if (x < 0 || y < 0 || x + w > windowWidth || y + h > windowHeight) return false;
    glActiveTexture(GL_TEXTURE1);
    if (s_noiseSceneTex == 0 || s_noiseSceneTexW != w || s_noiseSceneTexH != h) {
        if (s_noiseSceneTex == 0) glGenTextures(1, &s_noiseSceneTex);
        glBindTexture(GL_TEXTURE_2D, s_noiseSceneTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        s_noiseSceneTexW = w;
        s_noiseSceneTexH = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, s_noiseSceneTex);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

// 噪域矩形：局部轴已含旋转，覆盖光栅化与降级平面填充都用它
struct NoiseRect {
    float cx, cy, cosA, sinA, halfW, halfH;
};

static NoiseRect makeNoiseRect(const BlockArea& area,
                               const BlockAreaRenderState& st) {
    float left = area.bottomLeftX, right = area.topRightX;
    float bottom = area.bottomLeftY, top = area.topRightY;
    if (right < left) std::swap(left, right);
    if (top < bottom) std::swap(bottom, top);
    NoiseRect r;
    r.halfW = (right - left) * (orthoRight - orthoLeft) * 0.5f * fabsf(st.scaleX);
    r.halfH = (top - bottom) * (orthoTop - orthoBottom) * 0.5f * fabsf(st.scaleY);
    const float rad = st.rotation * 3.14159265359f / 180.0f;
    r.cosA = cosf(rad);
    r.sinA = sinf(rad);
    r.cx = st.centerX;
    r.cy = st.centerY;
    return r;
}

static void noiseVertex(const NoiseRect& r, float lx, float ly) {
    glVertex2f(r.cx + lx * r.cosA - ly * r.sinA,
               r.cy + lx * r.sinA + ly * r.cosA);
}

static void drawNoiseRect(const NoiseRect& r) {
    glBegin(GL_QUADS);
    noiseVertex(r, -r.halfW, -r.halfH);
    noiseVertex(r,  r.halfW, -r.halfH);
    noiseVertex(r,  r.halfW,  r.halfH);
    noiseVertex(r, -r.halfW,  r.halfH);
    glEnd();
}

// 官方 Zone：几何取当前帧状态，不透明度按官方规则——
//   Active 恒 1.0；Disabled 只在 appearTime 时刻尚未 Active 时淡入 0.5 秒；
//   disappearTime 一到直接消失，没有淡出。
struct BlockZone {
    NoiseRect rect;
    float opacity;
    bool active;
    bool invert;
};

struct BlockFrame {
    std::vector<BlockZone> zones;
    size_t activeCount = 0;
    size_t disabledCount = 0;
    float bounds[4] = { 0.0f, 0.0f, 0.0f, 0.0f };   // 屏幕像素 left,bottom,right,top
    bool built = false;
};

static BlockFrame s_blkFrame;

static void collectBlockFrame(BlockFrame& out) {
    out.zones.clear();
    out.activeCount = 0;
    out.disabledCount = 0;
    out.built = false;

    const size_t stateCount = chartState.blockAreaStates.size();
    const size_t areaCount = chartState.currentChart.blockAreas.size();
    const size_t count = (stateCount < areaCount) ? stateCount : areaCount;
    if (count == 0) return;

    const float time = (float)chartState.chartCurrentTime;
    for (size_t i = 0; i < count; ++i) {
        const BlockArea& area = chartState.currentChart.blockAreas[i];
        const BlockAreaRenderState& st = chartState.blockAreaStates[i];
        if (time < area.appearTime || time >= area.disappearTime) continue;

        BlockZone z;
        z.rect = makeNoiseRect(area, st);
        if (z.rect.halfW <= 0.0f || z.rect.halfH <= 0.0f) continue;
        z.active = st.isActive;
        z.invert = area.isSubtract;

        const bool activeAtAppear = area.appearTime >= area.enableTime &&
                                    area.appearTime < area.disableTime;
        z.opacity = (!z.active && !activeAtAppear)
            ? fminf(fmaxf((time - area.appearTime) / 0.5f, 0.0f), 1.0f)
            : 1.0f;
        if (z.opacity <= 0.0f) continue;

        out.zones.push_back(z);
        if (z.active) ++out.activeCount;
        else ++out.disabledCount;
    }
}

// 外接框（屏幕像素）：旋转矩形取外接盒，再补位移包络 + 5 圈辉光。
// 位移最多挪动 0.0707 个归一化单位，官方 CPU 侧用 0.072 的保守包络。
static void blockFrameBounds(const BlockFrame& frame, float bounds[4]) {
    const float w2px = (float)playfieldViewportW / (orthoRight - orthoLeft);
    const float h2px = (float)windowHeight / (orthoTop - orthoBottom);
    // glScissor 用的是帧缓冲像素，演奏区被黑条收窄时要加上视口左缘偏移
    const float vpX = (float)playfieldViewportX;
    const float vpRight = vpX + (float)playfieldViewportW;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (size_t i = 0; i < frame.zones.size(); ++i) {
        const NoiseRect& r = frame.zones[i].rect;
        const float ex = fabsf(r.cosA), ey = fabsf(r.sinA);
        const float rx = r.halfW * ex + r.halfH * ey;
        const float ry = r.halfW * ey + r.halfH * ex;
        x0 = fminf(x0, r.cx - rx);
        x1 = fmaxf(x1, r.cx + rx);
        y0 = fminf(y0, r.cy - ry);
        y1 = fmaxf(y1, r.cy + ry);
    }
    // 噪域全空但 hover 触点还在渐隐时，外接框必须覆盖触点光斑。
    // x0/y0/x1/y1 在本函数内统一是【世界坐标】，末尾才一次性换算成像素。
    // 早期版本把触点先换算成像素混入，末尾又乘一次 w2px/h2px，双重换算会把
    // 区间撑到窗口边界并退化为空，导致松开后的 0.1s 渐隐被 scissor 整个裁掉。
    const float worldW = (float)(orthoRight - orthoLeft);
    const float worldH = (float)(orthoTop - orthoBottom);
    const float aspect = windowHeight > 0
        ? (float)playfieldViewportW / (float)windowHeight : 1.0f;
    for (const BlockTouchPoint& t : getBlockTouchPoints()) {
        if (t.scale <= 0.0f) continue;
        // 官方 touchRadius=0.25 是「屏幕高度比例」：UV 经 aspect 校正后，
        // 水平世界半径 = r*worldW/aspect，垂直 = r*worldH；另留 0.10 的扰动余量。
        const float r = 0.25f * t.scale + 0.10f;
        const float rx = r * fmaxf(worldW / fmaxf(aspect, 1e-3f), worldH);
        const float ry = r * worldH;
        x0 = fminf(x0, t.x - rx);
        x1 = fmaxf(x1, t.x + rx);
        y0 = fminf(y0, t.y - ry);
        y1 = fmaxf(y1, t.y + ry);
    }
    if (x1 <= x0 || y1 <= y0) {
        bounds[0] = bounds[1] = bounds[2] = bounds[3] = 0.0f;
        return;
    }
    const float padX = 0.075f * (float)playfieldViewportW + 24.0f;
    const float padY = 0.075f * (float)windowHeight + 24.0f;
    // 四个边都要夹进窗口：只夹左/下会让整块在屏外时得到反向区间（上/边为负），
    // 于是抓取失败、错误地降级成平面矩形。夹好后区间退化为空，调用方直接跳过。
    bounds[0] = fmaxf(vpX, fminf(vpRight, (x0 - orthoLeft) * w2px + vpX - padX));
    bounds[2] = fmaxf(vpX, fminf(vpRight, (x1 - orthoLeft) * w2px + vpX + padX));
    bounds[1] = fmaxf(0.0f, fminf((float)windowHeight, (y0 - orthoBottom) * h2px - padY));
    bounds[3] = fmaxf(0.0f, fminf((float)windowHeight, (y1 - orthoBottom) * h2px + padY));
}

// 一个通道的覆盖累加（官方 BlockSprite 用 blend(SrcAlpha, One) 的饱和 R8 加法）：
//   plane 位 = 1:R 2:G 4:B；mode 0=块自身透明度 1=减块固定 0.1 2=0.1*透明度
static void drawCoveragePlane(const std::vector<BlockZone>& zones, bool activeLayer,
                              int plane, int mode) {
    glColorMask((GLboolean)(plane & 1), (GLboolean)(plane & 2),
                (GLboolean)(plane & 4), GL_FALSE);
    for (size_t i = 0; i < zones.size(); ++i) {
        const BlockZone& z = zones[i];
        if (z.active != activeLayer) continue;
        if (z.invert != (mode != 0)) continue;
        const float a = (mode == 0) ? z.opacity : (mode == 1) ? 0.1f : 0.1f * z.opacity;
        glColor4f(1.0f, 1.0f, 1.0f, a);
        drawNoiseRect(z.rect);
    }
}

static void beginShaderPass(GLuint prog, GLuint fbo) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    // 掩码必须在 clear 之前就放开：glClear 同样受 glColorMask 约束
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// 遮罩构建 pass [1]-[5]。调用时矩阵是游戏 ortho；视口与帧缓冲在这里切换并还原。
static bool buildBlockMask(double clock) {
    if (s_blkFrame.built) return true;
    if (s_blkMaskFailed) return false;
    if (windowWidth <= 0 || windowHeight <= 0) return false;   // 窗口还没尺寸，下一帧再试

    const char* why = 0;
    if (!initBlockShaders())                              why = "initBlockShaders";
    else if (!loadBlockAssets())                          why = "loadBlockAssets";
    else if (!ensureBlockGrid(playfieldViewportW, windowHeight)) why = "ensureBlockGrid";
    if (why) {
        s_blkMaskFailed = true;
        std::cerr << "[BlockArea] mask pipeline failed at " << why
                  << " (win=" << windowWidth << "x" << windowHeight
                  << ", vp=" << playfieldViewportW << "), falling back to flat fill"
                  << std::endl;
        return false;
    }
    const int bw = s_blkGridW, bh = s_blkGridH;

    GLint oldViewport[4];
    glGetIntegerv(GL_VIEWPORT, oldViewport);
    GLint oldFbo = 0;
    // 调用方可能正画在 s_sceneFbo（暂停模糊）里，构建完必须还回原处
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFbo);
    glViewport(0, 0, bw, bh);

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT
                 | GL_TEXTURE_BIT | GL_CURRENT_BIT | GL_POLYGON_BIT);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_POLYGON_SMOOTH);
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);

    const std::vector<BlockZone>& zones = s_blkFrame.zones;
    const GLuint covFbo[2] = { s_blkCovAFbo, s_blkCovDFbo };
    const size_t layerCount[2] = { s_blkFrame.activeCount, s_blkFrame.disabledCount };
    for (int target = 0; target < 2; ++target) {
        glBindFramebuffer(GL_FRAMEBUFFER, covFbo[target]);
        // glClear 也受 glColorMask 影响：drawCoveragePlane 把掩码留在单个平面上，
        // 于是 CovD 只擦掉 G，R/B 逐帧累加——未激活噪域走过的地方成了擦不掉的拖尾，
        // 只有缩放窗口重建 FBO 才清得掉。
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        // 该层这一帧没有块也必须清空，否则上一帧的覆盖会留下来参与合成
        if (layerCount[target] == 0) continue;
        const bool activeLayer = (target == 0);
        drawCoveragePlane(zones, activeLayer, 1, 0);              // 叠加块
        drawCoveragePlane(zones, activeLayer, 2, 1);              // 减块（恒 0.1）
        if (!activeLayer) drawCoveragePlane(zones, false, 4, 2);  // 0.1*透明度
    }

    // [2] 合成：阈值窗口取反 + Disabled 的淡入抵消
    beginShaderPass(s_blkComposeProg, s_blkCompFbo);
    bindShaderTex(0, s_blkCovALoc, s_blkCovATex);
    bindShaderTex(1, s_blkCovDLoc, s_blkCovDTex);
    drawFullscreenQuad();

    // [3] 位移：BlockNoise1 点采样置换 compose，Disabled 的 A 保持原位
    beginShaderPass(s_blkWarpProg, s_blkBaseFbo);
    bindShaderTex(0, s_blkCompLoc, s_blkCompTex);
    bindShaderTex(1, s_blkDispLoc, s_blkDisplaceTex);
    glUniform1f(s_blkTimeLoc, (float)clock);
    drawFullscreenQuad();

    // [4][5] 逐次膨胀，边膨胀边把每一圈的 G/B 累到同一张纹理里
    double sum = 0.0;
    for (int k = 1; k <= 6; ++k) sum += pow((double)k, 2.65);
    float weights[6];
    int rings = 0;
    for (int pass = 0; pass < 6; ++pass) {
        double w = pow((double)(6 - pass), 2.65) / sum;
        if (w < 0.01) break;                    // 参考在这里 break，第 6 圈不画
        weights[rings] = (float)(floor(w * 255.0 + 0.5) / 255.0);
        ++rings;
    }
    const GLuint pingPong[2] = { s_blkH1Fbo, s_blkH2Fbo };
    const GLuint pingPongTex[2] = { s_blkH1Tex, s_blkH2Tex };
    GLuint srcTex = s_blkBaseTex;
    GLuint srcFbo = s_blkBaseFbo;
    glUseProgram(s_blkDilateProg);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUniform1i(s_blkPrevLoc, 0);
    glUniform2f(s_blkTexelLoc, 1.0f / (float)bw, 1.0f / (float)bh);
    for (int k = 0; k < rings; ++k) {
        const int dst = k & 1;
        glBindFramebuffer(GL_FRAMEBUFFER, pingPong[dst]);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        bindShaderTex(0, -1, srcTex);
        glUniform1f(s_blkWeightLoc, weights[k]);
        glUniform1f(s_blkSeedLoc, k == 0 ? 1.0f : 0.0f);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
        drawFullscreenQuad();
        srcTex = pingPongTex[dst];
        srcFbo = pingPong[dst];
    }
    glUseProgram(0);

    // 最终遮罩：R/G 靠材质里的纹素中心吸附保持硬边，B（辉光）要 LINEAR 才过渡
    s_blkMaskTex = srcTex;
    s_blkMaskFbo = srcFbo;
    glBindTexture(GL_TEXTURE_2D, s_blkMaskTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glDisable(GL_TEXTURE_2D);
    glPopAttrib();
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)oldFbo);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);

    s_blkFrame.built = true;
    return true;
}

// ============================================================
// 预热：把首次出现噪域时的一次性开销挪到加载界面
// ------------------------------------------------------------
// buildBlockMask() 是懒初始化：5 个 program 编译链接、5 张 PNG 解码上传、
// 6 个 FBO + 全屏折射快照纹理分配，外加首次执行整套遮罩 pass 时驱动的
// shader JIT / 显存提交，全都堆在"噪域刚出现的那一帧"，手机上就是明显一卡。
// 这里用空帧把这些工作提前做掉；真正演奏时首个噪域帧只剩常规 pass。
// ============================================================
void prepareBlockAreas() {
    if (s_blkMaskFailed || windowWidth <= 0 || windowHeight <= 0) return;

    if (s_blkPrepared) {
        // 预热后若窗口尺寸变了（旋屏 / 分屏），把网格重建也留在非演奏帧
        ensureBlockGrid(playfieldViewportW, windowHeight);
        return;
    }
    s_blkPrepared = true;

    const char* why = 0;
    if (!initBlockShaders())                              why = "initBlockShaders";
    else if (!loadBlockAssets())                          why = "loadBlockAssets";
    else if (!ensureBlockGrid(playfieldViewportW, windowHeight)) why = "ensureBlockGrid";
    if (why) {
        s_blkMaskFailed = true;
        std::cerr << "[BlockArea] prewarm failed at " << why
                  << " (win=" << windowWidth << "x" << windowHeight
                  << ", vp=" << playfieldViewportW << "), falling back to flat fill"
                  << std::endl;
        return;
    }

    // 空帧：不依赖谱面状态，也不会在屏幕上画出任何噪域像素
    s_blkFrame.zones.clear();
    s_blkFrame.activeCount = 0;
    s_blkFrame.disabledCount = 0;
    s_blkFrame.bounds[0] = s_blkFrame.bounds[1] = 0.0f;
    s_blkFrame.bounds[2] = s_blkFrame.bounds[3] = 0.0f;
    s_blkFrame.built = false;
    s_blkClock = glfwGetTime();
    buildBlockMask(s_blkClock);

    // glTexImage2D + glCopyTexSubImage2D 的首次调用同样会卡一帧，提前分配好
    captureNoiseScene(playfieldViewportX, 0, playfieldViewportW, windowHeight);
}

// 材质层：把遮罩画进"当前绑定的帧缓冲"（暂停模糊时是 s_sceneFbo，不是 0 号缓冲）
static void drawBlockLayer(GLuint prog, bool disabled) {
    if (s_blkMaskTex == 0) {
        static bool logged = false;
        if (!logged) { logged = true; std::cerr << "[BlockArea] drawLayer: mask texture missing" << std::endl; }
        return;
    }
    const float* b = s_blkFrame.bounds;
    const int x0 = (int)floorf(b[0]);
    const int y0 = (int)floorf(b[1]);
    const int x1 = (int)ceilf(b[2]);
    const int y1 = (int)ceilf(b[3]);
    if (x1 <= x0 || y1 <= y0) return;

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT
                 | GL_TEXTURE_BIT | GL_CURRENT_BIT | GL_SCISSOR_BIT | GL_POLYGON_BIT);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_POLYGON_SMOOTH);
    glDisable(GL_ALPHA_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    // Disabled 纯累加（它的 alpha 还要参与 Active 的 ONE_MINUS_SRC_ALPHA），
    // Active 输出已预乘
    glBlendFunc(GL_ONE, disabled ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, y0, x1 - x0, y1 - y0);

    const float clock = (float)s_blkClock;
    glUseProgram(prog);
    bindShaderTex(0, disabled ? s_blkDMasksLoc : s_blkMasksLoc, s_blkMaskTex);
    bindShaderTex(1, disabled ? s_blkDDispLoc : s_blkADispLoc, s_blkDisplaceTex);
    bindShaderTex(2, disabled ? s_blkDSparkLoc : s_blkSparkLoc, s_blkSparkTex);
    bindShaderTex(4, disabled ? s_blkDSparkDispLoc : s_blkASparkDispLoc, s_blkSparkDispTex);
    if (!disabled) {
        bindShaderTex(3, s_blkSceneLoc, s_noiseSceneTex);
        // hover：unit 5 = FD_Noise（细胞 SDF 位移），unit 6 = TouchHover（径向包络）
        bindShaderTex(5, s_blkTouchNoiseLoc, s_blkTouchNoiseTex);
        bindShaderTex(6, s_blkTouchHoverLoc, s_blkTouchHoverTex);
        glUniform4f(s_blkScreenLoc, (float)playfieldViewportW, (float)windowHeight,
                    1.0f + 1.0f / (float)playfieldViewportW,
                    1.0f + 1.0f / (float)windowHeight);

        // 被挡触点 → 演奏区 UV；scale 驱动官方 0.1s 的出现 / 渐隐
        float touchData[4 * 3] = {0.0f};
        int touchCount = 0;
        const float worldW = (float)(orthoRight - orthoLeft);
        const float worldH = (float)(orthoTop - orthoBottom);
        if (worldW > 0.0f && worldH > 0.0f) {
            for (const BlockTouchPoint& p : getBlockTouchPoints()) {
                if (touchCount >= 4) break;
                touchData[touchCount * 3 + 0] = (p.x - orthoLeft) / worldW;
                touchData[touchCount * 3 + 1] = (p.y - orthoBottom) / worldH;
                touchData[touchCount * 3 + 2] = p.scale;
                ++touchCount;
            }
        }
        glUniform1i(s_blkTouchCountLoc, touchCount);
        glUniform3fv(s_blkTouchDataLoc, 4, touchData);
        glUniform1f(s_blkTouchShineLoc,
                    (0.63f + 0.37f * (sinf((float)clock * 43.0f) * 0.5f + 0.5f)) * 2.0f);
        glUniform1f(s_blkTouchTimeLoc, (float)clock);
        glUniform1f(s_blkTouchPressLoc, hasActiveBlockedTouch() ? 1.0f : 0.0f);
        // 官方 aspect = screenSize.x/screenSize.y，用演奏区实际像素宽高比
        glUniform2f(s_blkTouchAspectLoc,
                    windowHeight > 0 ? (float)playfieldViewportW / (float)windowHeight : 1.0f,
                    1.0f);
    }
    glUniform4f(disabled ? s_blkDUnityLoc : s_blkUnityTimeLoc,
                clock / 20.0f, clock, clock * 2.0f, clock * 3.0f);
    glUniform4f(disabled ? s_blkDRtLoc : s_blkRtLoc,
                1.0f / (float)s_blkGridW, 1.0f / (float)s_blkGridH,
                (float)s_blkGridW, (float)s_blkGridH);
    glUniform3f(disabled ? s_blkDViewLoc : s_blkViewLoc,
                (float)playfieldViewportW, (float)windowHeight,
                windowHeight > 0 ? (float)playfieldViewportW / (float)windowHeight : 1.0f);

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    drawFullscreenQuad();

    glUseProgram(0);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glPopAttrib();
}

// 降级路径：官方 block_simple 的平面填充（无贴图、无遮罩），保证不会整屏空掉。
// 颜色照抄参考的降级模式；减块按普通平面画，不做 CPU 扫描线的集合判断。
static void drawBlockFallback(bool disabledLayer) {
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_POLYGON_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (size_t i = 0; i < s_blkFrame.zones.size(); ++i) {
        const BlockZone& z = s_blkFrame.zones[i];
        if (z.active == disabledLayer) continue;
        const float k = z.active ? BLOCK_SIMPLE_ALPHA_ACTIVE : BLOCK_SIMPLE_ALPHA_DISABLED;
        glColor4f(1.0f, 0.0f, 0.0f, z.opacity * k);
        drawNoiseRect(z.rect);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glPopAttrib();
}

// 本帧唯一时钟；两层谁先到谁负责收集，另一层直接复用
static void ensureBlockFrame() {
    static double collectedKey = -1.0;
    if (collectedKey == s_blkClock) return;
    collectedKey = s_blkClock;
    collectBlockFrame(s_blkFrame);
    blockFrameBounds(s_blkFrame, s_blkFrame.bounds);
}

// Disabled 层：与 Active 层一起，在游戏 UI 之后、global 特效之前绘制。
// RPE Next 的渲染顺序是「音符与判定线 → 第一层 shader → UI → 噪域 → 第二层 shader」；
// 若放在判定线之前，zOrder 为负的大面积黑线会把 Disabled 噪域整块盖住。
void renderBlockAreasDisabled() {
    s_blkClock = glfwGetTime();
    if (chartState.blockAreaStates.empty() ||
        chartState.currentChart.blockAreas.empty()) {
        return;
    }
    ensureBlockFrame();
    if (s_blkFrame.disabledCount == 0) return;
    if (!buildBlockMask(s_blkClock)) {
        drawBlockFallback(true);
        return;
    }
    drawBlockLayer(s_blkDisabledProg, true);
}

// Active 层：官方在所有音符/HUD 之后画，折射快照必须赶在任何噪域像素落盘之前抓
void renderBlockAreas() {
    if (s_blkClock < 0.0) s_blkClock = glfwGetTime();
    if (chartState.blockAreaStates.empty() ||
        chartState.currentChart.blockAreas.empty()) {
        return;
    }
    ensureBlockFrame();
    // 即使没有 Active 噪域，hover 触点也要能独立绘制（松开后的渐隐段）
    const bool hasTouches = !getBlockTouchPoints().empty();
    if (s_blkFrame.activeCount == 0 && !hasTouches) return;
    if (!buildBlockMask(s_blkClock)) {
        drawBlockFallback(false);
        return;
    }

    const float* b = s_blkFrame.bounds;
    const int x0 = (int)floorf(b[0]);
    const int y0 = (int)floorf(b[1]);
    const int x1 = (int)ceilf(b[2]);
    const int y1 = (int)ceilf(b[3]);
    // 整块噪域都在屏外：本来就没有像素要落，直接跳过（不是降级）
    if (x1 <= x0 || y1 <= y0) return;
    // 折射把采样点最多推出 0.106 个归一化单位，远超外接框的补偿量：只刷新框内
    // 会让框外纹素停留在上一帧的抓取上，未激活噪域的旧像素就成了拖尾残影。
    if (!captureNoiseScene(playfieldViewportX, 0,
                           playfieldViewportW, windowHeight)) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "step=capture bounds=[%.1f,%.1f,%.1f,%.1f] win=%dx%d px=[%d,%d,%d,%d]\n",
                 b[0], b[1], b[2], b[3], windowWidth, windowHeight, x0, y0, x1, y1);
        drawBlockFallback(false);
        return;
    }
    drawBlockLayer(s_blkActiveProg, false);
}

// ============================================================
// 资源释放：由 render.cpp 的 cleanupBackgroundBlur() 调用
// ============================================================

void cleanupBlockAreas() {
    if (s_noiseSceneTex != 0) { glDeleteTextures(1, &s_noiseSceneTex); s_noiseSceneTex = 0; }
    s_noiseSceneTexW = s_noiseSceneTexH = 0;

    deleteFbo(s_blkCovAFbo, s_blkCovATex);
    deleteFbo(s_blkCovDFbo, s_blkCovDTex);
    deleteFbo(s_blkCompFbo, s_blkCompTex);
    deleteFbo(s_blkBaseFbo, s_blkBaseTex);
    deleteFbo(s_blkH1Fbo, s_blkH1Tex);
    deleteFbo(s_blkH2Fbo, s_blkH2Tex);
    s_blkGridW = s_blkGridH = 0;
    if (s_blkComposeProg) { glDeleteProgram(s_blkComposeProg); s_blkComposeProg = 0; }
    if (s_blkWarpProg)    { glDeleteProgram(s_blkWarpProg);    s_blkWarpProg = 0; }
    if (s_blkDilateProg)  { glDeleteProgram(s_blkDilateProg);  s_blkDilateProg = 0; }
    if (s_blkActiveProg)  { glDeleteProgram(s_blkActiveProg);  s_blkActiveProg = 0; }
    if (s_blkDisabledProg){ glDeleteProgram(s_blkDisabledProg);s_blkDisabledProg = 0; }

    // 最终遮罩是 ping-pong 的别名，上面已随 H1/H2 释放，这里只断句柄
    s_blkMaskTex = 0;
    s_blkMaskFbo = 0;
    // 回退时 hover 纹理与 s_blkDisplaceTex 是同一句柄，只删一次；
    // 这里必须在 s_blkDisplaceTex 被置 0 之前比较
    if (s_blkTouchNoiseTex != 0 && s_blkTouchNoiseTex != s_blkDisplaceTex) {
        glDeleteTextures(1, &s_blkTouchNoiseTex);
    }
    s_blkTouchNoiseTex = 0;
    // TouchHover 回退时同样可能与 s_blkDisplaceTex 同句柄，必须在置 0 前比较
    if (s_blkTouchHoverTex != 0 && s_blkTouchHoverTex != s_blkDisplaceTex) {
        glDeleteTextures(1, &s_blkTouchHoverTex);
    }
    s_blkTouchHoverTex = 0;
    if (s_blkDisplaceTex != 0) { glDeleteTextures(1, &s_blkDisplaceTex); s_blkDisplaceTex = 0; }
    if (s_blkSparkTex != 0)    { glDeleteTextures(1, &s_blkSparkTex);    s_blkSparkTex = 0; }
    if (s_blkSparkDispTex != 0) { glDeleteTextures(1, &s_blkSparkDispTex); s_blkSparkDispTex = 0; }
    s_blkAssetsTried = false;
    s_blkMaskFailed = false;
    s_blkPrepared = false;
    s_blkAssetViaExeDir = false;
    s_blkClock = -1.0;
    s_blkTouchCountLoc = s_blkTouchDataLoc = -1;
    s_blkTouchShineLoc = s_blkTouchTimeLoc = s_blkTouchAspectLoc = -1;
    s_blkTouchPressLoc = -1;
    s_blkTouchNoiseLoc = -1;
    s_blkTouchHoverLoc = -1;
}
