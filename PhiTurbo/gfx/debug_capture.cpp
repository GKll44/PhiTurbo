// ============================================================
// 截图调试实现
// ============================================================

#include "debug_capture.h"
#include "gl_ff.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>

namespace {

double phiNow() {
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

bool   g_enabled   = false;
bool   g_initialized = false;
double g_delay     = 3.0;
bool   g_quit      = false;
std::string g_path;
double g_startTime = 0.0;
bool   g_done      = false;

void initOnce() {
    if (g_initialized) return;
    g_initialized = true;

    const char* p = getenv("PHI_AUTOSHOT");
    if (!p || !*p) return;
    g_path = p;
    g_enabled = true;

    const char* t = getenv("PHI_AUTOSHOT_T");
    if (t && *t) g_delay = atof(t);

    const char* q = getenv("PHI_AUTOSHOT_QUIT");
    g_quit = (q && *q && *q != '0');

    g_startTime = phiNow();
}

bool writeBMP(const char* path, int w, int h, const unsigned char* rgb) {
    if (w <= 0 || h <= 0) return false;

    const int rowBytes = w * 3;
    const int pad = (4 - (rowBytes % 4)) % 4;
    const int dataSize = (rowBytes + pad) * h;
    const int fileSize = 54 + dataSize;

    unsigned char header[54] = {0};
    header[0] = 'B'; header[1] = 'M';
    memcpy(&header[2], &fileSize, 4);
    const int offset = 54;
    memcpy(&header[10], &offset, 4);
    const int infoSize = 40;
    memcpy(&header[14], &infoSize, 4);
    memcpy(&header[18], &w, 4);
    memcpy(&header[22], &h, 4);
    const short planes = 1, bpp = 24;
    memcpy(&header[26], &planes, 2);
    memcpy(&header[28], &bpp, 2);
    memcpy(&header[34], &dataSize, 4);

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    fwrite(header, 1, 54, f);

    std::vector<unsigned char> row((size_t)rowBytes + pad, 0);
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = rgb + (size_t)y * rowBytes;
        for (int x = 0; x < w; ++x) {
            row[x * 3 + 0] = src[x * 3 + 2];   // BMP 是 BGR
            row[x * 3 + 1] = src[x * 3 + 1];
            row[x * 3 + 2] = src[x * 3 + 0];
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

}  // namespace

bool phiDebugCaptureRequested() {
    initOnce();
    return g_enabled && !g_done;
}

void phiDebugMaybeCapture(int width, int height) {
    initOnce();
    if (!g_enabled || g_done) return;
    if (phiNow() - g_startTime < g_delay) return;

    const int w = width, h = height;
    std::vector<unsigned char> rgba((size_t)w * h * 4, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

    std::vector<unsigned char> rgb((size_t)w * h * 3);
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) {
        rgb[i * 3 + 0] = rgba[i * 4 + 0];
        rgb[i * 3 + 1] = rgba[i * 4 + 1];
        rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }

    if (writeBMP(g_path.c_str(), w, h, rgb.data())) {
        fprintf(stderr, "[shot] 已保存 %s (%dx%d)\n", g_path.c_str(), w, h);
    } else {
        fprintf(stderr, "[shot] 保存失败 %s\n", g_path.c_str());
    }

    g_done = true;
    if (g_quit) {
        fprintf(stderr, "[shot] 截图完成，退出\n");
        exit(0);
    }
}
