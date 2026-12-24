#include "config.h"
#include "game.h"
#include "render.h"
#include "chart_parser.h"
#include "file_dialog.h"
#include "result_screen.h"
#include "loading_screen.h"
#include "official_parser.h"
#include "resource_pack.h"
#include "player_data.h"
#include "gfx/debug_capture.h"
#include "platform/platform.h"
#include "pointer_input.h"
#include <iostream>
#include <vector>
#include <cstring>
#include <ctime>
#include <cstdlib>
#include <miniaudio.h>

#ifdef _WIN32
    #include <windows.h>
    #define GLFW_EXPOSE_NATIVE_WIN32
    #include <GLFW/glfw3native.h>
#else
    #include <sys/stat.h>
    #include <dirent.h>
    #include <unistd.h>
#endif

// ============================================================
// 游戏状态
// ============================================================

enum GameState {
    STATE_START_SCREEN,
    STATE_CHART_PREVIEW,   // 已选好谱面：只加载 info + 曲绘，等 Start
    STATE_LOADING,         // 加载界面
    STATE_PLAYING,
    STATE_ENDING,          // 完成后过渡：谱面继续跑，UI 收起、背景变亮
    STATE_RESULT
};

GameState gameState = STATE_START_SCREEN;

// 移动端失焦且当前界面无法暂停时的"冻结"标志：暂停逻辑推进、声音淡出，
// 等焦点回来再解冻。游戏中失焦则走正常 pauseGame()，不置这个标志。
static bool g_frozenByFocus = false;

// ESC 边沿检测：长按 ESC 从预览/游戏返回时，别连着把开始界面也退出
static bool g_escapeDownPrev = false;

// ============================================================
// 结束过渡参数
// ============================================================

static double endingStartTime = 0.0;
static const double ENDING_WAIT_DURATION       = 1.2;   // ① 先等一会
static const double ENDING_TRANSITION_DURATION = 0.7;   // ② UI 收起 + 背景变亮
static const double ENDING_BEFORE_RESULT_DELAY = 0.6;   // ③ 干净画面空档（结算出现前）

// ============================================================
// 结算 → 重开 的黑场过渡
//   淡出：结算画面 → 全黑；到全黑的瞬间直接重开谱面（不进加载界面）
//   淡入：游戏画面从全黑回到正常
// ============================================================

static const double RETRY_FADE_OUT_TIME = 0.35;   // 结算画面淡出到全黑
static const double RETRY_FADE_IN_TIME  = 0.45;   // 游戏画面从全黑淡入

static bool   retryFadeActive    = false;   // 正在淡出，等待“全黑后重开”
static double retryFadeStartTime = 0.0;
static double fadeInStartTime    = 0.0;     // 重开后淡入的起始时刻

// 直接重开当前谱面（跳过加载界面），调用后立刻可渲染游戏画面
static void restartChartDirectly() {
    if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
    if (endingSoundInitialized) ma_sound_stop(&endingSound);

    accumulator       = 0.0;
    pauseState        = PAUSE_NONE;
    pauseOverlayAlpha = 0.0f;
    pauseBlurAmount   = 0.0f;
    uiGlobalAlpha     = 1.0f;
    backgroundDimAlpha = backgroundDimBase;
    resultData        = ResultData();

    loadChartGame(chartState.currentChart);
    beginChartIntro();   // 先播 UI 入场动画，谱面时间/音乐等它播完
}

// UI 入场动画播完 → 从这里开始谱面时间与音乐（同一时刻起，保证音画同步）
static void startChartPlayback() {
    // chartTime = musicTime - offset。offset > 0 时谱面时钟从负值起
    // （音符提前入场，音乐照常第 0 秒播），offset <= 0 时由音频侧延迟起播。
    const double leadIn = chartState.currentChart.meta.offset > 0.0f
                        ? (double)chartState.currentChart.meta.offset : 0.0;
    chartState.chartStartTime   = glfwGetTime() + leadIn;
    chartState.chartCurrentTime = -leadIn;
    accumulator = 0.0;
    startChartAudio(-leadIn);
}

// ============================================================
// 当前加载的谱面
// ============================================================

static Chart loadedChart;
static std::string currentChartDir;
static bool currentChartDirIsTemp = false;

// ============================================================
// 文件解压辅助
// ============================================================

// 解压到指定目录（Windows: cmd + tar）
#ifdef _WIN32
static bool runExtractWin(const std::string& zipPath, const std::string& dir) {
    std::string mkdirCmd = std::string("if not exist \"") + dir + "\" mkdir \"" + dir + "\"";
    system(mkdirCmd.c_str());
    std::string cmd = std::string("tar -xf \"") + zipPath + "\" -C \"" + dir + "\" 2>nul";
    return system(cmd.c_str()) == 0;
}

// 取 exe 所在目录（末尾不带斜杠）
static std::string getExeDir() {
    char exePath[MAX_PATH] = {0};
    DWORD n = GetModuleFileNameA(NULL, exePath, MAX_PATH);
    std::string dir;
    if (n > 0) dir.assign(exePath, exePath + n);
    size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) dir = dir.substr(0, slash);
    return dir;
}
#endif

// 解压到系统临时目录，避免在程序目录留下谱面副本。
static bool extractZipToTemp(const std::string& zipPath, std::string& outDir) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%lu_%lu", (unsigned long)time(NULL),
#ifdef _WIN32
             (unsigned long)GetCurrentProcessId()
#else
             (unsigned long)getpid()
#endif
    );

#ifdef _WIN32
    char tmpPath[MAX_PATH] = {0};
    DWORD tn = GetTempPathA(MAX_PATH, tmpPath);
    if (tn > 0) {
        std::string tempDir = std::string(tmpPath) + "PhiTurbo_" + buf;
        if (runExtractWin(zipPath, tempDir)) {
            outDir = tempDir;
            return true;
        }
    }
    return false;
#else
    const char* tempRoot = getenv("TMPDIR");
    if (!tempRoot || !*tempRoot) tempRoot = "/tmp";
    outDir = std::string(tempRoot) + "/PhiTurbo_" + buf;
    std::string mkdirCmd = std::string("mkdir -p \"") + outDir + "\"";
    system(mkdirCmd.c_str());
    std::string cmd = std::string("unzip -o \"") + zipPath + "\" -d \"" + outDir + "\" > /dev/null 2>&1";
    if (system(cmd.c_str()) != 0) {
        cmd = std::string("bsdtar -xf \"") + zipPath + "\" -C \"" + outDir + "\" 2>/dev/null";
        return system(cmd.c_str()) == 0;
    }
    return true;
#endif
}

static void cleanupTempDirectory(const std::string& path) {
    if (path.empty()) return;

#ifdef _WIN32
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA((path + "\\*").c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(findData.cFileName, ".") == 0 || strcmp(findData.cFileName, "..") == 0) {
                continue;
            }
            std::string child = path + "\\" + findData.cFileName;
            if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                cleanupTempDirectory(child);
            } else {
                SetFileAttributesA(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(child.c_str());
            }
        } while (FindNextFileA(hFind, &findData));
        FindClose(hFind);
    }
    RemoveDirectoryA(path.c_str());
#else
    DIR* dir = opendir(path.c_str());
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
            std::string child = path + "/" + entry->d_name;
            struct stat st;
            if (stat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
                cleanupTempDirectory(child);
            } else {
                unlink(child.c_str());
            }
        }
        closedir(dir);
    }
    rmdir(path.c_str());
#endif
}

static bool isDirectory(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

// 大小写不敏感的后缀比较（ext 必须小写）
static bool endsWithCI(const std::string& name, const char* ext) {
    size_t n = strlen(ext);
    if (name.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        char c = name[name.size() - n + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ext[i]) return false;
    }
    return true;
}

// 只有压缩包需要解压；PE 老谱面的正文没有独特后缀，剩下的路径一律当谱面文件试
static bool isArchivePath(const std::string& path) {
    return endsWithCI(path, ".pez") || endsWithCI(path, ".zip");
}

static std::string findFirstFile(const std::string& dir, const std::string& ext) {
#ifdef _WIN32
    std::string pattern = dir + "\\*" + ext;
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(pattern.c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        std::string result = dir + "\\" + findData.cFileName;
        FindClose(hFind);
        return result;
    }
#else
    DIR* d = opendir(dir.c_str());
    if (d) {
        struct dirent* entry;
        while ((entry = readdir(d)) != NULL) {
            size_t len = strlen(entry->d_name);
            size_t extLen = ext.length();
            if (len > extLen && strcasecmp(entry->d_name + len - extLen, ext.c_str()) == 0) {
                std::string result = dir + "/" + entry->d_name;
                closedir(d);
                return result;
            }
        }
        closedir(d);
    }
#endif
    return "";
}

// 谱面包里的音频/曲绘/清单/噪域旁挂都不可能是谱面正文
static bool isPackAssetFile(const std::string& name) {
    static const char* skip[] = {".mp3", ".wav", ".ogg", ".flac", ".m4a", ".aac", ".opus", ".wma",
                                 ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp",
                                 "info.txt", "info.yml", "info.csv", ".blockarealist.json"};
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); ++i) {
        if (endsWithCI(name, skip[i])) return true;
    }
    return false;
}

