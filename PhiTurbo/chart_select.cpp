#include "easing.h"
#include "chart_select.h"
#include "game.h"
#include "render.h"
#include "official_parser.h"
#include <iostream>
#include <cstring>
#include <algorithm>

#ifdef _WIN32
    #include <windows.h>
    #include <direct.h>
    #include <io.h>
    #define MKDIR(path) _mkdir(path)
    #define strcasecmp _stricmp
    #define access _access
    #ifndef F_OK
    #define F_OK 0
    #endif
#else
    #include <dirent.h>
    #include <sys/stat.h>
    #include <unistd.h>
    #define MKDIR(path) mkdir(path, 0777)
#endif

static std::vector<ChartPack> s_chartPacks;
static const char* CHARTS_DIR = "charts";
static const char* EXTRACTED_DIR = "charts_extracted";

static std::vector<std::string> s_cachedJsonFiles;
static std::vector<std::string> s_cachedAudioFiles;
static std::vector<std::string> s_cachedImageFiles;
static std::string s_cachedDir;

static bool directoryExists(const char* path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool createDirectory(const char* path) {
    if (directoryExists(path)) return true;
    return MKDIR(path) == 0;
}

static void scanDirectoryFiles(const char* dirPath,
    std::vector<std::string>& jsonFiles,
    std::vector<std::string>& audioFiles,
    std::vector<std::string>& imageFiles,
    std::vector<std::string>& otherFiles) {
    jsonFiles.clear();
    audioFiles.clear();
    imageFiles.clear();
    otherFiles.clear();

#ifdef _WIN32
    std::string searchPath = std::string(dirPath) + "/*";
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(searchPath.c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const char* name = findData.cFileName;
            size_t len = strlen(name);
            if (len < 5) continue;
            const char* ext = name + len - 4;
            if (ext[0] == '.') {
                if (_stricmp(ext, ".json") == 0 || _stricmp(ext, ".pec") == 0) jsonFiles.push_back(name);
                else if (_stricmp(ext, ".mp3") == 0 || _stricmp(ext, ".wav") == 0 || _stricmp(ext, ".ogg") == 0)
                    audioFiles.push_back(name);
                else if (_stricmp(ext, ".png") == 0 || _stricmp(ext, ".jpg") == 0)
                    imageFiles.push_back(name);
                else
                    otherFiles.push_back(name);
            }
        } while (FindNextFileA(hFind, &findData));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(dirPath);
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type != DT_REG) continue;
            const char* name = entry->d_name;
            size_t len = strlen(name);
            if (len < 5) continue;
            const char* ext = name + len - 4;
            if (ext[0] == '.') {
                if (strcasecmp(ext, ".json") == 0 || strcasecmp(ext, ".pec") == 0) jsonFiles.push_back(name);
                else if (strcasecmp(ext, ".mp3") == 0 || strcasecmp(ext, ".wav") == 0 || strcasecmp(ext, ".ogg") == 0)
                    audioFiles.push_back(name);
                else if (strcasecmp(ext, ".png") == 0 || strcasecmp(ext, ".jpg") == 0)
                    imageFiles.push_back(name);
                else
                    otherFiles.push_back(name);
            }
        }
        closedir(dir);
    }
#endif
}

static std::vector<std::string> listFiles(const char* dirPath, const char* extension) {
    std::vector<std::string> result;
#ifdef _WIN32
    std::string searchPath = std::string(dirPath) + "/*" + extension;
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(searchPath.c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                result.push_back(findData.cFileName);
            }
        } while (FindNextFileA(hFind, &findData));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(dirPath);
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_REG) {
                const char* name = entry->d_name;
                size_t len = strlen(name);
                size_t extLen = strlen(extension);
                if (len > extLen && strcasecmp(name + len - extLen, extension) == 0) {
                    result.push_back(name);
                }
            }
        }
        closedir(dir);
    }
#endif
    return result;
}

