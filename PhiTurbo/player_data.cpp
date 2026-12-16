#include "player_data.h"

#include "config.h"
#include "game.h"
#include "platform/platform.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

const char* kDataFileName = "player_data.txt";
const char* kAvatarBase   = "player_avatar";

// 存档里记录的头像文件名（只存 basename，绝不存外部绝对路径）
std::string s_avatarFile;

std::string dataDir() {
#if PHI_PLATFORM_IOS
    // iOS 的 CWD 是只读的 app bundle，配置必须落到可写目录
    return pfWritableRoot();
#else
    // 桌面：工作目录（与 resourcepack.txt 一致）
    // Android：prepareAssets() 已 chdir 到 internalDataPath
    return std::string(".");
#endif
}

std::string dataFilePath() {
    return dataDir() + "/" + kDataFileName;
}

std::string avatarFilePath(const std::string& file) {
    return dataDir() + "/" + file;
}

std::string readAllText(const std::string& path, size_t maxBytes) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string out;
    char buf[2048];
    while (out.size() < maxBytes) {
        size_t n = fread(buf, 1, sizeof(buf), f);
        if (n == 0) break;
        out.append(buf, n);
    }
    fclose(f);
    return out;
}

// 值不做 trim：玩家名可能带前导 / 尾随空格，必须原样保留
void applyField(const std::string& key, const std::string& value) {
    if (key == "name") {
        playerName = value;
        if (playerName.size() > PLAYER_NAME_MAX_BYTES)
            playerName.resize(PLAYER_NAME_MAX_BYTES);
    } else if (key == "class") {
        int v = atoi(value.c_str());
        if (v < 0) v = 0;
        if (v > PLAYER_CLASS_MAX) v = PLAYER_CLASS_MAX;
        classModeLevel = v;
    } else if (key == "rks") {
        float v = (float)atof(value.c_str());
        if (v < 0.0f) v = 0.0f;
        if (v > PLAYER_RKS_MAX) v = PLAYER_RKS_MAX;
        playerRks = v;
    } else if (key == "music") {
        float v = (float)atof(value.c_str());
        musicVolume = (v < 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v);
    } else if (key == "sfx") {
        float v = (float)atof(value.c_str());
        sfxVolume = (v < 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v);
    } else if (key == "apfc") {
        apFcIndicator = (value != "0");
    } else if (key == "multihint") {
        doubleHint = (value != "0");
    } else if (key == "autoplay") {
        Autoplay = (value != "0");
    } else if (key == "avatar") {
        // 只接受 basename，避免存档被改成 ../../ 之类的路径穿越
        if (value.empty() || value.find('/') != std::string::npos ||
            value.find('\\') != std::string::npos || value == "." || value == "..")
            return;
        s_avatarFile = value;
    }
}

std::string lowerExt(const std::string& path) {
    const size_t dot   = path.find_last_of('.');
    const size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return std::string();
    std::string e = path.substr(dot);
    for (size_t i = 0; i < e.size(); ++i)
        if (e[i] >= 'A' && e[i] <= 'Z') e[i] = (char)(e[i] - 'A' + 'a');
    return e;
}

}  // namespace

void playerDataLoad() {
    const std::string text = readAllText(dataFilePath(), 64 * 1024);
    if (text.empty()) {
        // 首次运行：生成一份默认存档，之后每次启动都能续上
        playerDataSave();
        return;
    }

    size_t pos = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        pos = 3;   // 跳过 UTF-8 BOM

    s_avatarFile.clear();
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;   // 版本标记 / 注释 / 坏行
        applyField(line.substr(0, eq), line.substr(eq + 1));
    }

    // 头像副本存在才加载；解码失败就退回默认头像，不阻塞启动
    if (!s_avatarFile.empty()) {
        const std::string p = avatarFilePath(s_avatarFile);
        if (pfFileExists(p) && !setPlayerAvatar(p)) s_avatarFile.clear();
    }

    // 音量在播放 / 发声时读取；若音频已初始化也立即同步一次
    applyMusicVolume();
}

void playerDataSave() {
    FILE* f = fopen(dataFilePath().c_str(), "wb");
    if (!f) return;   // 目录只读 / 无权限：静默失败，不影响游戏

    // 玩家名不允许换行（输入框已过滤控制字符），这里再兜底一次
    std::string safeName = playerName;
    for (size_t i = 0; i < safeName.size(); ++i)
        if (safeName[i] == '\n' || safeName[i] == '\r') safeName[i] = ' ';

    fprintf(f, "PhiTurboPlayerData v1\n");
    fprintf(f, "name=%s\n", safeName.c_str());
    fprintf(f, "class=%d\n", classModeLevel);
    fprintf(f, "rks=%.2f\n", playerRks);
    fprintf(f, "music=%.4f\n", musicVolume);
    fprintf(f, "sfx=%.4f\n", sfxVolume);
    fprintf(f, "apfc=%d\n", apFcIndicator ? 1 : 0);
    fprintf(f, "multihint=%d\n", doubleHint ? 1 : 0);
    fprintf(f, "autoplay=%d\n", Autoplay ? 1 : 0);
    if (!s_avatarFile.empty())
        fprintf(f, "avatar=%s\n", s_avatarFile.c_str());
    fclose(f);
}

bool playerDataSetAvatar(const std::string& srcPath) {
    if (srcPath.empty()) return false;

    std::vector<unsigned char> bytes;
    if (!pfReadFile(srcPath, bytes) || bytes.empty()) return false;

    std::string ext = lowerExt(srcPath);
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" &&
        ext != ".bmp" && ext != ".webp" && ext != ".tga")
        ext = ".png";   // stb_image 按内容解码，扩展名只是标记

    const std::string newFile = std::string(kAvatarBase) + ext;
    const std::string dst = avatarFilePath(newFile);
    FILE* f = fopen(dst.c_str(), "wb");
    if (!f) return false;
    const size_t written = fwrite(bytes.data(), 1, bytes.size(), f);
    fclose(f);
    if (written != bytes.size()) return false;

    if (!setPlayerAvatar(dst)) return false;   // 解码失败：保持旧头像

    // 扩展名变了就删掉旧副本，别在数据目录里堆文件
    if (!s_avatarFile.empty() && s_avatarFile != newFile)
        remove(avatarFilePath(s_avatarFile).c_str());
    s_avatarFile = newFile;

    playerDataSave();
    return true;
}
