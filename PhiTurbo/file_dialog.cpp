#include "file_dialog.h"
#include "platform/platform.h"

#include <cstdio>
#include <cstring>

#if PHI_PLATFORM_WINDOWS
    #include <windows.h>
    #include <commdlg.h>
    #include <ole2.h>
    #include <shlobj.h>
#endif

// ============================================================
// 文件 / 目录选择
// ============================================================

std::string openFileDialog(const char* title, const char* filter) {
    std::string result;

#if PHI_PLATFORM_WINDOWS
    char filename[MAX_PATH] = {0};

    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFile = filename;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFileTitle = NULL;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = NULL;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

    if (GetOpenFileNameA(&ofn)) {
        result = filename;
    }

#elif PHI_PLATFORM_MOBILE
    // 移动端：走系统文档选择器（返回的已经是可读的本地路径）
    result = pfOpenFileDialog(title, filter);

#else
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
        "zenity --file-selection --title=\"%s\" "
        "--file-filter=\"Chart Files (*.pez, *.zip) | *.pez *.zip\" 2>/dev/null",
        title);

    FILE* pipe = popen(cmd, "r");
    if (!pipe) {
        snprintf(cmd, sizeof(cmd),
            "kdialog --getopenfilename . \"*.pez *.zip\" --title \"%s\" 2>/dev/null", title);
        pipe = popen(cmd, "r");
    }

    if (pipe) {
        char buffer[1024];
        if (fgets(buffer, sizeof(buffer), pipe) != NULL) {
            size_t len = strlen(buffer);
            if (len > 0 && buffer[len - 1] == '\n') buffer[len - 1] = '\0';
            result = buffer;
        }
        pclose(pipe);
    }
#endif

    return result;
}

std::string selectFolderDialog(const char* title) {
    std::string result;

#if PHI_PLATFORM_WINDOWS
    // BIF_NEWDIALOGSTYLE（可调大小 + 路径输入框）要求 COM 已初始化
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool coOwned = (hr == S_OK);

    BROWSEINFOA bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner  = NULL;
    bi.lpszTitle  = title;
    bi.ulFlags    = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    if (FAILED(hr)) bi.ulFlags = BIF_RETURNONLYFSDIRS;   // 退化为经典样式

    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        char path[MAX_PATH] = {0};
        if (SHGetPathFromIDListA(pidl, path)) result = path;
        CoTaskMemFree(pidl);
    }

    if (coOwned) CoUninitialize();

#elif PHI_PLATFORM_MOBILE
    // 移动端只支持选压缩包，目录选择交给平台实现（可能是空）
    result = pfSelectFolderDialog(title);

#else
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
        "zenity --file-selection --directory --title=\"%s\" 2>/dev/null", title);

    FILE* pipe = popen(cmd, "r");
    if (!pipe) {
        snprintf(cmd, sizeof(cmd),
            "kdialog --getexistingdirectory . --title \"%s\" 2>/dev/null", title);
        pipe = popen(cmd, "r");
    }

    if (pipe) {
        char buffer[1024];
        if (fgets(buffer, sizeof(buffer), pipe) != NULL) {
            size_t len = strlen(buffer);
            if (len > 0 && buffer[len - 1] == '\n') buffer[len - 1] = '\0';
            result = buffer;
        }
        pclose(pipe);
    }
#endif

    return result;
}
