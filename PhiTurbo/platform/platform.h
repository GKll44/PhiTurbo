#pragma once

// ============================================================
// 平台抽象层：业务代码只调这里，不再直接碰 Win32 / POSIX / SAF / UIKit
//   桌面端实现在 platform_desktop.cpp
//   Android 实现在 platform_android.cpp
//   iOS     实现在 platform_ios.mm
//   三端共用的部分在 platform_common.cpp / platform_zip.cpp
// ============================================================

#include "platform_defs.h"

#include <string>
#include <vector>

// ---------------- 时间 ----------------
double pfTime();                    // 单调递增秒（不受系统时钟调整影响）

// ---------------- 路径 ----------------
// 只读资源根目录（assets/ 的父目录）
std::string pfAssetRoot();
// 可写根目录（配置、解压出来的谱面）
std::string pfWritableRoot();
// 把相对路径拼成可读绝对路径，移动端会确保资源已释放到磁盘
std::string pfAssetPath(const char* rel);
// 临时目录（每次返回一个唯一子目录，调用方负责删除）
std::string pfMakeTempDir(const char* prefix);

// ---------------- 文件系统 ----------------
bool pfFileExists(const std::string& path);
bool pfIsDirectory(const std::string& path);
bool pfEnsureDir(const std::string& path);
bool pfRemoveTree(const std::string& path);
std::vector<std::string> pfListFiles(const std::string& dir);   // 只返回普通文件名
bool pfReadFile(const std::string& path, std::vector<unsigned char>& out);

// ---------------- 压缩包 ----------------
// 解压 zip/pez 到 outDir（内部用 miniz，三端行为一致，不依赖系统 tar/unzip）
bool pfExtractZip(const std::string& zipPath, const std::string& outDir);

// ---------------- 交互 ----------------
std::string pfOpenFileDialog(const char* title, const char* filter);
std::string pfSelectFolderDialog(const char* title);
// 移动端选取的是 content:// URI，需要先落到可写目录再当普通路径用
std::string pfMaterializePicked(const std::string& picked);

// ---------------- 异步文件选择（仅 Android 真正实现）----------------
// 发起选择；返回 true 表示请求已发出，结果要靠 pfPickPoll 轮询
bool pfPickStart(const char* filter);
// 0 = 还没选完；1 = 已选（out 为本地绝对路径）；2 = 取消 / 失败 / 不支持
int pfPickPoll(std::string& out);

// ---------------- 软键盘文本输入（桌面为空实现）----------------
// 显示/隐藏系统输入法，initialText 作为编辑框初值。
// Android 用底部全宽原生输入框，输入完成后 pfPollTextInput 一次性把最终文本
// 转成 GLFW char/key 回调，业务层无需区分桌面键盘与手机输入法。
void pfShowTextInput(bool show, const char* initialText);
void pfPollTextInput();

// ---------------- 渲染表面 ----------------
// Android 切后台 / 被文件选择器遮挡时 EGL 表面会被销毁，
// 这时不能再发 GL 命令，主循环要跳过绘制只泵事件
bool pfCanRender();
// 跨平台小睡（主循环被挂起时用）
void pfSleepMs(int ms);

// ---------------- 应用焦点（移动端生命周期）----------------
// 响铃 / 下拉状态栏 / 切后台等会夺走前台焦点，游戏需要据此暂停或冻结。
// 桌面端恒为"有焦点"，不会触发失焦边沿。
// 当前是否拥有前台焦点
bool pfIsFocused();
// 消费一次"失去焦点"事件边沿；返回 true 表示自上次调用以来发生过失焦
bool pfConsumeFocusLost();

