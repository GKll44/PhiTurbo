#include "resource_pack.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#ifdef _WIN32
    #include <windows.h>
#else
    #include <sys/stat.h>
#endif

ResourcePackInfo g_resourcePack;
std::string g_resourcePackDir;

static const char* RES_PACK_DIR   = "resourcepack";
static const char* RES_PACK_SAVE  = "resourcepack.txt";

static bool fileExists(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static std::string readTextFile(const std::string& path, size_t maxBytes = 1024 * 1024) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string text;
    char buf[4096];
    while (text.size() < maxBytes) {
        size_t n = fread(buf, 1, sizeof(buf), f);
        if (n == 0) break;
        text.append(buf, n);
    }
    fclose(f);
    return text;
}

// ============================================================
// info.yml
//   只消费顶层 key: scalar / 行内数组 [a, b]；缩进嵌套结构跳过。
// ============================================================

static std::string ymlScalar(const std::string& raw) {
    std::string v = trim(raw);
    if (v.empty()) return std::string();

    if (v[0] == '"' || v[0] == '\'') {
        char quote = v[0];
        std::string out;
        bool closed = false;
        for (size_t i = 1; i < v.size(); ++i) {
            char c = v[i];
            if (c == quote) {
                if (quote == '\'' && i + 1 < v.size() && v[i + 1] == '\'') {
                    out += '\'';
                    ++i;
                    continue;
                }
                closed = true;
                break;
            }
            if (c == '\\' && quote == '"' && i + 1 < v.size()) {
                char e = v[++i];
                if      (e == 'n') out += '\n';
                else if (e == 't') out += '\t';
                else if (e == 'r') out += '\r';
                else               out += e;
                continue;
            }
            out += c;
        }
        return closed ? out : std::string();
    }

    // 行尾注释：空白后的 '#' 起
    for (size_t i = 0; i + 1 < v.size(); ++i) {
        if ((v[i] == ' ' || v[i] == '\t') && v[i + 1] == '#') {
            v.erase(i);
            break;
        }
    }
    return trim(v);
}

static bool ymlBool(const std::string& raw, bool& out) {
    std::string v = ymlScalar(raw);
    for (char& c : v) c = (char)tolower((unsigned char)c);
    if (v == "true"  || v == "yes" || v == "on"  || v == "1") { out = true;  return true; }
    if (v == "false" || v == "no"  || v == "off" || v == "0") { out = false; return true; }
    return false;
}

static bool ymlPair(const std::string& raw, int& a, int& b) {
    std::string v = ymlScalar(raw);
    if (v.size() < 3 || v[0] != '[' || v[v.size() - 1] != ']') return false;
    v = v.substr(1, v.size() - 2);
    size_t comma = v.find(',');
    if (comma == std::string::npos) return false;
    a = atoi(v.substr(0, comma).c_str());
    b = atoi(v.substr(comma + 1).c_str());
    return true;
}

static bool ymlColor(const std::string& raw, unsigned int& out) {
    std::string v = ymlScalar(raw);
    if (v.empty()) return false;
    char* end = NULL;
    if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
        out = (unsigned int)strtoul(v.c_str() + 2, &end, 16);
    } else {
        out = (unsigned int)strtoul(v.c_str(), &end, 10);
    }
    return end != v.c_str();
}

