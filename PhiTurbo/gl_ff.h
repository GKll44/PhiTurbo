#pragma once

// ============================================================
// 固定管线兼容层（Fixed-Function Emulation）
// ============================================================

#include "../platform/platform_defs.h"

#if PHI_PLATFORM_ANDROID
#  include <GLES3/gl3.h>
#  include <GLES3/gl3ext.h>
#elif PHI_PLATFORM_IOS
#  include <OpenGLES/ES3/gl.h>
#  include <OpenGLES/ES3/glext.h>
#else
#  include <glad/glad.h>
#endif

#include <cstddef>

// GLES3 头里没有这些桌面类型名（GLclampf 已由 gl3.h 提供）
#if PHI_GL_ES
typedef double GLdouble;
typedef double GLclampd;
#endif

// ------------------------------------------------------------
// 补上 GLES / core profile 里已经消失的旧 token
// ------------------------------------------------------------
#ifndef GL_QUADS
#  define GL_QUADS 0x0007
#endif
#ifndef GL_QUAD_STRIP
#  define GL_QUAD_STRIP 0x0008
#endif
#ifndef GL_POLYGON
#  define GL_POLYGON 0x0009
#endif
#ifndef GL_MODELVIEW
#  define GL_MODELVIEW 0x1700
#endif
#ifndef GL_PROJECTION
#  define GL_PROJECTION 0x1701
#endif
#ifndef GL_TEXTURE
#  define GL_TEXTURE 0x1702
#endif
#ifndef GL_ALPHA_TEST
#  define GL_ALPHA_TEST 0x0BC0
#endif
#ifndef GL_POLYGON_SMOOTH
#  define GL_POLYGON_SMOOTH 0x0B41
#endif
#ifndef GL_LINE_SMOOTH
#  define GL_LINE_SMOOTH 0x0B20
#endif
#ifndef GL_MULTISAMPLE
#  define GL_MULTISAMPLE 0x809D
#endif
#ifndef GL_POLYGON_MODE
#  define GL_POLYGON_MODE 0x0B40
#endif
// 桌面 3.2 core 改名叫 GL_PROGRAM_POINT_SIZE；GLES3 里点尺寸恒由着色器决定
#ifndef GL_PROGRAM_POINT_SIZE
#  define GL_PROGRAM_POINT_SIZE 0x8642
#endif
#ifndef GL_VERTEX_PROGRAM_POINT_SIZE
#  define GL_VERTEX_PROGRAM_POINT_SIZE 0x8642
#endif
#ifndef GL_POINT_SPRITE
#  define GL_POINT_SPRITE 0x8861
#endif
#ifndef GL_TEXTURE_ENV
#  define GL_TEXTURE_ENV 0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#  define GL_TEXTURE_ENV_MODE 0x2200
#endif
#ifndef GL_MODULATE
#  define GL_MODULATE 0x2100
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#  define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#  define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_CURRENT_BIT
#  define GL_CURRENT_BIT 0x00000001
#endif
#ifndef GL_POINT_BIT
#  define GL_POINT_BIT 0x00000002
#endif
#ifndef GL_LINE_BIT
#  define GL_LINE_BIT 0x00000004
#endif
#ifndef GL_POLYGON_BIT
#  define GL_POLYGON_BIT 0x00000008
#endif
#ifndef GL_ENABLE_BIT
#  define GL_ENABLE_BIT 0x00002000
#endif
#ifndef GL_TEXTURE_BIT
#  define GL_TEXTURE_BIT 0x00040000
#endif
#ifndef GL_SCISSOR_BIT
#  define GL_SCISSOR_BIT 0x00080000
#endif
#ifndef GL_ALL_ATTRIB_BITS
#  define GL_ALL_ATTRIB_BITS 0xFFFFFFFF
#endif
#ifndef GL_VIEWPORT_BIT
#  define GL_VIEWPORT_BIT 0x00000800
#endif
#ifndef GL_MULTISAMPLE_BIT
#  define GL_MULTISAMPLE_BIT 0x20000000
#endif

// 客户端顶点数组（GLES / core profile 里已删除，仅作标识用）
#ifndef GL_VERTEX_ARRAY
#  define GL_VERTEX_ARRAY 0x8074
#endif
#ifndef GL_COLOR_ARRAY
#  define GL_COLOR_ARRAY 0x8076
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#  define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_ALIASED_POINT_SIZE_RANGE
#  define GL_ALIASED_POINT_SIZE_RANGE 0x846D
#endif

