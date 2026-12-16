#pragma once

// ============================================================
// miniz 封装：解压 zip/pez 到目录
//   谱面包是用户提供的任意 zip，路径可能带目录、反斜杠、中文名，
//   这里统一做路径规范化（拒绝 .. 越界）。
// ============================================================

#include <string>

bool pfZipExtractTo(const std::string& zipPath, const std::string& outDir);

// 只解出以 prefix 开头的条目（例如 APK 内的 "assets/"），并剥掉该前缀
bool pfZipExtractPrefixTo(const std::string& zipPath, const std::string& prefix,
                          const std::string& outDir);