static bool parseInfoYml(const std::string& text, ResourcePackInfo& info) {
    bool recognized = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
        std::string line = text.substr(pos, lineEnd - pos);
        pos = lineEnd + 1;
        if (line.empty() || line[0] == ' ' || line[0] == '\t' ||
            line[0] == '#' || line[0] == '-' || line[0] == '.') {
            continue;
        }

        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = trim(line.substr(0, colon));
        std::string value = line.substr(colon + 1);
        if (key.empty()) continue;

        std::string k;
        k.reserve(key.size());
        for (char c : key) k += (char)tolower((unsigned char)c);

        bool matched = true;
        if (k == "name") {
            std::string v = ymlScalar(value);
            if (!v.empty()) info.name = v; else matched = false;
        } else if (k == "author") {
            std::string v = ymlScalar(value);
            if (!v.empty()) info.author = v; else matched = false;
        } else if (k == "description") {
            info.description = ymlScalar(value);
        } else if (k == "hitfx") {
            int cols = 0, rows = 0;
            if (ymlPair(value, cols, rows) && cols > 0 && rows > 0) {
                info.hitFxCols = cols;
                info.hitFxRows = rows;
            } else matched = false;
        } else if (k == "holdatlas") {
            int tail = 0, head = 0;
            if (ymlPair(value, tail, head) && tail >= 0 && head >= 0) {
                info.holdAtlasTail = tail;
                info.holdAtlasHead = head;
            } else matched = false;
        } else if (k == "holdatlasmh") {
            int tail = 0, head = 0;
            if (ymlPair(value, tail, head) && tail >= 0 && head >= 0) {
                info.holdAtlasMHTail = tail;
                info.holdAtlasMHHead = head;
            } else matched = false;
        } else if (k == "hitfxduration") {
            info.hitFxDuration = (float)atof(ymlScalar(value).c_str());
        } else if (k == "hitfxscale") {
            float f = (float)atof(ymlScalar(value).c_str());
            if (f > 0.0f) info.hitFxScale = f; else matched = false;
        } else if (k == "hitfxrotate") {
            matched = ymlBool(value, info.hitFxRotate);
        } else if (k == "hitfxtinted") {
            matched = ymlBool(value, info.hitFxTinted);
        } else if (k == "hideparticles") {
            matched = ymlBool(value, info.hideParticles);
        } else if (k == "holdkeephead") {
            matched = ymlBool(value, info.holdKeepHead);
        } else if (k == "holdrepeat") {
            matched = ymlBool(value, info.holdRepeat);
        } else if (k == "holdcompact") {
            matched = ymlBool(value, info.holdCompact);
        } else if (k == "colorperfect") {
            matched = ymlColor(value, info.colorPerfect);
        } else if (k == "colorgood") {
            matched = ymlColor(value, info.colorGood);
        } else matched = false;

        if (matched) recognized = true;
    }
    return recognized;
}

static bool verifyInfo(ResourcePackInfo& info) {
    if (info.name.empty() || info.name.size() > 100) {
        std::cerr << "[ResPack] Invalid name" << std::endl;
        return false;
    }
    if ((long long)info.hitFxCols * info.hitFxRows > 10240) {
        std::cerr << "[ResPack] Invalid hitFx grid" << std::endl;
        return false;
    }
    if (info.hitFxDuration <= 0.0f) info.hitFxDuration = 0.5f;
    return true;
}

// ============================================================
// zip 解压（沿用谱面包那套：Windows tar，失败再退 PowerShell）
// ============================================================

static bool extractZipTo(const std::string& zipPath, const std::string& dir) {
#ifdef _WIN32
    std::string cleanCmd = std::string("rmdir /s /q \"") + dir + "\" 2>nul";
    system(cleanCmd.c_str());
    std::string mkdirCmd = std::string("if not exist \"") + dir + "\" mkdir \"" + dir + "\"";
    system(mkdirCmd.c_str());

    std::string tarCmd = std::string("tar -xf \"") + zipPath + "\" -C \"" + dir + "\" 2>nul";
    if (system(tarCmd.c_str()) == 0) return true;

    std::string psCmd =
        "powershell -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '"
        + zipPath + "' -DestinationPath '" + dir + "' -Force\" 2>nul";
    return system(psCmd.c_str()) == 0;
#else
    std::string cmd = std::string("mkdir -p \"") + dir + "\" && unzip -o \""
        + zipPath + "\" -d \"" + dir + "\" >/dev/null 2>&1";
    return system(cmd.c_str()) == 0;
#endif
}