// 后缀不可靠时的兜底：目录里剩下的文件逐个试解析，第一个解析成功的就是谱面
static bool probeChartInDirectory(const std::string& dir, Chart& outChart, std::string& outPath) {
    const unsigned long long MAX_PROBE_BYTES = 64ull * 1024ull * 1024ull;
#ifdef _WIN32
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA((dir + "\\*").c_str(), &findData);
    if (hFind == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    do {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (isPackAssetFile(findData.cFileName)) continue;
        unsigned long long size = ((unsigned long long)findData.nFileSizeHigh << 32) |
                                  (unsigned long long)findData.nFileSizeLow;
        if (size == 0 || size > MAX_PROBE_BYTES) continue;
        std::string candidate = dir + "\\" + findData.cFileName;
        Chart probe;
        if (!parseChartAutoFromFile(candidate, probe)) continue;
        outChart = probe;
        outPath = candidate;
        ok = true;
        break;
    } while (FindNextFileA(hFind, &findData));
    FindClose(hFind);
    return ok;
#else
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    bool ok = false;
    struct dirent* entry;
    while ((entry = readdir(d)) != NULL) {
        std::string name = entry->d_name;
        if (name == "." || name == ".." || isPackAssetFile(name)) continue;
        std::string candidate = dir + "/" + name;
        struct stat st;
        if (stat(candidate.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (st.st_size <= 0 || (unsigned long long)st.st_size > MAX_PROBE_BYTES) continue;
        Chart probe;
        if (!parseChartAutoFromFile(candidate, probe)) continue;
        outChart = probe;
        outPath = candidate;
        ok = true;
        break;
    }
    closedir(d);
    return ok;
#endif
}

// ============================================================
// 从目录加载谱面：解析 JSON + 合并 info.txt 元数据
// ============================================================

// ============================================================
// extra.json
// ============================================================
static void loadChartExtra(const std::string& dir, const std::string& chartPath, Chart& chart) {
    const char* names[] = { "extra.json", "Extra.json" };
    std::string found, root = dir;

    for (int i = 0; i < 2 && found.empty(); ++i) {
        std::string tryPath = dir + "/" + names[i];
        if (parseExtraFromFile(tryPath, chart.extra, root, chart)) found = tryPath;
    }
    if (found.empty() && !chartPath.empty()) {
        size_t slash = chartPath.find_last_of("/\\");
        if (slash != std::string::npos) {
            std::string parent = chartPath.substr(0, slash);
            for (int i = 0; i < 2 && found.empty(); ++i) {
                std::string tryPath = parent + "/" + names[i];
                if (parseExtraFromFile(tryPath, chart.extra, parent, chart)) {
                    found = tryPath;
                    root = parent;
                }
            }
        }
    }
    if (found.empty()) return;

    if (chart.extra.effects.empty()) {
        std::cout << "[Main] extra.json (no effects): " << found << std::endl;
        return;
    }
    std::cout << "[Main] extra.json: " << chart.extra.effects.size() << " effect(s), bpm="
              << chart.extra.bpm.size() << " -> " << found << std::endl;
    for (size_t i = 0; i < chart.extra.effects.size(); ++i) {
        const ChartEffect& e = chart.extra.effects[i];
        std::cout << "  [" << i << "] " << (e.shader.empty() ? "(unreadable)" : e.shader)
                  << " " << e.startSec << "~" << e.endSec << "s"
                  << " global=" << (int)e.global << " vars=" << e.vars.size() << std::endl;
    }
}

static bool loadChartFromDirectory(const std::string& dir, Chart& outChart,
                                   const std::string& preferredChart = std::string()) {
    ChartMeta meta;
    bool hasInfo = parsePackInfo(dir, meta);

    std::string chartPath = preferredChart;
    if (!chartPath.empty()) {
        FILE* test = fopen(chartPath.c_str(), "rb");
        if (test) fclose(test);
        else chartPath.clear();
    }
    // 清单直接给了谱面正文的名字就照用它
    // 拿音轨基名 + .json 拼不出来，只能靠下面的逐个试解析兜底
    if (chartPath.empty() && !meta.chartPath.empty()) {
        std::string tryPath = dir + "/" + meta.chartPath;
        FILE* test = fopen(tryPath.c_str(), "rb");
        if (test) { fclose(test); chartPath = tryPath; }
    }
    if (chartPath.empty() && !meta.name.empty() && !meta.songPath.empty()) {
        std::string baseName = meta.songPath;
        size_t dotPos = baseName.find_last_of('.');
        if (dotPos != std::string::npos) baseName = baseName.substr(0, dotPos);

        // 谱面一般与音轨同名：先 .json（RPE/官谱）、.pec（PE 老格式），最后无扩展名
        static const char* chartExts[] = {".json", ".pec", ""};
        for (int i = 0; i < 3; ++i) {
            std::string tryPath = dir + "/" + baseName + chartExts[i];
            FILE* test = fopen(tryPath.c_str(), "rb");
            if (test) { fclose(test); chartPath = tryPath; break; }
        }
    }
    if (chartPath.empty()) chartPath = findFirstFile(dir, ".json");
    if (chartPath.empty()) chartPath = findFirstFile(dir, ".pec");

    bool parsed = false;
    if (!chartPath.empty()) {
        std::cout << "[Main] Loading chart: " << chartPath << std::endl;
        parsed = parseChartAutoFromFile(chartPath, outChart);
        if (!parsed) std::cerr << "[Main] Failed to parse: " << chartPath << std::endl;
    }
    // 压缩包里的 PE 谱面正文没有固定后缀，只能逐个试解析
    if (!parsed && preferredChart.empty()) {
        if (!probeChartInDirectory(dir, outChart, chartPath)) {
            std::cerr << "[Main] No readable chart file found in: " << dir << std::endl;
            return false;
        }
        std::cout << "[Main] Probed chart file: " << chartPath << std::endl;
        parsed = true;
    }
    if (!parsed) return false;

    loadChartExtra(dir, chartPath, outChart);

    if (hasInfo) {
        if (!meta.name.empty())            outChart.meta.name           = meta.name;
        if (!meta.level.empty())           outChart.meta.level          = meta.level;
        if (!meta.composer.empty())        outChart.meta.composer       = meta.composer;
        if (!meta.charter.empty())         outChart.meta.charter        = meta.charter;
        if (!meta.illustrator.empty())     outChart.meta.illustrator    = meta.illustrator;
        if (!meta.songPath.empty())        outChart.meta.songPath       = meta.songPath;
        if (!meta.backgroundPath.empty())  outChart.meta.backgroundPath = meta.backgroundPath;
        if (!meta.chartPath.empty())       outChart.meta.chartPath      = meta.chartPath;
        if (meta.difficulty > 0)           outChart.meta.difficulty     = meta.difficulty;
        if (meta.duration > 0.0f)          outChart.meta.duration       = meta.duration;
        if (meta.offset != 0.0f)           outChart.meta.offset         = meta.offset;
        if (!meta.tip.empty())             outChart.meta.tip            = meta.tip;
        if (meta.aspectRatio > 0.0f)       outChart.meta.aspectRatio    = meta.aspectRatio;
        if (meta.lineLength > 0.0f)        outChart.meta.lineLength     = meta.lineLength;
        if (meta.backgroundDim >= 0.0f)    outChart.meta.backgroundDim  = meta.backgroundDim;
    }

    if (outChart.meta.difficulty <= 0) {
        const std::string& lv = outChart.meta.level;
        int parsed = 0; bool found = false;
        for (char c : lv) {
            if (c >= '0' && c <= '9') { parsed = parsed * 10 + (c - '0'); found = true; }
            else if (found) break;
        }
        outChart.meta.difficulty = found ? parsed : 0;
    }
    
    // 兜底：若 duration 仍为 0（比如 RPE 也没写、官谱解析前又没赋值），
	//   从最后一个 note 的 endTime 换算成秒
	if (outChart.meta.duration <= 0.0f && !outChart.judgeLines.empty()) {
	    float lastSec = 0.0f;
	    for (const auto& line : outChart.judgeLines) {
	        for (const auto& n : line.notes) {
	            float endSec = outChart.timeToSeconds(n.endTime);
	            if (endSec > lastSec) lastSec = endSec;
	        }
	    }
	    if (lastSec > 0.0f) {
	        outChart.meta.duration = lastSec + 2.0f;
	        std::cerr << "[Main] Fallback duration = "
	                  << outChart.meta.duration << " sec" << std::endl;
	    }
	}
	
	    std::cerr << "[Main] Merged meta:" << std::endl;
	    std::cerr << "  name        = [" << outChart.meta.name           << "]" << std::endl;
	    std::cerr << "  composer    = [" << outChart.meta.composer       << "]" << std::endl;
	    std::cerr << "  charter     = [" << outChart.meta.charter        << "]" << std::endl;
	    std::cerr << "  illustrator = [" << outChart.meta.illustrator    << "]" << std::endl;
	    std::cerr << "  level       = [" << outChart.meta.level          << "]" << std::endl;
	    std::cerr << "  songPath    = [" << outChart.meta.songPath       << "]" << std::endl;
	    std::cerr << "  bgPath      = [" << outChart.meta.backgroundPath << "]" << std::endl;
	    std::cerr << "  duration    = [" << outChart.meta.duration       << "]" << std::endl;
    return true;
}

static std::string findAudioInDirectory(const std::string& dir) {
    const char* exts[] = {".mp3", ".wav", ".ogg", ".flac", ".m4a", ".aac", ".opus", ".wma"};
    for (int i = 0; i < 8; i++) {
        std::string result = findFirstFile(dir, exts[i]);
        if (!result.empty()) return result;
    }
    return "";
}

static std::string findBackgroundInDirectory(const std::string& dir) {
    const char* exts[] = {".png", ".jpg", ".jpeg", ".bmp"};
    for (int i = 0; i < 4; i++) {
        std::string result = findFirstFile(dir, exts[i]);
        if (!result.empty()) return result;
    }
    return "";
}

// ============================================================
// 加载并进入加载界面
// ============================================================

// ============================================================
// 谱面包准备：目录直接用，压缩包解压到临时目录
//   选谱分两段：预览阶段只做"解压 + 读 info + 读曲绘"，
//   Start 之后才由 startChartFromPack 解析 json / pec 等谱面正文。
// ============================================================

static bool resolveChartPack(const std::string& filePath,
                             std::string& outDir,
                             std::string& outPreferredChart,
                             bool& outExtractedTemp) {
    outDir.clear();
    outPreferredChart.clear();
    outExtractedTemp = false;

    if (isDirectory(filePath)) {
        outDir = filePath;
        std::cerr << "[Main] Using directory directly: " << outDir << std::endl;
        return true;
    }

    if (!isArchivePath(filePath)) {
        // 散落的谱面文件：父目录当谱面包，音轨/曲绘仍从那里找
        size_t slash = filePath.find_last_of("/\\");
        outPreferredChart = filePath;
        outDir = (slash == std::string::npos) ? "." : filePath.substr(0, slash);
        std::cerr << "[Main] Using loose chart file: " << outPreferredChart
                  << " (pack dir: " << outDir << ")" << std::endl;
        return true;
    }

    std::cerr << "[Main] Extracting ZIP: " << filePath << std::endl;
    if (!extractZipToTemp(filePath, outDir)) {
        if (!outDir.empty()) cleanupTempDirectory(outDir);
        std::cerr << "[Main] ERROR: Failed to extract: " << filePath << std::endl;
        outDir.clear();
        return false;
    }
    outExtractedTemp = true;
    std::cerr << "[Main] Extracted to: " << outDir << std::endl;
    return true;
}

// 解析谱面正文 + 音频 + 曲绘 → 进加载界面（真正的重活，只在 Start 之后跑）
static bool startChartFromPack(const std::string& extractDir,
                               const std::string& preferredChart,
                               bool extractedTemp) {
    if (!loadChartFromDirectory(extractDir, loadedChart, preferredChart)) {
        if (extractedTemp) cleanupTempDirectory(extractDir);
        std::cerr << "[Main] ERROR: Failed to load chart from: " << extractDir << std::endl;
        return false;
    }
    std::cerr << "[Main] Chart loaded successfully! " << std::endl;
	std::cerr << "  name        = " << loadedChart.meta.name        << std::endl;
	std::cerr << "  composer    = " << loadedChart.meta.composer    << std::endl;
	std::cerr << "  charter     = " << loadedChart.meta.charter     << std::endl;
	std::cerr << "  illustrator = " << loadedChart.meta.illustrator << std::endl;
	std::cerr << "  level       = " << loadedChart.meta.level       << std::endl;
	std::cerr << "  songPath    = " << loadedChart.meta.songPath    << std::endl;
	std::cerr << "  bgPath      = " << loadedChart.meta.backgroundPath << std::endl;
	std::cerr << "  duration    = " << loadedChart.meta.duration    << std::endl;

    // 停止 / 卸载任何之前的音频
    // 先摘掉挂在旧 bgmSound 输出上的低通节点，滤波器会在新声音起播时重新挂接
    onBgmSoundReplaced();
    if (bgmSoundInitialized) {
        ma_sound_stop(&bgmSound);
        ma_sound_uninit(&bgmSound);
        bgmSoundInitialized = false;
    }

    if (currentChartDirIsTemp) {
        cleanupTempDirectory(currentChartDir);
    }
    currentChartDir = extractDir;
    currentChartDirIsTemp = extractedTemp;
    setChartTextureRoot(extractDir.c_str());

    std::cerr << "[Main] Files in " << extractDir << ":" << std::endl;
    {
        std::vector<std::string> js, au, im, ot;
        // 复用 chart_select.cpp 里的逻辑不太方便，这里简单列一下
#ifdef _WIN32
        std::string searchPath = extractDir + "/*";
        WIN32_FIND_DATAA findData;
        HANDLE hFind = FindFirstFileA(searchPath.c_str(), &findData);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                    std::cerr << "  " << findData.cFileName << std::endl;
            } while (FindNextFileA(hFind, &findData));
            FindClose(hFind);
        }
#else
        DIR* d = opendir(extractDir.c_str());
        if (d) {
            struct dirent* e;
            while ((e = readdir(d)) != NULL) {
                if (e->d_type == DT_REG)
                    std::cerr << "  " << e->d_name << std::endl;
            }
            closedir(d);
        }
#endif
    }

    // ============================================================
    // 音频：优先使用 info.txt 里的 songPath
    // ============================================================
    std::string audioPath;
    if (!loadedChart.meta.songPath.empty()) {
        std::string tryPath = extractDir + "/" + loadedChart.meta.songPath;
        FILE* ftest = fopen(tryPath.c_str(), "rb");
        if (ftest) {
            fclose(ftest);
            audioPath = tryPath;
            std::cerr << "[Main] Using songPath from info.txt: " << audioPath << std::endl;
        } else {
            std::cerr << "[Main] WARN: songPath not found on disk: " << tryPath << std::endl;
        }
    }
    if (audioPath.empty()) {
        audioPath = findAudioInDirectory(extractDir);
        if (!audioPath.empty())
            std::cerr << "[Main] Fallback: found audio in dir: " << audioPath << std::endl;
    }

    bool bgmLoaded = false;
    if (!audioPath.empty()) {
        std::cerr << "[Main] Loading BGM: " << audioPath << std::endl;
        // 不用 STREAM：流式 Vorbis 每次 seek 都要丢掉已解码页并从头重扫文件，
        // 实测会让音乐静音 0.3~0.8 秒，而这段时间谱面时钟照走 → 回退/继续后永久滞后
        ma_result res = ma_sound_init_from_file(&audioEngine, audioPath.c_str(),
            MA_SOUND_FLAG_ASYNC,
            NULL, NULL, &bgmSound);
        if (res == MA_SUCCESS) {
            ma_sound_set_looping(&bgmSound, MA_FALSE);
            bgmSoundInitialized = true;
            bgmLoaded = true;
            std::cerr << "[Main] BGM loaded OK" << std::endl;
        } else {
            std::cerr << "[Main] ERROR: ma_sound_init_from_file failed, code="
                      << (int)res << std::endl;
        }
    } else {
        std::cerr << "[Main] ERROR: No audio file found!" << std::endl;
    }

    // 背景
    if (bgTexture != 0) { glDeleteTextures(1, &bgTexture); bgTexture = 0; }
    std::string bgPath;
    if (!loadedChart.meta.backgroundPath.empty()) {
        std::string tryPath = extractDir + "/" + loadedChart.meta.backgroundPath;
        FILE* ftest = fopen(tryPath.c_str(), "rb");
        if (ftest) { fclose(ftest); bgPath = tryPath; }
    }
    if (bgPath.empty()) bgPath = findBackgroundInDirectory(extractDir);
    if (!bgPath.empty()) bgTexture = loadTexture(bgPath.c_str(), &bgTextureW, &bgTextureH);
    rebuildBackgroundBlurTexture();

    chartState.hasBgmAudio = bgmLoaded;
    chartState.musicDuration = 0.0f;
    if (bgmLoaded) {
        ma_sound_get_length_in_seconds(&bgmSound, &chartState.musicDuration);
    }

    // 不再立刻 loadChartGame / 播放音频 → 先进加载界面
    startLoadingScreen(loadedChart);
    gameState = STATE_LOADING;

    return true;
}

// 一步到位的入口：解包 → 解析正文 / 音频 / 曲绘 → 进加载界面
// 只给 PHI_TEST_CHART、移动端 autotest 等自动化入口用（跳过预览页）
static bool loadAndPlayChart(const std::string& filePath) {
    std::cerr << "[Main] loadAndPlayChart: " << filePath << std::endl;

    std::string dir, preferred;
    bool temp = false;
    if (!resolveChartPack(filePath, dir, preferred, temp)) return false;
    return startChartFromPack(dir, preferred, temp);
}

// ============================================================
// 谱面预览：选好谱面后只读 info + 曲绘，谱面正文等 Start 再解析
// ============================================================

static std::string previewPackDir;             // 预览中的谱面包目录
static std::string previewPreferredChart;      // 散落谱面文件时为具体文件
static bool        previewPackIsTemp = false;  // 目录是解压出来的临时副本

// 曲绘：先按 info 的 backgroundPath，再按扩展名在包里找
static std::string findCoverInPack(const std::string& dir, const ChartMeta& meta) {
    if (!meta.backgroundPath.empty()) {
        std::string tryPath = dir + "/" + meta.backgroundPath;
        FILE* ftest = fopen(tryPath.c_str(), "rb");
        if (ftest) { fclose(ftest); return tryPath; }
    }
    return findBackgroundInDirectory(dir);
}

// 换曲绘贴图（旧图一并释放），失败则留空
static void loadPreviewCover(const std::string& path) {
    if (bgTexture != 0) { glDeleteTextures(1, &bgTexture); bgTexture = 0; }
    if (!path.empty()) bgTexture = loadTexture(path.c_str(), &bgTextureW, &bgTextureH);
    rebuildBackgroundBlurTexture();
}

static bool beginChartPreview(const std::string& filePath) {
    std::cerr << "[Main] beginChartPreview: " << filePath << std::endl;

    std::string dir, preferred;
    bool temp = false;
    if (!resolveChartPack(filePath, dir, preferred, temp)) return false;

    // 只读清单：谱面正文（json / pec / …）一个字节都不碰
    ChartMeta meta;
    const bool hasInfo = parsePackInfo(dir, meta);
    if (!hasInfo || meta.name.empty() || meta.name == "Unknown") {
        // 没有清单（或没写名字）就拿文件名兜底，别让标题显示 Unknown
        size_t slash = filePath.find_last_of("/\\");
        std::string base = (slash == std::string::npos) ? filePath : filePath.substr(slash + 1);
        size_t dot = base.find_last_of('.');
        if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
        meta.name = base.empty() ? "Untitled" : base;
    }
    std::cerr << "[Main] Preview info: name=[" << meta.name << "] from "
              << (hasInfo ? "info" : "filename") << std::endl;

    loadPreviewCover(findCoverInPack(dir, meta));

    // 记住这一份，等 Start 再接着解析
    if (previewPackIsTemp && previewPackDir != dir) cleanupTempDirectory(previewPackDir);
    previewPackDir        = dir;
    previewPreferredChart = preferred;
    previewPackIsTemp     = temp;

    // 难度文本：info 的 Level 优先，没写就退回 difficulty 数值，再兜底 "?"
    std::string diffText = meta.level;
    if (diffText.empty() || diffText == "?") {
        if (meta.difficulty > 0) diffText = std::to_string(meta.difficulty);
        else diffText = "?";
    }
    startScreenBeginPreview(meta.name.c_str(), diffText.c_str());
    gameState = STATE_CHART_PREVIEW;
    return true;
}

// Start：把预览时准备好的谱面包交给原有加载流程（这里才读 json / pec）
static void commitChartPreview() {
    if (previewPackDir.empty()) return;

    const std::string dir  = previewPackDir;
    const std::string pref = previewPreferredChart;
    const bool temp        = previewPackIsTemp;
    previewPackDir.clear();
    previewPreferredChart.clear();
    previewPackIsTemp = false;

    startScreenExitPreview();
    if (!startChartFromPack(dir, pref, temp)) {
        // 正文解析失败就退回开始界面，别停在空白预览页
        gameState = STATE_START_SCREEN;
    }
}

// ESC：放弃这次选择，顺手删掉解压出来的临时目录
static void cancelChartPreview() {
    if (previewPackIsTemp) cleanupTempDirectory(previewPackDir);
    previewPackDir.clear();
    previewPreferredChart.clear();
    previewPackIsTemp = false;
    startScreenExitPreview();
    gameState = STATE_START_SCREEN;
}

// ============================================================
// 移动端异步文件选择
//   Android 的选择器是独立 Activity：C++ 侧在输入回调里阻塞等待的话，
//   native_app_glue 永远走不到 finishInputEvent，系统 5 秒后判「应用无响应」。
//   所以这里只记下"要选什么"，等结果由主循环轮询回来后再执行。
// ============================================================

enum PendingPick { PP_NONE = 0, PP_CHART_FILE, PP_CHART_FOLDER, PP_RES_PACK, PP_AVATAR };

static PendingPick g_pendingPick      = PP_NONE;
static double       g_pendingPickTime = 0.0;

// 返回 true 表示"已发起异步选择，调用方直接返回即可"
static bool beginPick(PendingPick kind) {
#if PHI_ASYNC_PICK
    if (g_pendingPick != PP_NONE) return true;    // 已有请求在途，别叠加
    if (!pfPickStart("*/*")) return true;         // 发起失败也不能阻塞
    g_pendingPick      = kind;
    g_pendingPickTime  = glfwGetTime();
    std::cerr << "[Pick] 发起异步选择 kind=" << (int)kind << std::endl;
    return true;
#else
    (void)kind;
    return false;
#endif
}

// ============================================================
// 鼠标回调（只保留 UI 交互）
// ============================================================

void cursorPositionCallback(GLFWwindow* window, double x, double y) {
    (void)window;
    setManualCursorPosition((float)x, (float)y);   // UI 悬浮光标（判定走指针事件）
#if !PHI_PLATFORM_MOBILE
    pfGlfwCursorPos(x, y);                        // 桌面上所有按住的键一起更新坐标
#endif
}

// 开始界面玩家名输入：桌面是真实键盘回调，移动端由软键盘桥接层转成同样的回调
void charCallback(GLFWwindow* window, unsigned int codepoint) {
    (void)window;
    // 预览页保持的是同一个开始界面，输入框同样可编辑
    if (gameState == STATE_START_SCREEN || gameState == STATE_CHART_PREVIEW)
        startScreenPlayerChar(codepoint);
}

void keyCallback(GLFWwindow* window, int key, int scancode, int action, int mods) {
    (void)window;
    (void)scancode;
    (void)mods;
    if (gameState == STATE_START_SCREEN || gameState == STATE_CHART_PREVIEW)
        startScreenPlayerKey(key, action);
}

void mouseButtonCallback(GLFWwindow* window, int button, int action, int mods) {
    (void)mods;

    // 桌面：左键 / 右键 / 中键各自成为一个独立判定指针。
    // 移动端的多指事件由 platform 层直接入队，不走这里。
#if !PHI_PLATFORM_MOBILE
    double px, py;
    glfwGetCursorPos(window, &px, &py);
    pfGlfwMouseButton(button, action, px, py);
#endif

    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
        return;   // 判定松手交给指针 UP 事件
    }
    if (action != GLFW_PRESS) return;

    double mx, my;
    glfwGetCursorPos(window, &mx, &my);
    setManualCursorPosition((float)mx, (float)my);
    my = windowHeight - my;

    if (gameState == STATE_START_SCREEN && startScreenResourcePackPress(mx, my)) {
        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            // 右键：忘掉当前资源包，回到内置 assets/
            resourcePackClearSaved();
            resourcePackLoadSaved();
            reloadResourcePackTextures();
            reloadResourcePackSounds();
        } else if (button == GLFW_MOUSE_BUTTON_LEFT) {
            if (beginPick(PP_RES_PACK)) return;   // 移动端：异步，结果由主循环接
            std::string selectedFile = openFileDialog(
                "Select Resource Pack (ZIP)",
                "Resource Pack\0*.zip\0All Files\0*.*\0\0"
            );
            if (!selectedFile.empty()) {
                // 坏包会先删掉旧解压目录：失败时重载上次有效的包，别让贴图/音效和
                // g_resourcePack 状态对不上
                if (resourcePackLoad(selectedFile)) {
                    resourcePackSave(selectedFile);
                } else {
                    resourcePackLoadSaved();
                }
                reloadResourcePackTextures();
                reloadResourcePackSounds();
            }
        }
        return;
    }

    if (button != GLFW_MOUSE_BUTTON_LEFT) return;

    // ---- 谱面预览：界面仍是开始界面，只有 Start 额外接管 ----
    // 其余点击继续走下面开始界面的原有逻辑（玩家信息 / 音量 / 勾选 / 重新选谱）
    if (gameState == STATE_CHART_PREVIEW) {
        if (startScreenPreviewPress(mx, my) == START_PREVIEW_START) {
            commitChartPreview();
            return;
        }
    }

    // ---- 开始界面玩家信息：头像 / 输入框 / 吸附滑动条 ----
    if (gameState == STATE_START_SCREEN || gameState == STATE_CHART_PREVIEW) {
        const StartPlayerHit hit = startScreenPlayerPress(mx, my);
        if (hit == START_PLAYER_AVATAR) {
            startScreenPlayerBlurText();
            if (beginPick(PP_AVATAR)) return;   // 移动端：异步，结果由主循环接
            std::string picked = openFileDialog(
                "Select Avatar (PNG / JPG / BMP)",
                "Images\0*.png;*.jpg;*.jpeg;*.bmp\0All Files\0*.*\0\0"
            );
            if (!picked.empty()) playerDataSetAvatar(picked);
            return;
        }
        if (hit != START_PLAYER_NONE) return;
    }

    if (gameState == STATE_PLAYING) {
        // UI 排在宽高比限制后的演奏区里，命中判据换算到同一坐标系
        const float ux = (float)mx - (float)playfieldViewportX;
        if (isPauseButtonAt(ux, (float)my)) {
            if (!chartIntroActive) togglePause();   // 入场动画期间不允许暂停
            return;
        }

        if (pauseState == PAUSE_PAUSED) {
		    const float BTN_BASE = 70.0f * uiScale;   // 原来 80，缩小一点
		    const float BTN_GAP  = 40.0f * uiScale;
		
		    auto calcSize = [](int tw, int th, float base, float& w, float& h) {
		        if (tw > 0 && th > 0) {
		            float aspect = (float)tw / (float)th;
		            if (aspect >= 1.0f) { w = base * aspect; h = base; }
		            else                { w = base;          h = base / aspect; }
		        } else {
		            w = base; h = base;
		        }
		    };
		
		    float backW, backH, restartW, restartH, resumeW, resumeH;
		    calcSize(texBackW,    texBackH,    BTN_BASE, backW,    backH);
		    calcSize(texRestartW, texRestartH, BTN_BASE, restartW, restartH);
		    calcSize(texResumeW,  texResumeH,  BTN_BASE, resumeW,  resumeH);
		
		    float totalWidth = backW + restartW + resumeW + BTN_GAP * 2.0f;
		    float startX     = ((float)playfieldViewportW - totalWidth) * 0.5f;
		    float centerY    = windowHeight * 0.5f;
		
		    // 返回
		    {
		        float bx = startX;
		        float by = centerY - backH * 0.5f;
		        if (ux >= bx && ux <= bx + backW &&
		            my >= by && my <= by + backH) {
		            gameState = STATE_START_SCREEN;
		            resetChartGame();
		            pauseState = PAUSE_NONE;
                    if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
		            return;
		        }
		    }
		
		    // 重开
		    {
		        float bx = startX + backW + BTN_GAP;
		        float by = centerY - restartH * 0.5f;
		        if (ux >= bx && ux <= bx + restartW &&
		            my >= by && my <= by + restartH) {
		            if (chartState.chartLoaded) {
		                loadChartGame(chartState.currentChart);
		                beginChartIntro();   // 重开也先播 UI 入场动画
		            }
		            pauseState = PAUSE_NONE;
		            return;
		        }
		    }
		
		    // 继续
		    {
		        float bx = startX + backW + BTN_GAP + restartW + BTN_GAP;
		        float by = centerY - resumeH * 0.5f;
		        if (ux >= bx && ux <= bx + resumeW &&
		            my >= by && my <= by + resumeH) {
		            resumeWithCountdown();
		            return;
		        }
		    }
		}
    }

    // 演奏中的按下不再在这里驱动判定：统一由主循环消费指针事件，
    // 这样多指（Android/iOS）与左/右/中键（桌面）都能独立判定。
    if (gameState == STATE_RESULT) {
        if (retryFadeActive) return;   // 淡出过程中忽略点击，避免重复触发

        switch (handleResultScreenClick(mx, my)) {
            // 左：重开同一谱面（黑场淡出 → 直接进游戏，不走加载界面）
            case RESULT_BTN_RETRY: {
                if (chartState.chartLoaded) {
                    if (endingSoundInitialized) ma_sound_stop(&endingSound);   // 淡出期间静音
                    retryFadeActive    = true;
                    retryFadeStartTime = glfwGetTime();
                    screenFadeAlpha    = 0.0f;
                }
                return;
            }

            // 右：返回开始界面
            case RESULT_BTN_PROCEED: {
                gameState = STATE_START_SCREEN;
                resetChartGame();
                screenFadeAlpha = 0.0f;
                if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
                if (endingSoundInitialized) ma_sound_stop(&endingSound);   
                return;
            }

            default:
                return;
        }
    }

    if (gameState == STATE_START_SCREEN || gameState == STATE_CHART_PREVIEW) {
        if (startScreenSliderPress(mx, my)) return;   // 音量滑动条优先，命中即消费
        if (startScreenCheckPress(mx, my)) return;    // 勾选框（AP/FC 提示器、双押提示）

        float btnW = START_BTN_W_PX * uiScale;
        float btnH = START_BTN_H_PX * uiScale;
        float gap  = START_BTN_GAP_PX * uiScale;
        float btnX = (windowWidth - btnW) * 0.5f;
        float folderBtnY = (windowHeight - (btnH * 2.0f + gap)) * 0.5f;
        float fileBtnY   = folderBtnY + btnH + gap;

        bool inX = (mx >= btnX && mx <= btnX + btnW);

        // 未打包谱面：直接选目录（选好先进预览，Start 之后才解析正文）
        if (inX && my >= folderBtnY && my <= folderBtnY + btnH) {
            if (beginPick(PP_CHART_FOLDER)) return;
            std::string selectedDir = selectFolderDialog("Select Chart Folder");
            if (!selectedDir.empty()) beginChartPreview(selectedDir);
            return;
        }

        if (inX && my >= fileBtnY && my <= fileBtnY + btnH) {
            if (beginPick(PP_CHART_FILE)) return;
            std::string selectedFile = openFileDialog(
                "Select Chart File (PEZ / RPEN / ZIP / PEC / JSON)",
                "Chart Files\0*.pez;*.zip;*.pec;*.json\0All Files\0*.*\0\0"
            );

            if (!selectedFile.empty()) {
                beginChartPreview(selectedFile);
            }
        }
    }
}

