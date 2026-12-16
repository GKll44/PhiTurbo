// ============================================================
// 固定管线兼容层实现
//   把 glBegin/glVertex/矩阵栈/客户端数组翻译成：
//     [顶点批处理] -> 单个着色器 + STREAM_DRAW 顶点缓冲 -> glDrawArrays
//   所有状态改动（绑定纹理、混合、掩码、视口…）都先 flush 旧批次，
//   因此绘制顺序与原生即时模式完全一致。
// ============================================================

#define PHI_GL_FF_IMPL 1
#include "gl_ff.h"

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cctype>
#include <string>
#include <vector>
#include <map>
#include <array>

// ============================================================
// 4x4 矩阵（列主序，与 OpenGL 一致）
// ============================================================

namespace {

typedef float Mat4[16];

void matIdentity(Mat4 m) {
    for (int i = 0; i < 16; ++i) m[i] = 0.0f;
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

// out = a * b
void matMul(Mat4 out, const Mat4 a, const Mat4 b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] =
                a[0 * 4 + row] * b[c * 4 + 0] +
                a[1 * 4 + row] * b[c * 4 + 1] +
                a[2 * 4 + row] * b[c * 4 + 2] +
                a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    memcpy(out, r, sizeof(r));
}

void matOrtho(Mat4 m, double l, double r, double b, double t, double n, double f) {
    matIdentity(m);
    const double rl = (r - l) != 0.0 ? (r - l) : 1.0;
    const double tb = (t - b) != 0.0 ? (t - b) : 1.0;
    const double fn = (f - n) != 0.0 ? (f - n) : 1.0;
    m[0]  = (float)(2.0 / rl);
    m[5]  = (float)(2.0 / tb);
    m[10] = (float)(-2.0 / fn);
    m[12] = (float)(-(r + l) / rl);
    m[13] = (float)(-(t + b) / tb);
    m[14] = (float)(-(f + n) / fn);
    m[15] = 1.0f;
}

void matTranslate(Mat4 m, float x, float y, float z) {
    Mat4 t; matIdentity(t);
    t[12] = x; t[13] = y; t[14] = z;
    matMul(m, m, t);
}

void matScale(Mat4 m, float x, float y, float z) {
    Mat4 s; matIdentity(s);
    s[0] = x; s[5] = y; s[10] = z;
    matMul(m, m, s);
}

void matRotateZ(Mat4 m, float deg) {
    const float rad = deg * 3.14159265358979323846f / 180.0f;
    const float c = cosf(rad), s = sinf(rad);
    Mat4 r; matIdentity(r);
    r[0] = c;  r[1] = s;
    r[4] = -s; r[5] = c;
    matMul(m, m, r);
}

// ============================================================
// 顶点与批次
// ============================================================

struct V {
    float x, y;                 // NDC
    float u, v;
    unsigned char r, g, b, a;
    float size;                 // 点精灵尺寸（像素）
};

std::vector<V> g_batch;         // 已三角化，等待提交
std::vector<V> g_prim;          // 当前 glBegin..glEnd 的图元顶点

bool   g_inBegin  = false;
GLenum g_primMode = GL_QUADS;

float  g_color[4] = {1, 1, 1, 1};
float  g_uv[2]    = {0, 0};

Mat4   g_proj, g_model;
std::vector<std::array<float, 16>> g_projStack, g_modelStack;
GLenum g_matMode = GL_MODELVIEW;

// 批次环境（决定能不能合并）
GLuint g_tex        = 0;
bool   g_texEnabled = false;
GLuint g_curProgram = 0;
bool   g_batchPoints = false;
bool   g_batchUseTex = false;
GLuint g_batchTex    = 0;
GLuint g_batchProgram = 0;

// 客户端数组
struct ClientArrays {
    bool   vertex = false, tex = false, color = false;
    GLint  vSize = 2, tSize = 2, cSize = 4;
    GLenum vType = GL_FLOAT, tType = GL_FLOAT, cType = GL_FLOAT;
    GLsizei vStride = 0, tStride = 0, cStride = 0;
    const void* vPtr = nullptr;
    const void* tPtr = nullptr;
    const void* cPtr = nullptr;
};
ClientArrays g_cs;

// 阴影状态
struct ShadowState {
    bool blend = false, tex2d = false, scissor = false, stencil = false;
    bool depth = false, multisample = false, lineSmooth = false, polySmooth = false;
    GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLboolean depthMask = GL_TRUE;
    GLuint stencilWriteMask = 0xFFu;
    GLenum stencilFunc = GL_ALWAYS;
    GLint  stencilRef = 0;
    GLuint stencilValueMask = 0xFFu;
    GLenum stencilSfail = GL_KEEP, stencilDpfail = GL_KEEP, stencilDppass = GL_KEEP;
    GLenum blendSrc = GL_ONE, blendDst = GL_ZERO;
    GLenum depthFunc = GL_LESS;
    GLfloat lineWidth = 1.0f, pointSize = 1.0f;
    GLint viewport[4] = {0, 0, 1, 1};
    GLint scissorBox[4] = {0, 0, 1, 1};
};
ShadowState g_st;

// GL_PUSHATTRIB 保存栈
struct AttribSnapshot {
    ShadowState st;
    GLenum matMode;
    Mat4 proj, model;
    float color[4];
    float uv[2];
};
std::vector<AttribSnapshot> g_attribStack;

// 纹理尺寸登记（glGetTexImage 需要知道尺寸）
struct TexInfo { GLsizei w = 0, h = 0; };
std::map<GLuint, TexInfo> g_texInfo;
GLuint g_texUnit0 = 0;          // GL_TEXTURE0 上绑定的纹理（FF 绘制只认这个）

// FF 着色器
GLuint g_ffProg = 0;
GLuint g_vbo = 0;
GLuint g_vao = 0;               // 仅桌面 core profile 用
GLint  g_locUseTex = -1, g_locTex = -1, g_locPointMode = -1;

// 每个程序里的属性槽位缓存
struct AttrLocs { GLint pos = -1, uv = -1, color = -1, size = -1, mvp = -1; };
std::map<GLuint, AttrLocs> g_attrCache;

long long g_drawCalls = 0, g_vertCount = 0;

void flushBatch();

// ------------------------------------------------------------
// 着色器工具
// ------------------------------------------------------------

GLuint compileStage(GLenum type, const char* src, const char* label) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {0};
        glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        fprintf(stderr, "[glFF] %s shader compile failed:\n%s\n--- source ---\n%s\n", label, log, src);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

bool buildFFProgram() {
    // 顶点已经是 NDC，着色器只负责透传 + 点尺寸
    static const char* VS =
#if PHI_GL_ES
        "#version 300 es\n"
        "precision highp float;\n"
        "in vec2 aPos;\n"
        "in vec2 aUV;\n"
        "in vec4 aColor;\n"
        "in float aPointSize;\n"
        "out vec2 vUV;\n"
        "out vec4 vColor;\n"
        "void main() {\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "    gl_PointSize = aPointSize;\n"
        "    vUV = aUV;\n"
        "    vColor = aColor;\n"
        "}\n";
    static const char* FS =
        "#version 300 es\n"
        "precision highp float;\n"
        "in vec2 vUV;\n"
        "in vec4 vColor;\n"
        "uniform sampler2D uTex;\n"
        "uniform float uUseTex;\n"
        "uniform float uPointMode;\n"
        "out vec4 oColor;\n"
        "void main() {\n"
        "    vec2 uv = (uPointMode > 0.5) ? gl_PointCoord : vUV;\n"
        "    vec4 t = (uUseTex > 0.5) ? texture(uTex, uv) : vec4(1.0);\n"
        "    oColor = vColor * t;\n"
        "}\n";
#else
        "#version 330 core\n"
        "in vec2 aPos;\n"
        "in vec2 aUV;\n"
        "in vec4 aColor;\n"
        "in float aPointSize;\n"
        "out vec2 vUV;\n"
        "out vec4 vColor;\n"
        "void main() {\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "    gl_PointSize = aPointSize;\n"
        "    vUV = aUV;\n"
        "    vColor = aColor;\n"
        "}\n";
    static const char* FS =
        "#version 330 core\n"
        "in vec2 vUV;\n"
        "in vec4 vColor;\n"
        "uniform sampler2D uTex;\n"
        "uniform float uUseTex;\n"
        "uniform float uPointMode;\n"
        "out vec4 oColor;\n"
        "void main() {\n"
        "    vec2 uv = (uPointMode > 0.5) ? gl_PointCoord : vUV;\n"
        "    vec4 t = (uUseTex > 0.5) ? texture(uTex, uv) : vec4(1.0);\n"
        "    oColor = vColor * t;\n"
        "}\n";
#endif

    GLuint vs = compileStage(GL_VERTEX_SHADER, VS, "ff-vs");
    GLuint fs = compileStage(GL_FRAGMENT_SHADER, FS, "ff-fs");
    if (!vs || !fs) return false;

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, PHI_ATTR_POS,   PHI_ATTR_POS_NAME);
    glBindAttribLocation(prog, PHI_ATTR_UV,    PHI_ATTR_UV_NAME);
    glBindAttribLocation(prog, PHI_ATTR_COLOR, PHI_ATTR_COLOR_NAME);
    glBindAttribLocation(prog, PHI_ATTR_SIZE,  PHI_ATTR_SIZE_NAME);
    glLinkProgram(prog);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[2048] = {0};
        glGetProgramInfoLog(prog, sizeof(log) - 1, nullptr, log);
        fprintf(stderr, "[glFF] link failed: %s\n", log);
        glDeleteProgram(prog);
        return false;
    }

    g_ffProg = prog;
    g_locTex       = glGetUniformLocation(prog, "uTex");
    g_locUseTex    = glGetUniformLocation(prog, "uUseTex");
    g_locPointMode = glGetUniformLocation(prog, "uPointMode");
    return true;
}

