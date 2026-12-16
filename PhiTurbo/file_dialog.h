#pragma once
#include <string>

// 弹出文件选择对话框，返回选中的文件路径
// filter: 文件过滤器描述，如 "Chart Files\0*.pez;*.zip\0All Files\0*.*\0\0"
// 返回空字符串表示用户取消
std::string openFileDialog(const char* title, const char* filter);

// 弹出文件夹选择对话框（未打包谱面目录），返回空字符串表示用户取消
std::string selectFolderDialog(const char* title);