// ============================================================
// 固定步长推进谱面时间（PLAYING 与 ENDING 前半段共用）
// ============================================================

static void advanceChartTime(double frameTime) {
    accumulator += frameTime;

    int updateCount = 0;
    while (accumulator >= FIXED_TIMESTEP && updateCount < MAX_UPDATES_PER_FRAME) {
        chartState.chartCurrentTime += FIXED_TIMESTEP;
        updateChartGame(FIXED_TIMESTEP);
        updateNotes(FIXED_TIMESTEP);
        if (HIT_EFFECTS_ENABLED) updateHitEffects(FIXED_TIMESTEP);
        accumulator -= FIXED_TIMESTEP;
        updateCount++;
    }

    if (accumulator > FIXED_TIMESTEP * MAX_UPDATES_PER_FRAME) {
        accumulator = 0.0;
        chartState.chartCurrentTime = (float)(glfwGetTime() - chartState.chartStartTime);
    }

    updateNoteActivation();
    updateActiveNotePositions();
}

// ============================================================
// 异步选择结果的落地：主循环每帧调一次
// ============================================================

static void applyPickedPath(PendingPick kind, const std::string& path) {
    std::cerr << "[Pick] 得到路径: " << path << std::endl;

    switch (kind) {
        case PP_RES_PACK:
            // 坏包会先删掉旧解压目录：失败时重载上次有效的包，
            // 别让贴图/音效和 g_resourcePack 状态对不上
            if (resourcePackLoad(path)) {
                resourcePackSave(path);
            } else {
                resourcePackLoadSaved();
            }
            reloadResourcePackTextures();
            reloadResourcePackSounds();
            break;

        case PP_CHART_FILE:
        case PP_CHART_FOLDER:
            // 选好谱面先进预览（只读 info + 曲绘），Start 之后才解析正文
            beginChartPreview(path);
            break;

        case PP_AVATAR:
            playerDataSetAvatar(path);
            break;

        default:
            break;
    }
}