AttrLocs queryAttrs(GLuint prog) {
    auto it = g_attrCache.find(prog);
    if (it != g_attrCache.end()) return it->second;
    AttrLocs a;
    a.pos   = glGetAttribLocation(prog, PHI_ATTR_POS_NAME);
    a.uv    = glGetAttribLocation(prog, PHI_ATTR_UV_NAME);
    a.color = glGetAttribLocation(prog, PHI_ATTR_COLOR_NAME);
    a.size  = glGetAttribLocation(prog, PHI_ATTR_SIZE_NAME);
    a.mvp   = glGetUniformLocation(prog, "uPhiMVP");
    g_attrCache[prog] = a;
    return a;
}

// ------------------------------------------------------------
// 顶点提交与图元装配
// ------------------------------------------------------------

void pushVertex(float x, float y, float z, float u, float v) {
    Mat4 m;
    matMul(m, g_proj, g_model);

    const float cx = m[0] * x + m[4] * y + m[8]  * z + m[12];
    const float cy = m[1] * x + m[5] * y + m[9]  * z + m[13];
    const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];

    V vert;
    if (cw != 0.0f && cw != 1.0f) {
        vert.x = cx / cw;
        vert.y = cy / cw;
    } else {
        vert.x = cx;
        vert.y = cy;
    }
    vert.u = u;
    vert.v = v;
    vert.r = (unsigned char)(g_color[0] * 255.0f + 0.5f);
    vert.g = (unsigned char)(g_color[1] * 255.0f + 0.5f);
    vert.b = (unsigned char)(g_color[2] * 255.0f + 0.5f);
    vert.a = (unsigned char)(g_color[3] * 255.0f + 0.5f);
    vert.size = g_st.pointSize;
    g_prim.push_back(vert);
}