// zip 常把内容再套一层目录：根目录没有 info.yml 就往下找一层
static std::string findInfoDir(const std::string& dir) {
    if (fileExists(dir + "/info.yml")) return dir;

    std::string found;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            std::string sub = dir + "/" + fd.cFileName;
            if (fileExists(sub + "/info.yml")) {
                found = sub;
                break;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#endif
    return found;
}

bool resourcePackLoad(const std::string& zipPath) {
    if (!fileExists(zipPath)) {
        std::cerr << "[ResPack] Missing file: " << zipPath << std::endl;
        return false;
    }
    // 解压会先删掉旧目录：任何一步失败都退回内置默认，别引用已经消失的文件
    const auto fail = []() {
        g_resourcePack = ResourcePackInfo();
        g_resourcePackDir.clear();
        return false;
    };
    if (!extractZipTo(zipPath, RES_PACK_DIR)) {
        std::cerr << "[ResPack] Failed to extract: " << zipPath << std::endl;
        return fail();
    }

    std::string infoDir = findInfoDir(RES_PACK_DIR);
    if (infoDir.empty()) {
        std::cerr << "[ResPack] info.yml not found in archive" << std::endl;
        return fail();
    }

    ResourcePackInfo info;
    std::string yml = readTextFile(infoDir + "/info.yml");
    if (yml.size() >= 3 && (unsigned char)yml[0] == 0xEF &&
        (unsigned char)yml[1] == 0xBB && (unsigned char)yml[2] == 0xBF) {
        yml.erase(0, 3);
    }
    if (!parseInfoYml(yml, info) || !verifyInfo(info)) {
        std::cerr << "[ResPack] Invalid info.yml" << std::endl;
        return fail();
    }

    g_resourcePack = info;
    g_resourcePackDir = infoDir;
    std::cerr << "[ResPack] Loaded \"" << info.name << "\" by " << info.author
              << " (hitFx " << info.hitFxCols << "x" << info.hitFxRows << ")" << std::endl;
    return true;
}

void resourcePackLoadSaved() {
    g_resourcePack = ResourcePackInfo();
    g_resourcePackDir.clear();

    std::string saved = trim(readTextFile(RES_PACK_SAVE, 4096));
    if (!saved.empty()) {
        // 存的是绝对/相对 zip 路径；解压失败时保持内置默认
        resourcePackLoad(saved);
        return;
    }

    // 内置默认也可以被 assets/info.yml 覆盖（方便直接改默认外观）
    std::string yml = readTextFile("assets/info.yml");
    if (yml.empty()) return;
    if (yml.size() >= 3 && (unsigned char)yml[0] == 0xEF &&
        (unsigned char)yml[1] == 0xBB && (unsigned char)yml[2] == 0xBF) {
        yml.erase(0, 3);
    }
    ResourcePackInfo info;
    if (parseInfoYml(yml, info) && verifyInfo(info)) {
        g_resourcePack = info;
    }
}

void resourcePackSave(const std::string& zipPath) {
    FILE* f = fopen(RES_PACK_SAVE, "wb");
    if (!f) return;
    fwrite(zipPath.c_str(), 1, zipPath.size(), f);
    fclose(f);
}

void resourcePackClearSaved() {
    remove(RES_PACK_SAVE);
}

std::string resourcePackFile(const char* fileName) {
    if (!g_resourcePackDir.empty()) {
        std::string path = g_resourcePackDir + "/" + fileName;
        if (fileExists(path)) return path;
    }
    return std::string();
}

std::string resourcePackTexture(const char* fileName, const char* fallback) {
    std::string path = resourcePackFile(fileName);
    return path.empty() ? std::string(fallback) : path;
}

int resourcePackFxFrames() {
    return g_resourcePack.hitFxCols * g_resourcePack.hitFxRows;
}

static void unpackColor(unsigned int argb, float& r, float& g, float& b) {
    const unsigned int rgb = argb & 0xFFFFFFu;
    r = (float)((rgb >> 16) & 0xFF) / 255.0f;
    g = (float)((rgb >> 8) & 0xFF) / 255.0f;
    b = (float)(rgb & 0xFF) / 255.0f;
}

void resourcePackColorPerfect(float& r, float& g, float& b) {
    unpackColor(g_resourcePack.colorPerfect, r, g, b);
}

void resourcePackColorGood(float& r, float& g, float& b) {
    unpackColor(g_resourcePack.colorGood, r, g, b);
}

void resourcePackFxColor(float& r, float& g, float& b) {
    if (g_resourcePack.hitFxTinted) {
        resourcePackColorPerfect(r, g, b);
    } else {
        r = g = b = 1.0f;
    }
}