static void pollPendingPick() {
#if PHI_ASYNC_PICK
    if (g_pendingPick == PP_NONE) return;

    std::string path;
    const int st = pfPickPoll(path);

    if (st == 0) {
        // 保险丝：选择器被杀/悬空时别一直挂着
        if (glfwGetTime() - g_pendingPickTime > 300.0) {
            std::cerr << "[Pick] 超时，放弃本次选择" << std::endl;
            g_pendingPick = PP_NONE;
        }
        return;
    }

    const PendingPick kind = g_pendingPick;
    g_pendingPick = PP_NONE;

    if (st == 1 && !path.empty()) {
        applyPickedPath(kind, path);
    } else {
        std::cerr << "[Pick] 取消" << std::endl;
    }
#endif
}

// ============================================================
// 指针事件消费：每帧把平台层攒下的多指/多键事件喂给判定层
// ============================================================

static void processPointerEvents() {
    // 与 pointer_input.cpp 的队列上限一致：一次取空，避免把 UP 留到下一帧
    PhiPointerEvent evs[256];
    const int n = pfPollPointers(evs, 256);

    const bool judging = gameState == STATE_PLAYING &&
                         pauseState == PAUSE_NONE && !chartIntroActive;

    for (int i = 0; i < n; ++i) {
        const PhiPointerEvent& e = evs[i];

        // 松手任何状态都要处理，否则切界面 / 暂停后会残留"按住"的槽位
        if (e.action == PHI_POINTER_UP) {
            setManualPointerUp(e.id);
            continue;
        }
        if (!judging) continue;

        // 暂停按钮区域是 UI，不该顺手把下面的音符打掉
        const float ux = e.x - (float)playfieldViewportX;
        const float uy = (float)windowHeight - e.y;
        if (e.action == PHI_POINTER_DOWN && isPauseButtonAt(ux, uy)) continue;

        if (e.action == PHI_POINTER_DOWN) {
            setManualPointerDown(e.id, e.x, e.y);
        } else if (e.action == PHI_POINTER_MOVE) {
            setManualPointerMove(e.id, e.x, e.y);
        }
    }
}