// ------------------------------------------------------------
// 顶点属性槽位：即时模式批处理与自写着色器共用
// ------------------------------------------------------------
#define PHI_ATTR_POS   0
#define PHI_ATTR_UV    1
#define PHI_ATTR_COLOR 2
#define PHI_ATTR_SIZE  3

#define PHI_ATTR_POS_NAME   "aPos"
#define PHI_ATTR_UV_NAME    "aUV"
#define PHI_ATTR_COLOR_NAME "aColor"
#define PHI_ATTR_SIZE_NAME  "aPointSize"

// ------------------------------------------------------------
// 生命周期 / 工具
// ------------------------------------------------------------
bool  phiGLInit();          // GL 上下文就绪后调用一次
void  phiGLShutdown();
void  phiGLFrameEnd();      // 每帧 swap 之前必须调用（把残留批次刷掉）
void  phiGLLogStats();      // 打印一次统计（调试用）

// 把 #version 120 风格的着色器源码改写为目标平台能编译的版本。
// 返回的指针由内部缓冲持有，下一次调用前有效。
const char* phiGLAdaptShader(const char* src, GLenum type);

bool  phiGLHasAnisotropy();
float phiGLMaxAnisotropy();
bool  phiGLHasMipmap();

// ------------------------------------------------------------
// 以下替换函数：除非在实现文件里，否则用宏接管同名 GL 调用
// ------------------------------------------------------------
#ifndef PHI_GL_FF_IMPL

void  phiGLBegin(GLenum mode);
void  phiGLEnd();
void  phiGLVertex2f(GLfloat x, GLfloat y);
void  phiGLVertex3f(GLfloat x, GLfloat y, GLfloat z);
void  phiGLColor3f(GLfloat r, GLfloat g, GLfloat b);
void  phiGLColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void  phiGLColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a);
void  phiGLTexCoord2f(GLfloat u, GLfloat v);

void  phiGLMatrixMode(GLenum mode);
void  phiGLLoadIdentity();
void  phiGLOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f);
void  phiGLPushMatrix();
void  phiGLPopMatrix();
void  phiGLTranslatef(GLfloat x, GLfloat y, GLfloat z);
void  phiGLScalef(GLfloat x, GLfloat y, GLfloat z);
void  phiGLRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);

void  phiGLEnable(GLenum cap);
void  phiGLDisable(GLenum cap);
GLboolean phiGLIsEnabled(GLenum cap);

void  phiGLEnableClientState(GLenum array);
void  phiGLDisableClientState(GLenum array);
void  phiGLVertexPointer(GLint size, GLenum type, GLsizei stride, const void* ptr);
void  phiGLTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void* ptr);
void  phiGLColorPointer(GLint size, GLenum type, GLsizei stride, const void* ptr);
void  phiGLDrawArrays(GLenum mode, GLint first, GLsizei count);

void  phiGLPushAttrib(GLbitfield mask);
void  phiGLPopAttrib();

void  phiGLGetTexImage(GLenum target, GLint level, GLenum format, GLenum type, void* pixels);
void  phiGLTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h,
                      GLint border, GLenum format, GLenum type, const void* pixels);
void  phiGLDeleteTextures(GLsizei n, const GLuint* textures);
void  phiGLTexParameteri(GLenum target, GLenum pname, GLint param);
void  phiGLTexParameterf(GLenum target, GLenum pname, GLfloat param);

void  phiGLViewport(GLint x, GLint y, GLsizei w, GLsizei h);
void  phiGLScissor(GLint x, GLint y, GLsizei w, GLsizei h);
void  phiGLClear(GLbitfield mask);
void  phiGLBlendFunc(GLenum sfactor, GLenum dfactor);
void  phiGLColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
void  phiGLDepthMask(GLboolean flag);
void  phiGLStencilMask(GLuint mask);
void  phiGLStencilFunc(GLenum func, GLint ref, GLuint mask);
void  phiGLStencilOp(GLenum sfail, GLenum dpfail, GLenum dppass);
void  phiGLDepthFunc(GLenum func);
void  phiGLUseProgram(GLuint program);

void  phiGLBindTexture(GLenum target, GLuint texture);
void  phiGLActiveTexture(GLenum texture);
void  phiGLGenerateMipmap(GLenum target);
void  phiGLCopyTexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff,
                             GLint x, GLint y, GLsizei w, GLsizei h);
void  phiGLReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* pixels);
void  phiGLBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1,
                           GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                           GLbitfield mask, GLenum filter);