// 把 g_prim 按图元模式展开成三角形写进 g_batch
void assemble(bool points) {
    const size_t n = g_prim.size();
    if (n == 0) return;

    // 批次环境变了就要先落盘
    if ((g_batchProgram != (g_curProgram ? g_curProgram : g_ffProg)) ||
        (g_batchTex != g_texUnit0) || (g_batchUseTex != (g_texEnabled && g_texUnit0 != 0)) ||
        (g_batchPoints != points)) {
        flushBatch();
        g_batchProgram = g_curProgram ? g_curProgram : g_ffProg;
        g_batchTex     = g_texUnit0;
        g_batchUseTex  = g_texEnabled && g_texUnit0 != 0;
        g_batchPoints  = points;
    }

    if (points) {
        g_batch.insert(g_batch.end(), g_prim.begin(), g_prim.end());
        g_vertCount += (long long)n;
        g_prim.clear();
        return;
    }

    switch (g_primMode) {
        case GL_QUADS:
            for (size_t i = 0; i + 3 < n; i += 4) {
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 1]);
                g_batch.push_back(g_prim[i + 2]);
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 2]);
                g_batch.push_back(g_prim[i + 3]);
            }
            break;
        case GL_QUAD_STRIP:
            for (size_t i = 0; i + 3 < n; i += 2) {
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 1]);
                g_batch.push_back(g_prim[i + 2]);
                g_batch.push_back(g_prim[i + 1]);
                g_batch.push_back(g_prim[i + 3]);
                g_batch.push_back(g_prim[i + 2]);
            }
            break;
        case GL_TRIANGLE_STRIP:
            for (size_t i = 0; i + 2 < n; ++i) {
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 1]);
                g_batch.push_back(g_prim[i + 2]);
            }
            break;
        case GL_TRIANGLE_FAN:
            for (size_t i = 1; i + 1 < n; ++i) {
                g_batch.push_back(g_prim[0]);
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 1]);
            }
            break;
        case GL_POLYGON:
            for (size_t i = 1; i + 1 < n; ++i) {
                g_batch.push_back(g_prim[0]);
                g_batch.push_back(g_prim[i]);
                g_batch.push_back(g_prim[i + 1]);
            }
            break;
        case GL_TRIANGLES:
        default:
            g_batch.insert(g_batch.end(), g_prim.begin(), g_prim.end());
            break;
    }
    g_vertCount += (long long)n;
    g_prim.clear();
}

// ------------------------------------------------------------
// 提交
// ------------------------------------------------------------

void flushBatch() {
    if (g_batch.empty()) return;

    GLuint prog = g_batchProgram ? g_batchProgram : g_ffProg;
    if (prog == 0) { g_batch.clear(); return; }

    GLint prevUnit = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevUnit);

#if !PHI_GL_ES
    glBindVertexArray(g_vao);
#endif

    glUseProgram(prog);

    const AttrLocs attrs = queryAttrs(prog);

    const bool isFF = (prog == g_ffProg);
    if (!isFF && attrs.mvp >= 0) {
        Mat4 mvp;
        matMul(mvp, g_proj, g_model);
        glUniformMatrix4fv(attrs.mvp, 1, GL_FALSE, mvp);
    }
    if (isFF) {
        glUniform1f(g_locUseTex, g_batchUseTex ? 1.0f : 0.0f);
        glUniform1f(g_locPointMode, g_batchPoints ? 1.0f : 0.0f);
        if (g_batchUseTex) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, g_batchTex);
            if (g_locTex >= 0) glUniform1i(g_locTex, 0);
        }
    }

    if (g_vbo == 0) glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)(g_batch.size() * sizeof(V)),
                 g_batch.data(), GL_STREAM_DRAW);

    const AttrLocs a = attrs;
    const GLsizei stride = (GLsizei)sizeof(V);

    if (a.pos >= 0) {
        glEnableVertexAttribArray((GLuint)a.pos);
        glVertexAttribPointer((GLuint)a.pos, 2, GL_FLOAT, GL_FALSE, stride,
                              (const void*)offsetof(V, x));
    }
    if (a.uv >= 0) {
        glEnableVertexAttribArray((GLuint)a.uv);
        glVertexAttribPointer((GLuint)a.uv, 2, GL_FLOAT, GL_FALSE, stride,
                              (const void*)offsetof(V, u));
    }
    if (a.color >= 0) {
        glEnableVertexAttribArray((GLuint)a.color);
        glVertexAttribPointer((GLuint)a.color, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
                              (const void*)offsetof(V, r));
    }
    if (a.size >= 0) {
        glEnableVertexAttribArray((GLuint)a.size);
        glVertexAttribPointer((GLuint)a.size, 1, GL_FLOAT, GL_FALSE, stride,
                              (const void*)offsetof(V, size));
    }

    glDrawArrays(g_batchPoints ? GL_POINTS : GL_TRIANGLES, 0, (GLsizei)g_batch.size());
    ++g_drawCalls;

    if (a.pos >= 0)   glDisableVertexAttribArray((GLuint)a.pos);
    if (a.uv >= 0)    glDisableVertexAttribArray((GLuint)a.uv);
    if (a.color >= 0) glDisableVertexAttribArray((GLuint)a.color);
    if (a.size >= 0)  glDisableVertexAttribArray((GLuint)a.size);

    glActiveTexture((GLenum)prevUnit);

    g_batch.clear();
    g_batchProgram = 0;
}

