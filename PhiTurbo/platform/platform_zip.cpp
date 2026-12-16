// ============================================================
// miniz 解压：替代 Windows 下的 tar / 移动端的 unzip
//   PEZ 本质就是 zip，所以一套代码全兼容。
// ============================================================

#include "platform_zip.h"
#include "platform.h"

#include "miniz.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

// 把包内路径规范成安全的相对路径：反斜杠转换、去掉盘符/前导斜杠、
// 拒绝任何 ".." 组件，避免解压到目标目录之外
bool normalizeEntryName(const char* raw, std::string& out) {
    out.clear();
    if (!raw || !*raw) return false;

    std::string s(raw);
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    // 去掉形如 "C:" 的盘符前缀
    if (s.size() >= 2 && s[1] == ':') s.erase(0, 2);
    while (!s.empty() && s[0] == '/') s.erase(0, 1);

    std::string cleaned;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t slash = s.find('/', pos);
        const std::string part = s.substr(pos, (slash == std::string::npos) ? std::string::npos : slash - pos);
        if (part == ".." || part == ".") return false;
        if (!part.empty()) {
            if (!cleaned.empty()) cleaned += '/';
            cleaned += part;
        }
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    out = cleaned;
    return !out.empty();
}

}  // namespace

static bool extractImpl(const std::string& zipPath, const std::string& outDir, const std::string& prefix) {
    if (zipPath.empty() || outDir.empty()) return false;
    if (!pfEnsureDir(outDir)) return false;

    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, zipPath.c_str(), 0)) {
        fprintf(stderr, "[zip] 无法打开压缩包: %s\n", zipPath.c_str());
        return false;
    }

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    fprintf(stderr, "[zip] %s: %u 个条目\n", zipPath.c_str(), (unsigned)count);

    bool ok = true;
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;

        // 只处理指定前缀（如 APK 里的 "assets/"），并剥掉前缀
        std::string entryName(prefix.empty() ? st.m_filename : std::string());
        if (!prefix.empty()) {
            const std::string raw(st.m_filename);
            if (raw.compare(0, prefix.size(), prefix) != 0) continue;
            entryName = raw.substr(prefix.size());
            if (entryName.empty()) continue;
        }

        std::string rel;
        if (!normalizeEntryName(entryName.c_str(), rel)) {
            fprintf(stderr, "[zip] 跳过可疑条目: %s\n", st.m_filename);
            continue;
        }

        const std::string target = outDir + "/" + rel;

        if (st.m_is_directory) {
            pfEnsureDir(target);
            continue;
        }

        // 建父目录
        const size_t slash = target.find_last_of('/');
        if (slash != std::string::npos) pfEnsureDir(target.substr(0, slash));

        std::vector<unsigned char> buf((size_t)st.m_uncomp_size);
        if (st.m_uncomp_size > 0) {
            if (!mz_zip_reader_extract_to_mem(&zip, i, buf.data(), buf.size(), 0)) {
                fprintf(stderr, "[zip] 解压失败: %s\n", st.m_filename);
                ok = false;
                continue;
            }
        }

        std::ofstream f(outDir == "" ? rel : target, std::ios::binary);
        if (!f) {
            fprintf(stderr, "[zip] 无法写入: %s\n", target.c_str());
            ok = false;
            continue;
        }
        if (!buf.empty()) f.write((const char*)buf.data(), (std::streamsize)buf.size());
    }

    mz_zip_reader_end(&zip);
    return ok;
}

bool pfZipExtractTo(const std::string& zipPath, const std::string& outDir) {
    return extractImpl(zipPath, outDir, std::string());
}

// 从 APK 这类包里只取某个前缀下的文件（prefix 带结尾斜杠，会被剥掉）
bool pfZipExtractPrefixTo(const std::string& zipPath, const std::string& prefix,
                          const std::string& outDir) {
    return extractImpl(zipPath, outDir, prefix);
}