void  phiGLLineWidth(GLfloat w);
void  phiGLPointSize(GLfloat s);
void  phiGLTexEnvi(GLenum target, GLenum pname, GLint param);
// 绑定帧缓冲也必须先落盘：批处理里的顶点是在 flush 时按当时的 FBO/视口/
// 混合状态落盘的，若切了 FBO 却没 flush，上一批顶点就会画进新 FBO。
// 噪域多 pass 管线（covA/covD/compose/warp/6 圈 dilate）全是「切 FBO + 画全屏四边形」，
// 少了这一步整条管线会互相串台，最终遮罩在后续帧变成全 0。
void  phiGLBindFramebuffer(GLenum target, GLuint framebuffer);

#undef glBegin
#define glBegin phiGLBegin
#undef glEnd
#define glEnd phiGLEnd
#undef glVertex2f
#define glVertex2f phiGLVertex2f
#undef glVertex3f
#define glVertex3f phiGLVertex3f
#undef glColor3f
#define glColor3f phiGLColor3f
#undef glColor4f
#define glColor4f phiGLColor4f
#undef glColor4ub
#define glColor4ub phiGLColor4ub
#undef glTexCoord2f
#define glTexCoord2f phiGLTexCoord2f

#undef glMatrixMode
#define glMatrixMode phiGLMatrixMode
#undef glLoadIdentity
#define glLoadIdentity phiGLLoadIdentity
#undef glOrtho
#define glOrtho phiGLOrtho
#undef glPushMatrix
#define glPushMatrix phiGLPushMatrix
#undef glPopMatrix
#define glPopMatrix phiGLPopMatrix
#undef glTranslatef
#define glTranslatef phiGLTranslatef
#undef glScalef
#define glScalef phiGLScalef
#undef glRotatef
#define glRotatef phiGLRotatef

#undef glEnable
#define glEnable phiGLEnable
#undef glDisable
#define glDisable phiGLDisable
#undef glIsEnabled
#define glIsEnabled phiGLIsEnabled

#undef glEnableClientState
#define glEnableClientState phiGLEnableClientState
#undef glDisableClientState
#define glDisableClientState phiGLDisableClientState
#undef glVertexPointer
#define glVertexPointer phiGLVertexPointer
#undef glTexCoordPointer
#define glTexCoordPointer phiGLTexCoordPointer
#undef glColorPointer
#define glColorPointer phiGLColorPointer
#undef glDrawArrays
#define glDrawArrays phiGLDrawArrays

#undef glPushAttrib
#define glPushAttrib phiGLPushAttrib
#undef glPopAttrib
#define glPopAttrib phiGLPopAttrib

#undef glGetTexImage
#define glGetTexImage phiGLGetTexImage
#undef glTexImage2D
#define glTexImage2D phiGLTexImage2D
#undef glDeleteTextures
#define glDeleteTextures phiGLDeleteTextures
#undef glTexParameteri
#define glTexParameteri phiGLTexParameteri
#undef glTexParameterf
#define glTexParameterf phiGLTexParameterf

#undef glViewport
#define glViewport phiGLViewport
#undef glScissor
#define glScissor phiGLScissor
#undef glClear
#define glClear phiGLClear
#undef glBlendFunc
#define glBlendFunc phiGLBlendFunc
#undef glColorMask
#define glColorMask phiGLColorMask
#undef glDepthMask
#define glDepthMask phiGLDepthMask
#undef glStencilMask
#define glStencilMask phiGLStencilMask
#undef glStencilFunc
#define glStencilFunc phiGLStencilFunc
#undef glStencilOp
#define glStencilOp phiGLStencilOp
#undef glDepthFunc
#define glDepthFunc phiGLDepthFunc
#undef glUseProgram
#define glUseProgram phiGLUseProgram

#undef glBindTexture
#define glBindTexture phiGLBindTexture
#undef glActiveTexture
#define glActiveTexture phiGLActiveTexture
#undef glGenerateMipmap
#define glGenerateMipmap phiGLGenerateMipmap
#undef glCopyTexSubImage2D
#define glCopyTexSubImage2D phiGLCopyTexSubImage2D
#undef glReadPixels
#define glReadPixels phiGLReadPixels
#undef glBlitFramebuffer
#define glBlitFramebuffer phiGLBlitFramebuffer
#undef glBindFramebuffer
#define glBindFramebuffer phiGLBindFramebuffer
#undef glLineWidth
#define glLineWidth phiGLLineWidth
#undef glPointSize
#define glPointSize phiGLPointSize
#undef glTexEnvi
#define glTexEnvi phiGLTexEnvi

#endif  // PHI_GL_FF_IMPL