// 状态类调用统一入口：先落盘再改真状态
void beforeStateChange() {
    if (g_inBegin) return;   // begin/end 之间不会改状态，防御性处理
    flushBatch();
}

}  // namespace

// ============================================================
// 生命周期
// ============================================================

bool phiGLInit() {
    matIdentity(g_proj);
    matIdentity(g_model);

    // 排查渲染差异时先看这段：驱动/GL 版本/着色器版本
    fprintf(stderr, "[glFF] vendor   : %s\n", (const char*)glGetString(GL_VENDOR));
    fprintf(stderr, "[glFF] renderer : %s\n", (const char*)glGetString(GL_RENDERER));
    fprintf(stderr, "[glFF] version  : %s\n", (const char*)glGetString(GL_VERSION));
    fprintf(stderr, "[glFF] glsl     : %s\n", (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    fprintf(stderr, "[glFF] samples  : %d\n", samples);

    if (!buildFFProgram()) return false;

    glGenBuffers(1, &g_vbo);

#if !PHI_GL_ES
    // 桌面 core profile 必须绑定 VAO 才能设置/使用顶点属性数组。
    // 全程只用一个 VAO：FF 批处理和自写着色器都往它上面挂属性。
    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
#endif
    return true;
}

void phiGLShutdown() {
    flushBatch();
    if (g_vbo) { glDeleteBuffers(1, &g_vbo); g_vbo = 0; }
    if (g_ffProg) { glDeleteProgram(g_ffProg); g_ffProg = 0; }
    g_attrCache.clear();
    g_texInfo.clear();
}

void phiGLFrameEnd() {
    flushBatch();
}

void phiGLLogStats() {
    fprintf(stderr, "[glFF] draws=%lld verts=%lld\n", g_drawCalls, g_vertCount);
    g_drawCalls = 0;
    g_vertCount = 0;
}

bool phiGLHasAnisotropy() {
    return phiGLMaxAnisotropy() > 1.0f;
}

float phiGLMaxAnisotropy() {
    static float cached = -1.0f;
    if (cached >= 0.0f) return cached;
    cached = 1.0f;
    float maxA = 1.0f;
    while (glGetError() != GL_NO_ERROR) {}
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxA);
    if (glGetError() == GL_NO_ERROR && maxA > 1.0f) cached = maxA > 16.0f ? 16.0f : maxA;
    return cached;
}

bool phiGLHasMipmap() { return true; }

// ============================================================
// 着色器源码适配：#version 120 -> GLSL ES 3.00 / GLSL 330 core
// ============================================================

namespace {

void replaceAll(std::string& s, const char* from, const char* to) {
    const size_t n = strlen(from);
    if (n == 0) return;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, n, to);
        pos += strlen(to);
    }
}

bool contains(const std::string& s, const char* what) {
    return s.find(what) != std::string::npos;
}

// 源码里是否已经显式声明了 name（声明行以 attribute / in / uniform 开头）。
// 只认声明行，避免把 vec4(aPos, ...) 这种「使用」误判成声明。
bool hasExplicitDecl(const std::string& src, const char* name) {
    const size_t nameLen = strlen(name);
    size_t pos = 0;
    while ((pos = src.find(name, pos)) != std::string::npos) {
        const size_t end = pos + nameLen;
        const bool leftBoundary = (pos == 0) ||
            !(isalnum((unsigned char)src[pos - 1]) || src[pos - 1] == '_');
        const bool rightBoundary = (end >= src.size()) ||
            !(isalnum((unsigned char)src[end]) || src[end] == '_');
        if (leftBoundary && rightBoundary) {
            size_t lineStart = src.rfind('\n', pos);
            lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;
            const std::string head = src.substr(lineStart, pos - lineStart);
            const size_t kw = head.find_first_not_of(" \t");
            if (kw != std::string::npos) {
                const std::string kwText = head.substr(kw);
                if (kwText.rfind("attribute", 0) == 0 ||
                    kwText.rfind("in ", 0) == 0 ||
                    kwText.rfind("uniform", 0) == 0) return true;
            }
        }
        pos = end;
    }
    return false;
}

}  // namespace