static bool extractZip(const std::string& zipPath, const std::string& destDir) {
#ifdef _WIN32
    std::string cmd = "tar -xf \"" + zipPath + "\" -C \"" + destDir + "\" 2>nul";
    return system(cmd.c_str()) == 0;
#else
    std::string cmd = "unzip -o \"" + zipPath + "\" -d \"" + destDir + "\" > /dev/null 2>&1";
    if (system(cmd.c_str()) != 0) {
        cmd = "bsdtar -xf \"" + zipPath + "\" -C \"" + destDir + "\" 2>/dev/null";
        return system(cmd.c_str()) == 0;
    }
    return true;
#endif
}

static void scanDirectoryForCharts(const std::string& dir, std::vector<ChartPack>& packs) {
    ChartPack pack;
    pack.directory = dir;

    if (parsePackInfo(dir, pack.meta)) {
        pack.hasInfoFile = true;
    }

    std::vector<std::string> jsonFiles, audioFiles, imageFiles, otherFiles;
    scanDirectoryFiles(dir.c_str(), jsonFiles, audioFiles, imageFiles, otherFiles);

    if (!jsonFiles.empty()) {
        pack.hasJsonFile = true;
        if (!pack.hasInfoFile) {
            pack.meta.name = jsonFiles[0];
            size_t dotPos = pack.meta.name.find_last_of('.');
            if (dotPos != std::string::npos) {
                pack.meta.name = pack.meta.name.substr(0, dotPos);
            }
        }
    }

    pack.hasAudio = !audioFiles.empty();

    pack.displayName = pack.meta.name;
    pack.levelText = pack.meta.level;
    pack.composer = pack.meta.composer;
    pack.charter = pack.meta.charter;

    if (!pack.displayName.empty() && pack.displayName != "Unknown") {
        packs.push_back(pack);
    }
}

bool scanChartPacks(std::vector<ChartPack>& outPacks) {
    outPacks.clear();
    s_chartPacks.clear();

    createDirectory(CHARTS_DIR);
    createDirectory(EXTRACTED_DIR);

#ifdef _WIN32
    WIN32_FIND_DATAA findData;
    std::string searchPath = std::string(EXTRACTED_DIR) + "/*";
    HANDLE hFind = FindFirstFileA(searchPath.c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (strcmp(findData.cFileName, ".") != 0 && strcmp(findData.cFileName, "..") != 0) {
                    scanDirectoryForCharts(std::string(EXTRACTED_DIR) + "/" + findData.cFileName, outPacks);
                }
            }
        } while (FindNextFileA(hFind, &findData));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(EXTRACTED_DIR);
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_DIR) {
                if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
                    scanDirectoryForCharts(std::string(EXTRACTED_DIR) + "/" + entry->d_name, outPacks);
                }
            }
        }
        closedir(dir);
    }
#endif

    auto pezFiles = listFiles(CHARTS_DIR, ".pez");
    auto zipFiles = listFiles(CHARTS_DIR, ".zip");

    for (const auto& file : pezFiles) {
        std::string packName = file;
        size_t dotPos = packName.find_last_of('.');
        if (dotPos != std::string::npos) packName = packName.substr(0, dotPos);

        std::string extractDir = std::string(EXTRACTED_DIR) + "/" + packName;
        if (!directoryExists(extractDir.c_str())) {
            createDirectory(extractDir.c_str());
            if (extractZip(std::string(CHARTS_DIR) + "/" + file, extractDir)) {
                scanDirectoryForCharts(extractDir, outPacks);
            }
        }
    }

    for (const auto& file : zipFiles) {
        std::string packName = file;
        size_t dotPos = packName.find_last_of('.');
        if (dotPos != std::string::npos) packName = packName.substr(0, dotPos);

        std::string extractDir = std::string(EXTRACTED_DIR) + "/" + packName;
        if (!directoryExists(extractDir.c_str())) {
            createDirectory(extractDir.c_str());
            if (extractZip(std::string(CHARTS_DIR) + "/" + file, extractDir)) {
                scanDirectoryForCharts(extractDir, outPacks);
            }
        }
    }

    scanDirectoryForCharts(CHARTS_DIR, outPacks);

    s_chartPacks = outPacks;
    return !outPacks.empty();
}

