#pragma once

// ============================================================
// render.cpp 与渲染子模块共用的底层 GL 工具
// 定义仍在 render.cpp；去掉 static 后由本头声明为外部链接，
// 供 block_area_render.cpp 复用，避免复制实现。
// ============================================================

#include "game.h"   // GLEW_STATIC + GL 类型

extern const char* BLUR_VS;

GLuint compileShader(GLenum type, const char* src, const char* label);
GLuint linkShaderPair(const char* vsSrc, const char* fsSrc, const char* label);
void   bindShaderTex(int unit, GLint loc, GLuint tex);
void   deleteFbo(GLuint& fbo, GLuint& tex);
bool   createPlainFbo(GLuint& fbo, GLuint& tex, int w, int h, bool nearest);
void   drawFullscreenQuad();