const char* phiGLAdaptShader(const char* src, GLenum type) {
    static std::string out;
    out.clear();

    std::string body = src ? src : "";
    const std::string original = body;

    // 去掉原有的 #version 行（连同换行）
    size_t vpos = body.find("#version");
    if (vpos != std::string::npos) {
        size_t eol = body.find('\n', vpos);
        body.erase(vpos, (eol == std::string::npos) ? std::string::npos : eol - vpos + 1);
    }

    const bool isVertex = (type == GL_VERTEX_SHADER);

    // 旧内置变量 -> 兼容层属性
    replaceAll(body, "gl_MultiTexCoord0", "vec4(aUV, 0.0, 1.0)");
    replaceAll(body, "gl_TexCoord[0]", "vec4(aUV, 0.0, 1.0)");
    replaceAll(body, "gl_Vertex", "vec4(aPos, 0.0, 1.0)");
    replaceAll(body, "gl_Color", "aColor");
    replaceAll(body, "gl_ModelViewProjectionMatrix", "uPhiMVP");
    replaceAll(body, "gl_ModelViewMatrix", "uPhiMVP");
    replaceAll(body, "texture2D(", "texture(");
    replaceAll(body, "attribute ", "in ");
    replaceAll(body, "varying ", isVertex ? "out " : "in ");
    replaceAll(body, "gl_FragColor", "phiFragColor");

#if PHI_GL_ES
    out += "#version 300 es\n";
    out += "precision highp float;\n";
    out += "precision highp int;\n";
#else
    out += "#version 330 core\n";
#endif

    if (isVertex) {
        // 必须以「改写前的源码是否显式声明」为准。改写后 body 里必然出现
        // aPos/aUV（gl_Vertex、gl_MultiTexCoord0 被替换成它们），用
        // contains(body, ...) 判断会永远跳过补声明，编译器就报
        // undefined variable "aPos"/"aUV"（噪域、暂停模糊全栽在这里）。
        if (!hasExplicitDecl(original, "aPos"))       out += "in vec2 aPos;\n";
        if (!hasExplicitDecl(original, "aUV"))        out += "in vec2 aUV;\n";
        if (!hasExplicitDecl(original, "aColor"))     out += "in vec4 aColor;\n";
        if (!hasExplicitDecl(original, "aPointSize")) out += "in float aPointSize;\n";
        if (contains(body, "uPhiMVP") &&
            !hasExplicitDecl(original, "uPhiMVP")) out += "uniform mat4 uPhiMVP;\n";
    } else {
        if (contains(body, "phiFragColor")) out += "out vec4 phiFragColor;\n";
    }

    out += body;
    return out.c_str();
}

// ============================================================
// 即时模式接口
// ============================================================

void phiGLEnd();   // phiGLBegin 内部要用

void phiGLBegin(GLenum mode) {
    if (g_inBegin) phiGLEnd();
    g_inBegin  = true;
    g_primMode = mode;
    g_prim.clear();
}

void phiGLEnd() {
    if (!g_inBegin) return;
    g_inBegin = false;
    assemble(g_primMode == GL_POINTS);
}

void phiGLVertex2f(GLfloat x, GLfloat y) { pushVertex(x, y, 0.0f, g_uv[0], g_uv[1]); }
void phiGLVertex3f(GLfloat x, GLfloat y, GLfloat z) { pushVertex(x, y, z, g_uv[0], g_uv[1]); }

void phiGLColor3f(GLfloat r, GLfloat g, GLfloat b) {
    g_color[0] = r; g_color[1] = g; g_color[2] = b; g_color[3] = 1.0f;
}
void phiGLColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    g_color[0] = r; g_color[1] = g; g_color[2] = b; g_color[3] = a;
}
void phiGLColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    g_color[0] = r / 255.0f; g_color[1] = g / 255.0f;
    g_color[2] = b / 255.0f; g_color[3] = a / 255.0f;
}

void phiGLTexCoord2f(GLfloat u, GLfloat v) { g_uv[0] = u; g_uv[1] = v; }

// ------------------------------------------------------------
// 矩阵
// ------------------------------------------------------------

void phiGLMatrixMode(GLenum mode) {
    if (mode == GL_PROJECTION || mode == GL_MODELVIEW) g_matMode = mode;
}

void phiGLLoadIdentity() {
    if (g_matMode == GL_PROJECTION) matIdentity(g_proj);
    else                            matIdentity(g_model);
}

void phiGLOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f) {
    Mat4 m; matOrtho(m, l, r, b, t, n, f);
    if (g_matMode == GL_PROJECTION) matMul(g_proj, g_proj, m);
    else                            matMul(g_model, g_model, m);
}

void phiGLPushMatrix() {
    std::array<float, 16> snapshot;
    if (g_matMode == GL_PROJECTION) {
        memcpy(snapshot.data(), g_proj, sizeof(Mat4));
        g_projStack.push_back(snapshot);
    } else {
        memcpy(snapshot.data(), g_model, sizeof(Mat4));
        g_modelStack.push_back(snapshot);
    }
}

void phiGLPopMatrix() {
    if (g_matMode == GL_PROJECTION) {
        if (!g_projStack.empty()) { memcpy(g_proj, g_projStack.back().data(), sizeof(Mat4)); g_projStack.pop_back(); }
    } else {
        if (!g_modelStack.empty()) { memcpy(g_model, g_modelStack.back().data(), sizeof(Mat4)); g_modelStack.pop_back(); }
    }
}

void phiGLTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    if (g_matMode == GL_PROJECTION) matTranslate(g_proj, x, y, z);
    else                            matTranslate(g_model, x, y, z);
}

void phiGLScalef(GLfloat x, GLfloat y, GLfloat z) {
    if (g_matMode == GL_PROJECTION) matScale(g_proj, x, y, z);
    else                            matScale(g_model, x, y, z);
}

void phiGLRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    (void)x; (void)y; (void)z;   // 项目只用到绕 Z 轴
    if (g_matMode == GL_PROJECTION) matRotateZ(g_proj, angle);
    else                            matRotateZ(g_model, angle);
}

// ------------------------------------------------------------
// 开关
// ------------------------------------------------------------