int getChartPackCount() { return (int)s_chartPacks.size(); }

const ChartPack* getChartPack(int index) {
    if (index < 0 || index >= (int)s_chartPacks.size()) return nullptr;
    return &s_chartPacks[index];
}

bool loadChart(int packIndex, Chart& outChart) {
    if (packIndex < 0 || packIndex >= (int)s_chartPacks.size()) return false;
    const ChartPack& pack = s_chartPacks[packIndex];
    if (!pack.hasJsonFile) return false;

    std::vector<std::string> jsonFiles, audioFiles, imageFiles, otherFiles;
    scanDirectoryFiles(pack.directory.c_str(), jsonFiles, audioFiles, imageFiles, otherFiles);

    if (jsonFiles.empty()) return false;

    std::string jsonToLoad = jsonFiles[0];
    bool chosen = false;

    // 清单点名了正文文件就直接用它：<id>.rpe.json 这类复合后缀跟音轨基名比不中，
    // 而 jsonFiles[0] 完全可能是 extra.json
    if (!pack.meta.chartPath.empty()) {
        for (const auto& jsonFile : jsonFiles) {
            if (strcasecmp(jsonFile.c_str(), pack.meta.chartPath.c_str()) == 0) {
                jsonToLoad = jsonFile;
                chosen = true;
                break;
            }
        }
    }

    if (!chosen && !pack.meta.songPath.empty()) {
        std::string baseName = pack.meta.songPath;
        size_t dotPos = baseName.find_last_of('.');
        if (dotPos != std::string::npos) {
            baseName = baseName.substr(0, dotPos);
        }

        for (const auto& jsonFile : jsonFiles) {
            std::string jsonBase = jsonFile;
            dotPos = jsonBase.find_last_of('.');
            if (dotPos != std::string::npos) {
                jsonBase = jsonBase.substr(0, dotPos);
            }

            if (jsonBase == baseName) {
                jsonToLoad = jsonFile;
                break;
            }
        }
    }

    return parseChartAutoFromFile(pack.directory + "/" + jsonToLoad, outChart);
}

std::string getSelectedAudioPath(int packIndex) {
    const ChartPack* pack = getChartPack(packIndex);
    if (!pack) return "";

    std::vector<std::string> jsonFiles, audioFiles, imageFiles, otherFiles;
    scanDirectoryFiles(pack->directory.c_str(), jsonFiles, audioFiles, imageFiles, otherFiles);

    if (!audioFiles.empty()) return pack->directory + "/" + audioFiles[0];

    if (!pack->meta.songPath.empty()) {
        std::string fullPath = pack->directory + "/" + pack->meta.songPath;
        if (access(fullPath.c_str(), F_OK) == 0) return fullPath;
    }
    return "";
}

std::string getSelectedBackgroundPath(int packIndex) {
    const ChartPack* pack = getChartPack(packIndex);
    if (!pack) return "";

    if (!pack->meta.backgroundPath.empty()) {
        std::string fullPath = pack->directory + "/" + pack->meta.backgroundPath;
        if (access(fullPath.c_str(), F_OK) == 0) return fullPath;
    }

    std::vector<std::string> jsonFiles, audioFiles, imageFiles, otherFiles;
    scanDirectoryFiles(pack->directory.c_str(), jsonFiles, audioFiles, imageFiles, otherFiles);

    if (!imageFiles.empty()) return pack->directory + "/" + imageFiles[0];
    return "";
}

// ============================================================
// 渲染
// ============================================================

static const float ITEM_PADDING_PX = 15.0f;

