#pragma once

#include <string>

// ============================================================
// 开始界面玩家编辑数据的持久化
//   一份纯文本 player_data.txt 存全部设置：
//   玩家名 / 课题模式等级 / RKS / 头像副本，以及两条音量、三个勾选框。
//   路径策略：桌面与 Android 用当前工作目录（Android 启动时已 chdir
//   到内部 files 目录，与 resourcepack.txt 一致）；iOS 的 CWD 是只读
//   bundle，改用 pfWritableRoot()。
// ============================================================

// 启动时恢复。必须在 GL 上下文与 phiGLInit() 之后调用（要加载头像纹理）。
void playerDataLoad();

// 任一设置变化后写盘。开销很小，编辑提交 / 滑块按下与松手 / 勾选切换时各调一次。
void playerDataSave();

// 选定头像：把图片复制到数据目录（player_avatar.<ext>）再加载为纹理，
// 成功后自动存档；失败时保持原头像并返回 false。
bool playerDataSetAvatar(const std::string& srcPath);
