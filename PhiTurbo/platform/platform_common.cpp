// ============================================================
// 平台无关部分：文件系统、压缩包解压
//   三端共用，交给 <filesystem> + miniz，不依赖系统命令
// ============================================================

#include "platform.h"
#include "platform_zip.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <fstream>
#include <chrono>
#include <thread>

namespace fs = std::filesystem;

namespace {

// C++20 的 u8string 是 char8_t，统一转成 UTF-8 std::string
std::string toUtf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

}  // namespace

bool pfFileExists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::u8path(path), ec);
}

bool pfIsDirectory(const std::string& path) {
    std::error_code ec;
    return fs::is_directory(fs::u8path(path), ec);
}

bool pfEnsureDir(const std::string& path) {
    if (path.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::u8path(path), ec);
    return fs::is_directory(fs::u8path(path), ec);
}

bool pfRemoveTree(const std::string& path) {
    if (path.empty()) return true;
    std::error_code ec;
    fs::remove_all(fs::u8path(path), ec);
    return !ec;
}

std::vector<std::string> pfListFiles(const std::string& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    fs::directory_iterator it(fs::u8path(dir), ec);
    if (ec) return out;
    for (; it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        std::error_code lec;
        if (!it->is_regular_file(lec)) continue;
        out.push_back(toUtf8(it->path().filename()));
    }
    return out;
}

bool pfReadFile(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size < 0) return false;
    f.seekg(0, std::ios::beg);
    out.resize((size_t)size);
    if (size > 0) f.read((char*)out.data(), size);
    return true;
}

// ---------------- 压缩包 ----------------

bool pfExtractZip(const std::string& zipPath, const std::string& outDir) {
    return pfZipExtractTo(zipPath, outDir);
}

// ---------------- 临时目录 ----------------

std::string pfMakeTempDir(const char* prefix) {
    const std::string base = pfWritableRoot();
    const char* p = (prefix && *prefix) ? prefix : "PhiTurbo";

    char buf[64];
    unsigned int seed = (unsigned int)pfTime();
#if PHI_PLATFORM_WINDOWS
    seed ^= (unsigned int)(size_t)&buf;
#endif
    snprintf(buf, sizeof(buf), "%s_%08x", p, seed);

    std::string dir = base + "/" + buf;
    for (int attempt = 0; attempt < 64 && pfIsDirectory(dir); ++attempt) {
        snprintf(buf, sizeof(buf), "%s_%08x", p, seed + (unsigned int)attempt * 7919u);
        dir = base + "/" + buf;
    }
    if (!pfEnsureDir(dir)) return std::string();
    return dir;
}

// ============================================================
// 异步文件选择 / 渲染表面：默认实现
//   Android 在 platform_android.cpp 里覆盖；其它平台没有异步选择器，
//   上层会退回同步对话框，所以这里的 pfPickStart 直接报"不支持"。
// ============================================================

#if !PHI_PLATFORM_ANDROID

bool pfPickStart(const char* filter) {
    (void)filter;
    return false;
}

int pfPickPoll(std::string& out) {
    (void)out;
    return 2;
}

bool pfCanRender() {
    return true;
}

// 桌面 / iOS 用真实键盘或 GLFW 回调，不需要系统输入法桥
void pfShowTextInput(bool show, const char* initialText) {
    (void)show; (void)initialText;
}

void pfPollTextInput() {}

#endif   // !PHI_PLATFORM_ANDROID

void pfSleepMs(int ms) {
    if (ms <= 0) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// 桌面没有"被系统夺走前台"的概念，恒为有焦点、无失焦事件。
// 移动端由各自的平台文件（platform_android.cpp / platform_ios.mm）覆盖实现。
#if !PHI_PLATFORM_MOBILE
bool pfIsFocused() {
    return true;
}

bool pfConsumeFocusLost() {
    return false;
}
#endif
