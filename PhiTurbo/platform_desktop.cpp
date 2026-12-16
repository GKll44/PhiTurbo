// ============================================================
// 桌面端（Windows / macOS / Linux）
//   窗口仍交给 GLFW，这里只补平台差异部分
// ============================================================

#include "platform.h"

#include "file_dialog.h"

#include <GLFW/glfw3.h>

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

double pfTime() {
    return glfwGetTime();
}

std::string pfAssetRoot() {
    // 桌面上资源就在工作目录（exe 同级 / 工程目录）
    return std::string(".");
}

std::string pfWritableRoot() {
    static std::string cached;
    if (!cached.empty()) return cached;

    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec);
    if (ec) {
        cached = ".";
    } else {
        const auto u8 = p.u8string();
        cached.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    }
    return cached;
}

std::string pfAssetPath(const char* rel) {
    if (!rel || !*rel) return std::string();
    return std::string(rel);
}

std::string pfOpenFileDialog(const char* title, const char* filter) {
    return openFileDialog(title, filter);
}

std::string pfSelectFolderDialog(const char* title) {
    return selectFolderDialog(title);
}

std::string pfMaterializePicked(const std::string& picked) {
    return picked;   // 桌面上选到的就是真实路径
}