void renderChartSelect(int selectedIndex, float scrollOffset) {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, windowWidth, 0, windowHeight, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    // 背景
    glDisable(GL_TEXTURE_2D);
    glColor3f(0.12f, 0.12f, 0.15f);
    glBegin(GL_QUADS);
        glVertex2f(0, 0);
        glVertex2f(windowWidth, 0);
        glVertex2f(windowWidth, windowHeight);
        glVertex2f(0, windowHeight);
    glEnd();

    // 标题
    const char* title = "Select Chart";
    float titleSize = 36.0f * uiScale;
    float titleW = getTextWidth(title, titleSize);
    float titleX = (windowWidth - titleW) * 0.5f;
    float titleY = windowHeight - 65.0f * uiScale;   // 文字竖直中心
    glColor3f(1.0f, 1.0f, 1.0f);
    renderText(title, titleX, titleY, titleSize);

    // 谱面列表
    float listY = titleY - 60.0f * uiScale + scrollOffset;
    float itemH = ITEM_HEIGHT_PX * uiScale;
    float margin = ITEM_MARGIN_PX * uiScale;
    float padding = ITEM_PADDING_PX * uiScale;

    for (int i = 0; i < getChartPackCount(); ++i) {
        const ChartPack* pack = getChartPack(i);
        if (!pack) continue;

        float itemY = listY - i * (itemH + margin);
        if (itemY + itemH < 0 || itemY > windowHeight) continue;

        bool isSelected = (i == selectedIndex);

        if (isSelected) {
            glColor3f(0.3f, 0.5f, 0.8f);
        } else {
            glColor3f(0.2f, 0.2f, 0.25f);
        }

        float itemX = margin;
        float itemW = windowWidth - margin * 2.0f;

        glBegin(GL_QUADS);
            glVertex2f(itemX, itemY);
            glVertex2f(itemX + itemW, itemY);
            glVertex2f(itemX + itemW, itemY + itemH);
            glVertex2f(itemX, itemY + itemH);
        glEnd();

        float textX = itemX + padding;

        // 名称：item 内上半部分
        float nameSize = 22.0f * uiScale;
        float nameCenterY = itemY + itemH * 0.65f;

        glColor3f(1.0f, 1.0f, 1.0f);
        renderUTF8Text(pack->displayName.c_str(), textX, nameCenterY, nameSize);

        // 信息行：item 内下半部分
        char infoStr[256];
        snprintf(infoStr, sizeof(infoStr), "%s  |  %s  |  Charter: %s",
                 pack->levelText.c_str(), pack->composer.c_str(), pack->charter.c_str());

        float infoSize = 16.0f * uiScale;
        float infoCenterY = itemY + itemH * 0.28f;

        glColor3f(0.7f, 0.7f, 0.7f);
        renderUTF8Text(infoStr, textX, infoCenterY, infoSize);
    }

    const char* hint = "Click to select, ESC to back";
    float hintSize = 14.0f * uiScale;
    float hintW = getTextWidth(hint, hintSize);
    glColor3f(0.5f, 0.5f, 0.5f);
    renderText(hint, (windowWidth - hintW) * 0.5f, 20.0f * uiScale, hintSize);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

int handleChartSelectMouse(double mouseX, double mouseY, bool clicked,
                           int currentSelection, float& outScrollOffset) {
    float my = (float)(windowHeight - mouseY);
    float mx = (float)mouseX;

    float titleY = windowHeight - 65.0f * uiScale;
    float listStartY = titleY - 60.0f * uiScale + outScrollOffset;
    float itemH = ITEM_HEIGHT_PX * uiScale;
    float margin = ITEM_MARGIN_PX * uiScale;

    if (clicked) {
        for (int i = 0; i < getChartPackCount(); ++i) {
            float itemY = listStartY - i * (itemH + margin);
            float itemX = margin;
            float itemW = windowWidth - margin * 2.0f;

            if (mx >= itemX && mx <= itemX + itemW &&
                my >= itemY && my <= itemY + itemH) {
                return i;
            }
        }
    }
    return -2;
}