// ============================================================
// 移动端软键盘：编辑框获得/失去焦点时开关底部原生输入框，
// 输入完成后一次性取回最终文本。桌面两个 pf 函数都是空实现，无需平台分支。
// ============================================================
static void pollTextInput() {
#if PHI_PLATFORM_MOBILE
    static bool wasFocused = false;
    const bool focused = startScreenPlayerTextFocused();
    if (focused != wasFocused) {
        if (focused) pfShowTextInput(true, startScreenPlayerEditText().c_str());
        else         pfShowTextInput(false, nullptr);
        wasFocused = focused;
    }
#endif
    pfPollTextInput();
}

// ============================================================
// 主函数
// ============================================================

// 三端共用的游戏主函数：桌面由 main() 调用，Android 由 android_main() 调用
int phiMain() {
    if (!glfwInit()) {
        std::cerr << "GLFW init failed" << std::endl;
        return -1;
    }
    // 三端统一走「现代 GL + 固定管线兼容层」：桌面要 3.3 core，
    // 移动端由 EGL/GLES3 提供同样的能力。
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if PHI_PLATFORM_MACOS
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
    glfwWindowHint(GLFW_STENCIL_BITS, 8);
	glfwWindowHint(GLFW_DEPTH_BITS,   24);   // 顺便固定深度位，避免平台差异
    glfwWindowHint(GLFW_SAMPLES, MSAA_SAMPLES);
    GLFWwindow* window = glfwCreateWindow(windowWidth, windowHeight, "Phi Turbo", NULL, NULL);
    if (!window) {
        // 驱动给不出多重采样缓冲时退回无 MSAA，别让窗口直接开不了
        glfwWindowHint(GLFW_SAMPLES, 0);
        window = glfwCreateWindow(windowWidth, windowHeight, "Phi Turbo", NULL, NULL);
    }
    if (!window) {
        glfwTerminate();
        return -1;
    }
#ifdef _WIN32
    HWND nativeWindow = glfwGetWin32Window(window);
    std::string iconPath = getExeDir() + "\\res\\phi.ico";
    HICON bigIcon = (HICON)LoadImageA(
        NULL, iconPath.c_str(), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    HICON smallIcon = (HICON)LoadImageA(
        NULL, iconPath.c_str(), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);
    if (bigIcon) {
        SendMessageA(nativeWindow, WM_SETICON, ICON_BIG, (LPARAM)bigIcon);
    }
    if (smallIcon) {
        SendMessageA(nativeWindow, WM_SETICON, ICON_SMALL, (LPARAM)smallIcon);
    }
    if (!bigIcon || !smallIcon) {
        std::cerr << "Failed to load window icon: " << iconPath << std::endl;
    }
#endif
    glfwMakeContextCurrent(window);
    glfwSetFramebufferSizeCallback(window, framebufferSizeCallback);
    glfwSetCursorPosCallback(window, cursorPositionCallback);
    glfwSetMouseButtonCallback(window, mouseButtonCallback);
    glfwSetCharCallback(window, charCallback);   // 开始界面玩家名输入
    glfwSetKeyCallback(window, keyCallback);

#if !PHI_GL_ES
    if (gladLoadGLLoader((GLADloadproc)glfwGetProcAddress) == 0) {
        std::cerr << "GL loader failed" << std::endl;
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }
#endif

    // 兼容层（即时模式批处理 + 着色器）必须在任何绘制之前初始化
    if (!phiGLInit()) {
        std::cerr << "GL compat layer init failed" << std::endl;
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    // 立即模式上下文下，部分 Windows 驱动不默认打开多重采样
    glEnable(GL_MULTISAMPLE);
    // glfwGetWindowAttrib 在 core profile 下不可靠，直接问 GL 实际拿到了几倍采样
    GLint grantedSamples = 0;
    glGetIntegerv(GL_SAMPLES, &grantedSamples);
    if (grantedSamples < MSAA_SAMPLES) {
        std::cerr << "MSAA: requested " << MSAA_SAMPLES
                  << " samples, got " << grantedSamples << std::endl;
    }

    // 资源包音效路径依赖解压目录，必须在 initAudio 之前
    resourcePackLoadSaved();

    // 恢复玩家编辑数据（名字 / 等级 / RKS / 头像副本 / 音量 / 勾选框）。
    // 必须在 phiGLInit() 之后：恢复头像时要 loadTexture。
    playerDataLoad();

    // 没有可用音频设备（模拟器 -no-audio、真机被占用、蓝牙切换中）时不该拖垮整个游戏
    if (!initAudio()) {
        std::cerr << "Audio init failed, continuing without sound" << std::endl;
    }

    if (!initFont()) {
        std::cerr << "Font init failed, continuing without UI text" << std::endl;
    }

    updateLineVectors();

    // 音符贴图与打击特效贴图由资源包决定，内部会重建 mipmap 图集
    loadResourcePackTextures();
    texPause = loadTexture("assets/pause.png");

    texBack    = loadTexture("assets/back.png",    &texBackW,    &texBackH);
	texRestart = loadTexture("assets/restart.png", &texRestartW, &texRestartH);
	texResume  = loadTexture("assets/resume.png",  &texResumeW,  &texResumeH);
    texProceed = loadTexture("assets/rightarrow.png");

    initResultScreen();

    initNotes();
    if (HIT_EFFECTS_ENABLED) initHitEffects(10000);

    updateOrthoProjection();

    // 调试用：跳过开始界面直接加载谱面（PHI_TEST_CHART=谱面目录/压缩包路径）
    // 三端通用，用于自动化截图与真机验证
    if (const char* testChart = getenv("PHI_TEST_CHART")) {
        if (*testChart) {
            std::cerr << "[Main] PHI_TEST_CHART: " << testChart << std::endl;
            loadAndPlayChart(testChart);
        }
    }
#if PHI_PLATFORM_MOBILE
    // 移动端没有环境变量，用“约定文件”做同样的自动化入口：
    // 存在 autotest.pez / autotest.zip 就跳过开始界面直接进演奏。
    else {
        for (const char* candidate : { "autotest.pez", "autotest.zip" }) {
            if (pfFileExists(candidate)) {
                std::cerr << "[Main] autotest chart: " << candidate << std::endl;
                loadAndPlayChart(candidate);
                break;
            }
        }
    }
#endif

    // 调试用：直接停在选谱预览页（PHI_TEST_PREVIEW=谱面目录/压缩包路径），
    // 与 PHI_TEST_CHART 二选一，方便自动化截图检查预览 UI
    if (const char* testPreview = getenv("PHI_TEST_PREVIEW")) {
        if (*testPreview) {
            std::cerr << "[Main] PHI_TEST_PREVIEW: " << testPreview << std::endl;
            beginChartPreview(testPreview);
        }
    }

    // 调试用：覆盖玩家名，检查开始界面名字面板按字长自动伸缩
    if (const char* testName = getenv("PHI_TEST_PLAYER_NAME")) {
        if (*testName) {
            playerName = testName;
            std::cerr << "[Main] PHI_TEST_PLAYER_NAME: " << playerName << std::endl;
        }
    }

    // 调试用：覆盖课题模式等级，检查两位数 0..99 的显示
    if (const char* testClass = getenv("PHI_TEST_PLAYER_CLASS")) {
        if (*testClass) {
            int v = atoi(testClass);
            if (v < 0) v = 0;
            if (v > PLAYER_CLASS_MAX) v = PLAYER_CLASS_MAX;
            classModeLevel = v;
            std::cerr << "[Main] PHI_TEST_PLAYER_CLASS: " << classModeLevel << std::endl;
        }
    }

    double lastTime = glfwGetTime();
    accumulator = 0.0;

    while (!glfwWindowShouldClose(window)) {
        // 先泵一次事件：交换缓冲后的那段等待（vsync / 空闲）里到达的触摸，
        // 可以在本帧就进判定层，不必等到下一帧开头，移动端少一帧输入延迟
        glfwPollEvents();
        // 输入优先：把这一帧攒下的多指 / 多键事件送进判定层
        processPointerEvents();
        // 异步选择结果次之：选择器关掉后要尽快把谱面接上
        pollPendingPick();
        // 软键盘输入再次之：文本变化要同一帧进编辑缓冲
        pollTextInput();

        double currentTime = glfwGetTime();
        double frameTime = currentTime - lastTime;
        lastTime = currentTime;

        if (frameTime > 0.25) {
            frameTime = 0.25;
        }

        // ============================================================
        // 移动端前台焦点：响铃 / 下拉状态栏 / 切出去都会夺走焦点。
        //   游戏中  → 正常暂停（pauseGame 已停 BGM）
        //   其它界面暂停不了 → 冻结逻辑推进 + 声音渐隐，焦点回来再解冻淡入
        // 桌面端 pfConsumeFocusLost() 恒 false，这段等于不存在。
        // 必须放在 pfCanRender() 之前：切后台会先销毁 EGL 表面，若放在
        // 渲染检查之后，失焦事件就被那次 continue 吞掉，暂停不会触发。
        // ============================================================
        if (pfConsumeFocusLost()) {
            if (gameState == STATE_PLAYING && pauseState == PAUSE_NONE) {
                pauseGame();
            } else {
                g_frozenByFocus = true;
                setAudioDucked(true);
            }
        }
        if (g_frozenByFocus && pfIsFocused()) {
            // 回到前台：解冻并把音量淡回
            g_frozenByFocus = false;
            setAudioDucked(false);
        }
        // 渐隐/渐显每帧推进；即使仍在冻结也让音量动画跑完
        updateAudioDuck((float)frameTime);

        if (g_frozenByFocus) {
            // 冻结期间不推进任何游戏逻辑/渲染，只泵事件等待焦点恢复
            glfwPollEvents();
            pfSleepMs(16);
            continue;
        }

        // 移动端被文件选择器 / 其它 Activity 遮挡时 EGL 表面会被销毁，
        // 这时候继续发 GL 命令属于未定义行为，只泵事件、跳过绘制
        if (!pfCanRender()) {
            glfwPollEvents();
            pfSleepMs(16);
            continue;
        }

        // ESC 只认"刚按下"这一个边沿，避免一次长按连续触发多个界面
        const bool escapeDown = glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
        const bool escapeEdge = escapeDown && !g_escapeDownPrev;
        g_escapeDownPrev = escapeDown;

        // ============================================================
        // 开始界面
        // ============================================================
        if (gameState == STATE_START_SCREEN) {
            glClearColor(0.35f, 0.35f, 0.35f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, windowWidth, windowHeight);
            renderStartScreen();
            phiGLFrameEnd();   // 把 FF 批处理里的残留顶点全部提交
            phiDebugMaybeCapture(windowWidth, windowHeight);
            glfwSwapBuffers(window);
            glfwPollEvents();

            if (escapeEdge) {
                if (startScreenPlayerTextFocused()) startScreenPlayerBlurText();
                else break;
            }
            continue;
        }

        // ============================================================
        // 谱面预览（已选好谱面，只加载了 info + 曲绘，等 Start）
        //   界面保持开始界面原样：背景淡入模糊曲绘 + 顶部歌名/难度 + 划入的 Start 贴图
        // ============================================================
        if (gameState == STATE_CHART_PREVIEW) {
            startScreenPreviewUpdate((float)frameTime);

            glClearColor(0.06f, 0.06f, 0.08f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, windowWidth, windowHeight);
            renderChartPreviewScreen();   // 内部就是 renderStartScreen() + 叠加层
            phiGLFrameEnd();   // 把 FF 批处理里的残留顶点全部提交
            phiDebugMaybeCapture(windowWidth, windowHeight);
            glfwSwapBuffers(window);
            glfwPollEvents();

            // ESC 先取消输入框焦点，再放弃这次选择回到开始界面
            if (escapeEdge) {
                if (startScreenPlayerTextFocused()) startScreenPlayerBlurText();
                else cancelChartPreview();
            }
            continue;
        }

        // ============================================================
        // 加载界面
        // ============================================================
        if (gameState == STATE_LOADING) {
            // 谱面带噪域时，在加载动画期间把着色器 / 贴图 / FBO 全预热好，
            // 别等演奏中第一个 BlockArea 出现才编译，避免明显卡一帧
            if (!loadedChart.blockAreas.empty()) prepareBlockAreas();
            updateLoadingScreen((float)frameTime);

            glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, windowWidth, windowHeight);
            renderLoadingScreen();
            phiGLFrameEnd();   // 把 FF 批处理里的残留顶点全部提交
            phiDebugMaybeCapture(windowWidth, windowHeight);
            glfwSwapBuffers(window);
            glfwPollEvents();

            // ESC → 取消返回
            if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
                if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
                g_escapeDownPrev = true;   // 别让同一次按住又退出开始界面
                gameState = STATE_START_SCREEN;
                continue;
            }

            // 动画播完 → 进入游戏
            if (isLoadingScreenComplete()) {
                loadChartGame(loadedChart);
                beginChartIntro();   // UI 入场动画；谱面时间/音乐随后由 startChartPlayback 开始
                gameState = STATE_PLAYING;
            }
            continue;
        }

        // ============================================================
        // 结算界面
        // ============================================================
        if (gameState == STATE_RESULT) {
            // 重开黑场：先让结算画面淡出到全黑，然后直接开始谱面
            if (retryFadeActive) {
                double t = (glfwGetTime() - retryFadeStartTime) / RETRY_FADE_OUT_TIME;
                if (t >= 1.0) {
                    retryFadeActive = false;
                    screenFadeAlpha = 1.0f;          // 从全黑开始
                    restartChartDirectly();          // 直接重开，不进加载界面
                    fadeInStartTime = glfwGetTime();
                    gameState = STATE_PLAYING;
                    continue;
                }
                screenFadeAlpha = (float)t;
            }

            glClearColor(0.08f, 0.08f, 0.12f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, windowWidth, windowHeight);
            renderResultScreen();
            renderScreenFadeOverlay();   // 黑场遮罩盖在最上层
            phiGLFrameEnd();   // 把 FF 批处理里的残留顶点全部提交
            phiDebugMaybeCapture(windowWidth, windowHeight);
            glfwSwapBuffers(window);
            glfwPollEvents();

            if (!retryFadeActive &&
                (glfwGetKey(window, GLFW_KEY_ENTER) == GLFW_PRESS ||
                 glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS)) {
                gameState = STATE_START_SCREEN;
                resetChartGame();
                if (endingSoundInitialized) ma_sound_stop(&endingSound);   
            }
            continue;
        }

        // ============================================================
        // 游戏进行中
        // ============================================================
        if (gameState == STATE_PLAYING) {
            updatePause((float)frameTime);

            if (pauseState == PAUSE_NONE) {
                // 开场 UI 入场动画：这期间谱面时间与音乐都还没开始
                //   （黑场淡入时先不推进，等画面亮起来再放动画）
                if (chartIntroActive) {
                    if (screenFadeAlpha <= 0.001f) updateChartIntro();
                    if (!chartIntroActive) startChartPlayback();
                } else {
                    // ============================================================
                    // 左右方向键：按一下直接跳转 2 秒（边沿触发，不连续）
                    //   同时同步 BGM 位置、重置判定线 tracker 与音符状态，
                    //   让所有内容从新时间点重新评估
                    // ============================================================
                    static const float ARROW_SEEK_STEP = 5.0f;   // 每次跳转的谱面秒数
                    static bool prevLeftDown  = false;
                    static bool prevRightDown = false;

                    bool leftDown  = (glfwGetKey(window, GLFW_KEY_LEFT)  == GLFW_PRESS);
                    bool rightDown = (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS);

                    float seekAmount = 0.0f;
                    if (leftDown  && !prevLeftDown)  seekAmount -= ARROW_SEEK_STEP;
                    if (rightDown && !prevRightDown) seekAmount += ARROW_SEEK_STEP;

                    // 临时验收钩子：直接跳到 extra.json 特效窗口（复用同一套补结算逻辑）
                    //   谱面 1794041405（120 BPM）的窗口（秒）：
                    //     grayscale  非global 12.000~12.375   /old_tv  global 12.375~28.375
                    //     vignette+camera global 26.375~28.375
                    //     rays_pr    非global 28.875~29.875，之后每 2s 一组到 42.875~43.875
                    //     sobel_pr   非global 52.375~59.375（与 heat_distortion global 同窗）
                    //   F12（Shift+F12 反方向）挪 ±0.2s，可以走进相邻窗口
                    static bool prevF7  = false;
                    static bool prevF9  = false;
                    static bool prevF10 = false;
                    static bool prevF12 = false;
                    bool f7Down  = (glfwGetKey(window, GLFW_KEY_F7)  == GLFW_PRESS);
                    bool f9Down  = (glfwGetKey(window, GLFW_KEY_F9)  == GLFW_PRESS);
                    bool f10Down = (glfwGetKey(window, GLFW_KEY_F10) == GLFW_PRESS);
                    bool f12Down = (glfwGetKey(window, GLFW_KEY_F12) == GLFW_PRESS);
                    bool shiftDown = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT)  == GLFW_PRESS ||
                                      glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
                    if (f7Down && !prevF7)
                        seekAmount = (float)(53.00 - chartState.chartCurrentTime);
                    if (f9Down && !prevF9)
                        seekAmount = (float)(12.05 - chartState.chartCurrentTime);
                    if (f10Down && !prevF10)
                        seekAmount = (float)(28.95 - chartState.chartCurrentTime);
                    if (f12Down && !prevF12)
                        seekAmount += shiftDown ? 0.2f : -0.2f;
                    prevF7  = f7Down;
                    prevF9  = f9Down;
                    prevF10 = f10Down;
                    prevF12 = f12Down;

                    prevLeftDown  = leftDown;
                    prevRightDown = rightDown;

                    if (seekAmount != 0.0f) {
					    chartState.chartCurrentTime += seekAmount;
					    // 可以退到 lead-in（offset > 0 的谱面时钟从负值起）
					    const double leadIn = chartState.currentChart.meta.offset > 0.0f
					                        ? (double)chartState.currentChart.meta.offset : 0.0;
					    if (chartState.chartCurrentTime < -leadIn)
					        chartState.chartCurrentTime = -leadIn;
					
					    accumulator = 0.0;
					
					    // 1) 判定线事件 tracker 全部失效，下一帧会重新二分定位
					    for (int li = 0; li < chartState.activeLineCount; ++li)
					        chartState.currentChart.judgeLines[li].resetTrackers();
					
                        // 2) 遍历所有音符：
                        //    hold 按新的谱面时间恢复头部判定和剩余动画状态。
					    //    非 hold：已经打过的保持已判定并隐藏（向后跳不重新出现、不重复加分）；
					    //             从未打过且已过去的补结算 Perfect；还在未来的下一帧按新时间重新评估
					    for (int i = 0; i < chartState.noteCount; ++i) {
					        Note& n = notes[i];

                        if (!Autoplay) {
                            if (n.type == NOTE_TYPE_HOLD && n.holdStarted && !n.holdFinished) {
                                const float holdEndTime = n.chartTime + n.holdDuration;
                                const JudgeType result =
                                    chartState.chartCurrentTime >= holdEndTime - HOLD_TAIL_GRACE
                                        ? n.holdHeadJudge : JUDGE_MISS;
                                n.judgeResult = result;
                                n.holdReleased = true;
                                n.holdFinished = true;
                                n.active = false;
                                n.holdMissGhost = result == JUDGE_MISS;
                                addManualJudge(result);
                                continue;
                            }
                            if (n.headJudged) {
                                n.active = false;
                                continue;
                            }
                            n.active = false;
                            n.dist = 0.0f;
                            if (n.chartTime <= chartState.chartCurrentTime) {
                                n.headJudged = true;
                                if (n.type == NOTE_TYPE_HOLD) {
                                    n.holdFinished = true;
                                }
                                addManualJudge(JUDGE_MISS);
                            }
                            continue;
                        }
					
                        if (n.type == NOTE_TYPE_HOLD) {
                            const float holdEndTime = n.chartTime + n.holdDuration;
                            if (n.holdFinished) {
                                n.active = false;
                            } else if (n.chartTime <= chartState.chartCurrentTime) {
                                if (!n.headJudged) {
                                    n.headJudged = true;
                                    commitJudge(JUDGE_PERFECT_PLUS, 0.0f, false);
                                }
                                n.holdHeadJudge = JUDGE_PERFECT_PLUS;
                                if (holdEndTime - HOLD_TAIL_GRACE <= chartState.chartCurrentTime) {
                                    n.holdStarted = true;
                                    n.holdReleased = true;
                                    n.holdFinished = true;
                                    n.active = false;
                                } else {
                                    n.headJudged     = true;
                                    n.headPerfect    = true;
                                    n.holdStarted    = true;
                                    n.holdReleased   = false;
                                    n.holdFinished   = false;
                                    n.holdTimer      = 0.0f;
                                    n.holdFxTimer    = 0.0f;
                                    n.holdPulseCount = 0;
                                    n.active         = true;
                                }
                            } else {
                                // 跳回头部之前 → 退回未命中状态，但不重置已结算的头判
                                n.holdStarted    = false;
                                n.holdReleased   = false;
                                n.holdFinished   = false;
                                n.holdTimer      = 0.0f;
                                n.holdFxTimer    = 0.0f;
                                n.holdPulseCount = 0;
                                n.dist           = 0.0f;
                                n.active         = false;
                            }
                            continue;
                    }
					
					        // ---- 非 hold：已经判定过的保持隐藏，不重复结算 ----
                        if (n.headJudged) {
					            n.active = false;   // 强制隐藏，防止向后跳时重新出现在画面上
					            continue;
					        }
					
					        n.active     = false;
					        n.headJudged = false;
					        n.dist       = 0.0f;
					
					        // ---- 只在“已经过去”的情况下补结算 ----
					        if (n.chartTime < chartState.chartCurrentTime) {
					            // Tap / Flick / Drag
					            n.headJudged = true;
					            n.active     = false;
					
					            commitJudge(JUDGE_PERFECT_PLUS, 0.0f, false);
					        }
					    }
                        resetNoteActivation();
					
					    // 3) 按当前 PCM 帧同步 BGM 与后续打击音效
                        startChartAudio(chartState.chartCurrentTime);
					
					    // 4) 让 advanceChartTime 里的"实时兜底"对齐到新的时间原点
					    chartState.chartStartTime =
					        glfwGetTime() - (double)chartState.chartCurrentTime;
					} else {
                        advanceChartTime(frameTime);

                        // 谱面完成 → 进入 ENDING 过渡状态
                        if (isAudioFinished()) {
                            calculateResult();
                            gameState = STATE_ENDING;
                            endingStartTime = glfwGetTime();
                            uiGlobalAlpha = 1.0f;
                            backgroundDimAlpha = backgroundDimBase;
                            judgeLineAnimationScaleX = 1.0f;
                        }
                    }
                }
            }
        }
        // ============================================================
        // 结束过渡：谱面时间继续推进 → UI 收起后冻结 → 空档 → 结算
        // ============================================================
        else if (gameState == STATE_ENDING) {
            double elapsed = glfwGetTime() - endingStartTime;

            const double tTransitionEnd = ENDING_WAIT_DURATION + ENDING_TRANSITION_DURATION;
            const double tResultStart   = tTransitionEnd + ENDING_BEFORE_RESULT_DELAY;

            if (elapsed < ENDING_WAIT_DURATION) {
                // ① 先等一会：谱面继续跑，UI / 背景不动
                advanceChartTime(frameTime);
                uiGlobalAlpha      = 1.0f;
                backgroundDimAlpha = backgroundDimBase;
                judgeLineAnimationScaleX = 1.0f;
            }
            else if (elapsed < tTransitionEnd) {
                // ② UI 收起 + 背景变亮：谱面仍继续跑
                advanceChartTime(frameTime);

                float t = (float)((elapsed - ENDING_WAIT_DURATION) / ENDING_TRANSITION_DURATION);
                if (t > 1.0f) t = 1.0f;
                float eased = 1.0f - (1.0f - t) * (1.0f - t);   // easeOutQuad

                uiGlobalAlpha      = 1.0f - eased;              // 1 → 0
                backgroundDimAlpha = backgroundDimBase * (1.0f - eased);    // 清单暗度 → 0
                judgeLineAnimationScaleX = 1.0f - eased;        // 判定线沿全局 X 轴折叠
            }
            else if (elapsed < tResultStart) {
                // ③ 空档：谱面冻结（不再 advanceChartTime），干净画面停留片刻
                uiGlobalAlpha      = 0.0f;
                backgroundDimAlpha = 0.0f;
                judgeLineAnimationScaleX = 0.0f;
            }
            else {
                // ④ 切到结算
                gameState = STATE_RESULT;
                if (bgmSoundInitialized) ma_sound_stop(&bgmSound);

                // 播放循环结算音效
                if (endingSoundInitialized) {
                    ma_sound_seek_to_pcm_frame(&endingSound, 0);
                    ma_sound_start(&endingSound);
                    std::cerr << "[Audio] ending music started, playing="
                              << (ma_sound_is_playing(&endingSound) ? 1 : 0)
                              << std::endl;
                } else {
                    std::cerr << "[Audio] ending music unavailable (not loaded)"
                              << std::endl;
                }

                // 当前帧仍会继续执行下方的游戏画面渲染；切换到结算界面前
                // 必须保持出场后的隐藏状态，避免 UI 在结算前闪回一帧。
                uiGlobalAlpha      = 0.0f;
                backgroundDimAlpha = 0.0f;
                judgeLineAnimationScaleX = 0.0f;
                startResultScreen();
            }
        }

        // ============================================================
        // 渲染（PLAYING 与 ENDING 共用）
        // ============================================================
        // extra.json 特效自己接管整帧，两条路径互斥
        bool useEffects = beginExtraEffectFrame();

        if (!useEffects) {
            glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, windowWidth, windowHeight);
        }

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(orthoLeft, orthoRight, orthoBottom, orthoTop, -1.0, 1.0);

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        renderBackground();
        renderPlayfieldBars();

        // 演奏区视口：判定线/音符/噪域都画不到黑条上
        // 顺序与 RPE Next 一致：音符与判定线 → 第一层 shader → UI → 噪域 → 第二层 shader。
        // Disabled 噪域必须晚于判定线：本谱面 zOrder=-500 的黑线会覆盖整块演奏区，
        // 若先画 Disabled 再画线，噪域会被黑线吞掉，two_tone 之后就完全看不见。
        glViewport(playfieldViewportX, 0, playfieldViewportW, windowHeight);
		renderJudgeLines();
		renderNotes();
        if (HIT_EFFECTS_ENABLED) renderHitEffects();
		renderTextEvents();
        stepExtraStage1();   // 解析 + 非 global 特效（第一层 shader）
        glViewport(0, 0, windowWidth, windowHeight);
		renderUI();
        glViewport(playfieldViewportX, 0, playfieldViewportW, windowHeight);
		renderBlockAreasDisabled();  // Disabled 与 Active 都在 UI 之后、global 特效之前
		renderBlockAreas();
        glViewport(0, 0, windowWidth, windowHeight);

        if (useEffects) {
            endExtraEffectFrame(0.0f);
        }

        // 暂停遮罩 + 按钮 / 倒计时数字（合并层）
        renderPauseOverlay();

        // 重开黑场：游戏画面从全黑淡入（画在所有内容最上层）
        if (screenFadeAlpha > 0.0f) {
            double t = (glfwGetTime() - fadeInStartTime) / RETRY_FADE_IN_TIME;
            screenFadeAlpha = (t >= 1.0) ? 0.0f : (float)(1.0 - t);
            renderScreenFadeOverlay();
        }

        phiGLFrameEnd();   // 把 FF 批处理里的残留顶点全部提交
            phiDebugMaybeCapture(windowWidth, windowHeight);
        glfwSwapBuffers(window);
        glfwPollEvents();

        // ESC 只在 PLAYING 状态响应
        if (pauseState == PAUSE_NONE && gameState == STATE_PLAYING &&
            glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            g_escapeDownPrev = true;   // 别让同一次按住又退出开始界面
            gameState = STATE_START_SCREEN;
            resetChartGame();
            screenFadeAlpha = 0.0f;   // 别把黑场带进开始界面
            if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
        }
    }

    cleanupHitEffects();
    cleanupResourcePackTextures();

    if (texPause != 0) glDeleteTextures(1, &texPause);
    if (bgTexture != 0) glDeleteTextures(1, &bgTexture);

    cleanupResultScreen();
    cleanupFont();
    cleanupBackgroundBlur();
    cleanupAudio();
    if (currentChartDirIsTemp) {
        cleanupTempDirectory(currentChartDir);
        currentChartDir.clear();
        currentChartDirIsTemp = false;
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    cleanupSceneCapture();
    return 0;
}

#if !PHI_PLATFORM_MOBILE
int main() { return phiMain(); }
#endif