void phiGLEnable(GLenum cap) {
    beforeStateChange();
    switch (cap) {
        case GL_BLEND:        g_st.blend = true; glEnable(GL_BLEND); break;
        case GL_TEXTURE_2D:   g_st.tex2d = true; g_texEnabled = true; break;
        case GL_SCISSOR_TEST: g_st.scissor = true; glEnable(GL_SCISSOR_TEST); break;
        case GL_STENCIL_TEST: g_st.stencil = true; glEnable(GL_STENCIL_TEST); break;
        case GL_DEPTH_TEST:   g_st.depth = true; glEnable(GL_DEPTH_TEST); break;
        case GL_MULTISAMPLE:  g_st.multisample = true; break;
        case GL_LINE_SMOOTH:  g_st.lineSmooth = true; break;
        case GL_POLYGON_SMOOTH: g_st.polySmooth = true; break;
        case GL_ALPHA_TEST:   break;    // FF shader 里没有 alpha test，直接忽略
        case GL_POINT_SPRITE: break;   // core profile / GLES3 里已由 gl_PointCoord 取代
        case GL_VERTEX_PROGRAM_POINT_SIZE:
#if !PHI_GL_ES
            // 不打开这个，gl_PointSize 会被忽略 → 点精灵退化成 1 像素
            glEnable(GL_PROGRAM_POINT_SIZE);
#endif
            break;
        default: break;
    }
}

void phiGLDisable(GLenum cap) {
    beforeStateChange();
    switch (cap) {
        case GL_BLEND:        g_st.blend = false; glDisable(GL_BLEND); break;
        case GL_TEXTURE_2D:   g_st.tex2d = false; g_texEnabled = false; break;
        case GL_SCISSOR_TEST: g_st.scissor = false; glDisable(GL_SCISSOR_TEST); break;
        case GL_STENCIL_TEST: g_st.stencil = false; glDisable(GL_STENCIL_TEST); break;
        case GL_DEPTH_TEST:   g_st.depth = false; glDisable(GL_DEPTH_TEST); break;
        case GL_MULTISAMPLE:  g_st.multisample = false; break;
        case GL_LINE_SMOOTH:  g_st.lineSmooth = false; break;
        case GL_POLYGON_SMOOTH: g_st.polySmooth = false; break;
        case GL_ALPHA_TEST:   break;
        case GL_POINT_SPRITE: break;
        case GL_VERTEX_PROGRAM_POINT_SIZE:
#if !PHI_GL_ES
            glDisable(GL_PROGRAM_POINT_SIZE);
#endif
            break;
        default: break;
    }
}

GLboolean phiGLIsEnabled(GLenum cap) {
    switch (cap) {
        case GL_BLEND:        return g_st.blend ? GL_TRUE : GL_FALSE;
        case GL_TEXTURE_2D:   return g_st.tex2d ? GL_TRUE : GL_FALSE;
        case GL_SCISSOR_TEST: return g_st.scissor ? GL_TRUE : GL_FALSE;
        case GL_STENCIL_TEST: return g_st.stencil ? GL_TRUE : GL_FALSE;
        case GL_DEPTH_TEST:   return g_st.depth ? GL_TRUE : GL_FALSE;
        default:              return GL_FALSE;
    }
}

// ------------------------------------------------------------
// 客户端数组
// ------------------------------------------------------------

void phiGLEnableClientState(GLenum array) {
    switch (array) {
        case GL_VERTEX_ARRAY:        g_cs.vertex = true; break;
        case GL_TEXTURE_COORD_ARRAY: g_cs.tex = true; break;
        case GL_COLOR_ARRAY:         g_cs.color = true; break;
        default: break;
    }
}

void phiGLDisableClientState(GLenum array) {
    switch (array) {
        case GL_VERTEX_ARRAY:        g_cs.vertex = false; g_cs.vPtr = nullptr; break;
        case GL_TEXTURE_COORD_ARRAY: g_cs.tex = false; g_cs.tPtr = nullptr; break;
        case GL_COLOR_ARRAY:         g_cs.color = false; g_cs.cPtr = nullptr; break;
        default: break;
    }
}

void phiGLVertexPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    g_cs.vSize = size; g_cs.vType = type; g_cs.vStride = stride; g_cs.vPtr = ptr;
}

void phiGLTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    g_cs.tSize = size; g_cs.tType = type; g_cs.tStride = stride; g_cs.tPtr = ptr;
}

void phiGLColorPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    g_cs.cSize = size; g_cs.cType = type; g_cs.cStride = stride; g_cs.cPtr = ptr;
}

namespace {

void readFloats(const void* base, GLint idx, const void* ptr, GLsizei stride,
                GLenum type, GLint size, float* out) {
    if (!ptr) { for (int i = 0; i < size; ++i) out[i] = 0.0f; return; }
    size_t step = (size_t)(stride ? stride : (GLsizei)(size * ((type == GL_FLOAT) ? 4 : 1)));
    const unsigned char* p = (const unsigned char*)ptr + step * (size_t)idx;
    if (type == GL_FLOAT) {
        const float* f = (const float*)p;
        for (int i = 0; i < size; ++i) out[i] = f[i];
    } else if (type == GL_UNSIGNED_BYTE) {
        const unsigned char* b = (const unsigned char*)p;
        for (int i = 0; i < size; ++i) out[i] = b[i] / 255.0f;
    } else if (type == GL_SHORT) {
        const short* s = (const short*)p;
        for (int i = 0; i < size; ++i) out[i] = s[i] / 32767.0f;
    } else {
        for (int i = 0; i < size; ++i) out[i] = 0.0f;
    }
    (void)base;
}

}  // namespace

void phiGLDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (!g_cs.vertex || !g_cs.vPtr) {
        // 走原生路径（自写着色器 + 自己的 VBO 属性）
        flushBatch();
        if (g_curProgram != 0) {
            const AttrLocs locs = queryAttrs(g_curProgram);
            if (locs.mvp >= 0) {
                Mat4 mvp;
                matMul(mvp, g_proj, g_model);
                glUniformMatrix4fv(locs.mvp, 1, GL_FALSE, mvp);
            }
        }
        glDrawArrays(mode, first, count);
        ++g_drawCalls;
        return;
    }

    if (g_inBegin) g_inBegin = false;
    g_primMode = mode;
    g_prim.clear();
    g_prim.reserve((size_t)count);

    const float savedColor[4] = {g_color[0], g_color[1], g_color[2], g_color[3]};
    for (GLsizei i = 0; i < count; ++i) {
        const GLint idx = first + i;
        float p[3] = {0, 0, 0}, t[4] = {0, 0, 0, 0}, c[4] = {g_color[0], g_color[1], g_color[2], g_color[3]};

        readFloats(nullptr, idx, g_cs.vPtr, g_cs.vStride, g_cs.vType, g_cs.vSize, p);
        if (g_cs.tex && g_cs.tPtr) readFloats(nullptr, idx, g_cs.tPtr, g_cs.tStride, g_cs.tType, g_cs.tSize, t);
        else { t[0] = g_uv[0]; t[1] = g_uv[1]; }
        if (g_cs.color && g_cs.cPtr) readFloats(nullptr, idx, g_cs.cPtr, g_cs.cStride, g_cs.cType, g_cs.cSize, c);

        g_color[0] = c[0]; g_color[1] = c[1]; g_color[2] = c[2];
        g_color[3] = (g_cs.cSize >= 4) ? c[3] : 1.0f;
        pushVertex(p[0], p[1], p[2], t[0], t[1]);
    }
    g_color[0] = savedColor[0]; g_color[1] = savedColor[1];
    g_color[2] = savedColor[2]; g_color[3] = savedColor[3];

    assemble(mode == GL_POINTS);
}

// ------------------------------------------------------------
// 属性栈
// ------------------------------------------------------------

void phiGLPushAttrib(GLbitfield mask) {
    (void)mask;
    flushBatch();
    AttribSnapshot s;
    s.st = g_st;
    s.matMode = g_matMode;
    memcpy(s.proj, g_proj, sizeof(Mat4));
    memcpy(s.model, g_model, sizeof(Mat4));
    memcpy(s.color, g_color, sizeof(g_color));
    memcpy(s.uv, g_uv, sizeof(g_uv));
    g_attribStack.push_back(s);
}

void phiGLPopAttrib() {
    if (g_attribStack.empty()) return;
    flushBatch();
    const AttribSnapshot s = g_attribStack.back();
    g_attribStack.pop_back();

    g_st = s.st;
    g_matMode = s.matMode;
    memcpy(g_proj, s.proj, sizeof(Mat4));
    memcpy(g_model, s.model, sizeof(Mat4));
    memcpy(g_color, s.color, sizeof(g_color));
    memcpy(g_uv, s.uv, sizeof(g_uv));

    // 真状态也回灌
    if (g_st.blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (g_st.scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (g_st.stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    if (g_st.depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    g_texEnabled = g_st.tex2d;
    glColorMask(g_st.colorMask[0], g_st.colorMask[1], g_st.colorMask[2], g_st.colorMask[3]);
    glDepthMask(g_st.depthMask);
    glStencilMask(g_st.stencilWriteMask);
    glStencilFunc(g_st.stencilFunc, g_st.stencilRef, g_st.stencilValueMask);
    glStencilOp(g_st.stencilSfail, g_st.stencilDpfail, g_st.stencilDppass);
    glBlendFunc(g_st.blendSrc, g_st.blendDst);
    glViewport(g_st.viewport[0], g_st.viewport[1], g_st.viewport[2], g_st.viewport[3]);
    glScissor(g_st.scissorBox[0], g_st.scissorBox[1], g_st.scissorBox[2], g_st.scissorBox[3]);
}

// ------------------------------------------------------------
// 纹理
// ------------------------------------------------------------

void phiGLTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h,
                     GLint border, GLenum format, GLenum type, const void* pixels) {
    flushBatch();
    glTexImage2D(target, level, internalformat, w, h, border, format, type, pixels);
    if (target == GL_TEXTURE_2D && level == 0) {
        GLint bound = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        if (bound > 0) {
            g_texInfo[(GLuint)bound].w = w;
            g_texInfo[(GLuint)bound].h = h;
        }
    }
}

void phiGLDeleteTextures(GLsizei n, const GLuint* textures) {
    flushBatch();
    for (GLsizei i = 0; i < n; ++i) g_texInfo.erase(textures[i]);
    glDeleteTextures(n, textures);
}

void phiGLGetTexImage(GLenum target, GLint level, GLenum format, GLenum type, void* pixels) {
    flushBatch();
    if (target != GL_TEXTURE_2D || level != 0) {
        memset(pixels, 0, 1);
        return;
    }
    GLint tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    auto it = g_texInfo.find((GLuint)tex);
    if (it == g_texInfo.end() || it->second.w <= 0) {
        fprintf(stderr, "[glFF] glGetTexImage: 未登记的纹理 %d\n", tex);
        return;
    }

    GLint prevFbo = 0, prevViewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, (GLuint)tex, 0);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, it->second.w, it->second.h, format, type, pixels);
    } else {
        fprintf(stderr, "[glFF] glGetTexImage: FBO 不完整，无法回读纹理 %d\n", tex);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glDeleteFramebuffers(1, &fbo);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
}

void phiGLTexParameteri(GLenum target, GLenum pname, GLint param) {
    if (pname == GL_TEXTURE_MAX_ANISOTROPY_EXT) {
        if (phiGLHasAnisotropy()) glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, (GLfloat)param);
        return;
    }
    glTexParameteri(target, pname, param);
}

void phiGLTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    if (pname == GL_TEXTURE_MAX_ANISOTROPY_EXT && !phiGLHasAnisotropy()) return;
    glTexParameterf(target, pname, param);
}

void phiGLTexEnvi(GLenum target, GLenum pname, GLint param) {
    (void)target; (void)pname; (void)param;   // 调制已固化在 FF 着色器里
}

void phiGLBindTexture(GLenum target, GLuint texture) {
    flushBatch();
    glBindTexture(target, texture);
    if (target == GL_TEXTURE_2D) {
        GLint unit = GL_TEXTURE0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
        if (unit == GL_TEXTURE0) g_texUnit0 = texture;
        g_tex = texture;
    }
}

void phiGLActiveTexture(GLenum texture) {
    flushBatch();
    glActiveTexture(texture);
}

void phiGLGenerateMipmap(GLenum target) {
    flushBatch();
    glGenerateMipmap(target);
}

void phiGLCopyTexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff,
                            GLint x, GLint y, GLsizei w, GLsizei h) {
    flushBatch();
    glCopyTexSubImage2D(target, level, xoff, yoff, x, y, w, h);
}

void phiGLReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* pixels) {
    flushBatch();
    glReadPixels(x, y, w, h, format, type, pixels);
}

void phiGLBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1,
                          GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                          GLbitfield mask, GLenum filter) {
    flushBatch();
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}

// 切帧缓冲必须先落盘。批处理里的顶点是在 flushBatch() 那一刻、用当时的
// FBO/视口/混合状态落盘的，所以「绑 FBO」本身就是一次隐式的绘制边界。
// 之前这里直接透传，导致 buildBlockMask() 里的多 pass 全部串台：
// covA 的覆盖被画进 covD，6 圈 dilate 的每一圈都被延迟到下一圈的目标 FBO 里，
// 于是第一帧凑巧有图像、之后遮罩直接归零（噪域在 Windows 上看不见的根因）。
void phiGLBindFramebuffer(GLenum target, GLuint framebuffer) {
    beforeStateChange();
    glBindFramebuffer(target, framebuffer);
}

// ------------------------------------------------------------
// 其他状态
// ------------------------------------------------------------

void phiGLViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    beforeStateChange();
    g_st.viewport[0] = x; g_st.viewport[1] = y;
    g_st.viewport[2] = w; g_st.viewport[3] = h;
    glViewport(x, y, w, h);
}

void phiGLScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    beforeStateChange();
    g_st.scissorBox[0] = x; g_st.scissorBox[1] = y;
    g_st.scissorBox[2] = w; g_st.scissorBox[3] = h;
    glScissor(x, y, w, h);
}

void phiGLClear(GLbitfield mask) {
    beforeStateChange();
    glClear(mask);
}

void phiGLBlendFunc(GLenum sfactor, GLenum dfactor) {
    beforeStateChange();
    g_st.blendSrc = sfactor; g_st.blendDst = dfactor;
    glBlendFunc(sfactor, dfactor);
}

void phiGLColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    beforeStateChange();
    g_st.colorMask[0] = r; g_st.colorMask[1] = g; g_st.colorMask[2] = b; g_st.colorMask[3] = a;
    glColorMask(r, g, b, a);
}

void phiGLDepthMask(GLboolean flag) {
    beforeStateChange();
    g_st.depthMask = flag;
    glDepthMask(flag);
}

void phiGLStencilMask(GLuint mask) {
    beforeStateChange();
    g_st.stencilWriteMask = mask;
    glStencilMask(mask);
}

void phiGLStencilFunc(GLenum func, GLint ref, GLuint mask) {
    beforeStateChange();
    g_st.stencilFunc = func; g_st.stencilRef = ref; g_st.stencilValueMask = mask;
    glStencilFunc(func, ref, mask);
}

void phiGLStencilOp(GLenum sfail, GLenum dpfail, GLenum dppass) {
    beforeStateChange();
    g_st.stencilSfail = sfail; g_st.stencilDpfail = dpfail; g_st.stencilDppass = dppass;
    glStencilOp(sfail, dpfail, dppass);
}

void phiGLDepthFunc(GLenum func) {
    beforeStateChange();
    g_st.depthFunc = func;
    glDepthFunc(func);
}

void phiGLUseProgram(GLuint program) {
    beforeStateChange();
    g_curProgram = program;
    glUseProgram(program);
}

void phiGLLineWidth(GLfloat w) {
    g_st.lineWidth = w;
    // ES 只支持 1.0，线宽由几何决定；这里只在桌面生效
#if !PHI_GL_ES
    glLineWidth(w);
#else
    (void)w;
#endif
}

void phiGLPointSize(GLfloat s) {
    g_st.pointSize = s;
#if !PHI_GL_ES
    glPointSize(s);   // GLES 没有 glPointSize，点尺寸只能由着色器给
#endif
}
