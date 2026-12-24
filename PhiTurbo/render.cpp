#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION

#include "config.h"
#include "easing.h"
#include "game.h"
#include "render.h"
#include "render_internal.h"
#include "resource_pack.h"
#include <stb_image.h>
#include <stb_truetype.h>
#include <iostream>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>

#ifdef _WIN32
    #include <windows.h>
#endif

// UTF-8 解码辅助

static int decodeUTF8(const char* text, int& outCodepoint, int& outBytes) {
    unsigned char c = (unsigned char)text[0];
    if (c < 0x80) {
        outCodepoint = c;
        outBytes = 1;
        return 1;
    } else if ((c & 0xE0) == 0xC0) {
        outCodepoint = ((c & 0x1F) << 6) | ((unsigned char)text[1] & 0x3F);
        outBytes = 2;
        return 1;
    } else if ((c & 0xF0) == 0xE0) {
        outCodepoint = ((c & 0x0F) << 12) | (((unsigned char)text[1] & 0x3F) << 6) | ((unsigned char)text[2] & 0x3F);
        outBytes = 3;
        return 1;
    } else if ((c & 0xF8) == 0xF0) {
        outCodepoint = ((c & 0x07) << 18) | (((unsigned char)text[1] & 0x3F) << 12) | (((unsigned char)text[2] & 0x3F) << 6) | ((unsigned char)text[3] & 0x3F);
        outBytes = 4;
        return 1;
    }
    outCodepoint = c;
    outBytes = 1;
    return 1;
}

// ============================================================
// UI 字体路径
// ============================================================

const float CENTER_ADJUST = -0.65f;

static const char* UI_FONT_PATH  = "assets/font.ttf";
static const char* UI_SONG_NAME  = "Unknown";
static const char* UI_LEVEL_TEXT = "Unknown";

// ============================================================
// 字体图集
// ============================================================

struct FontAtlas {
    GLuint texture;
    CharInfo chars[128];
    float size;
    float ascent;      // baseline 到字体顶部（像素，正）
    float descent;     // baseline 到字体底部（像素，负）
};

static FontAtlas fontAtlas24;
static FontAtlas fontAtlas64;
static FontAtlas fontAtlas20;
static FontAtlas fontAtlas28;
static std::map<int, FontAtlas> s_dynamicAsciiAtlases;

static unsigned char* fontTTFData = NULL;
static int fontTTFSize = 0;
static stbtt_fontinfo fontInfo;
static unsigned char* fontBitmap = NULL;

static float fontAscent = 0.0f;
static float fontDescent = 0.0f;
static float fontLineGap = 0.0f;

static void flipBitmapVertical(unsigned char* dst, const unsigned char* src, int width, int height) {
    int rowSize = width * 4;
    for (int y = 0; y < height; ++y) {
        memcpy(dst + (height - 1 - y) * rowSize, src + y * rowSize, rowSize);
    }
}

static bool buildFontAtlas(FontAtlas& atlas, float pixelHeight) {
    // 根据字号动态决定图集大小，避免大字号溢出
    int atlasSize = 512;
    int need = (int)(pixelHeight * pixelHeight * 128);
    while (atlasSize * atlasSize < need && atlasSize < 4096) {
        atlasSize *= 2;
    }

    const int firstChar = 32;
    const int charCount = 96;
    unsigned char* bitmap = new unsigned char[atlasSize * atlasSize];
    memset(bitmap, 0, atlasSize * atlasSize);

    stbtt_packedchar packedChars[charCount];
    stbtt_pack_context packContext;

    stbtt_PackBegin(&packContext, bitmap, atlasSize, atlasSize, 0, 1, NULL);
    stbtt_PackSetOversampling(&packContext, 1, 1);
    stbtt_PackFontRange(&packContext, fontTTFData, 0, pixelHeight,
                        firstChar, charCount, packedChars);
    stbtt_PackEnd(&packContext);

    unsigned char* rgbaBitmap = new unsigned char[atlasSize * atlasSize * 4];
    for (int i = 0; i < atlasSize * atlasSize; ++i) {
        rgbaBitmap[i * 4 + 0] = 255;
        rgbaBitmap[i * 4 + 1] = 255;
        rgbaBitmap[i * 4 + 2] = 255;
        rgbaBitmap[i * 4 + 3] = bitmap[i];
    }
    unsigned char* flippedBitmap = new unsigned char[atlasSize * atlasSize * 4];
    flipBitmapVertical(flippedBitmap, rgbaBitmap, atlasSize, atlasSize);

    glGenTextures(1, &atlas.texture);
    glBindTexture(GL_TEXTURE_2D, atlas.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlasSize, atlasSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, flippedBitmap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    delete[] flippedBitmap;
    delete[] rgbaBitmap;
    delete[] bitmap;

    for (int i = 0; i < 128; ++i) {
        atlas.chars[i].u0 = atlas.chars[i].v0 = 0;
        atlas.chars[i].u1 = atlas.chars[i].v1 = 0;
        atlas.chars[i].x0 = atlas.chars[i].y0 = 0;
        atlas.chars[i].x1 = atlas.chars[i].y1 = 0;
        atlas.chars[i].advance = 0;
    }

    for (int i = 0; i < charCount; ++i) {
        stbtt_packedchar& pc = packedChars[i];
        int c = firstChar + i;
        atlas.chars[c].u0 = pc.x0 / (float)atlasSize;
        atlas.chars[c].v0 = 1.0f - pc.y0 / (float)atlasSize;
        atlas.chars[c].u1 = pc.x1 / (float)atlasSize;
        atlas.chars[c].v1 = 1.0f - pc.y1 / (float)atlasSize;
        atlas.chars[c].x0 = pc.xoff;
        atlas.chars[c].x1 = pc.xoff2;
        atlas.chars[c].y0 = pc.yoff;
        atlas.chars[c].y1 = pc.yoff2;
        atlas.chars[c].advance = pc.xadvance;
    }

    atlas.size = pixelHeight;
    float scale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
    atlas.ascent  = fontAscent  * scale;
    atlas.descent = fontDescent * scale;
    return true;
}

// ============================================================
// UTF-8 字体图集缓存
//
// 按字号缓存「已收集的码点集合 + 图集」。过去图集只按首次传入的那串
// sampleText 建一次，之后渲染到新字符（尤其是日文歌名、作曲者、文字事件）
// 时会被静默跳过；现在每次渲染/测宽前都会按需补齐缺失码点并重建图集。
// ============================================================

struct UTF8FontCache {
    UTF8FontAtlas atlas;
    std::vector<int> codepoints;          // 已收集的非 ASCII 码点
    std::map<int, UTF8CharInfo> charMap;  // 码点 -> 字形，避免线性查找
    float pixelHeight = 0.0f;
};

static std::map<int, UTF8FontCache> s_utf8FontCaches;
static std::set<int> s_missingGlyphs;     // 字体本身没有的字形，只警告一次

static void collectUTF8Codepoints(const char* text, std::vector<int>& out, std::set<int>& seen) {
    if (!text) return;
    const char* p = text;
    while (*p) {
        int cp, bytes;
        if (decodeUTF8(p, cp, bytes)) {
            if (cp >= 128 && !seen.count(cp)) {
                seen.insert(cp);
                out.push_back(cp);
            }
            p += bytes;
        } else {
            p++;
        }
    }
}

static bool buildUTF8FontAtlas(UTF8FontAtlas& atlas, float pixelHeight,
                               const std::vector<int>& codepoints) {
    // ASCII 32..126 固定打包，其余只打包当前收集到的码点。
    // 一次性交给 stbtt_PackFontRanges 打包（而非逐字符增量打包），
    // 排布更紧凑，避免 skyline 碎片化导致放行不下。
    std::vector<int> glyphCodepoints;
    glyphCodepoints.reserve(codepoints.size() + 95);
    for (int c = 32; c < 127; c++) glyphCodepoints.push_back(c);
    for (int cp : codepoints) {
        if (stbtt_FindGlyphIndex(&fontInfo, cp) == 0) {
            if (!s_missingGlyphs.count(cp)) {
                s_missingGlyphs.insert(cp);
                std::cerr << "Font missing glyph: U+" << std::hex << cp << std::dec << std::endl;
            }
            continue;
        }
        glyphCodepoints.push_back(cp);
    }

    const int numChars = (int)glyphCodepoints.size();
    std::vector<stbtt_packedchar> packedChars(numChars);
    stbtt_pack_range range;
    range.font_size = pixelHeight;
    range.first_unicode_codepoint_in_range = 0;
    range.array_of_unicode_codepoints = glyphCodepoints.data();
    range.num_chars = numChars;
    range.chardata_for_range = packedChars.data();

    // 2x2 超采样下每个字形约占 (2*pixelHeight)^2 字节，再留 skyline 碎片余量。
    // 打包失败（返回 0）时自动放大图集重试，避免静默丢字。
    const float glyphSpan = pixelHeight * 2.0f + 4.0f;
    const double needBytes = (double)numChars * glyphSpan * glyphSpan * 1.35;
    int atlasSize = 256;
    while ((double)atlasSize * atlasSize < needBytes && atlasSize < 4096) atlasSize *= 2;

    bool packedOk = false;
    unsigned char* bitmap = NULL;
    stbtt_pack_context packContext;
    for (;;) {
        bitmap = new unsigned char[(size_t)atlasSize * atlasSize];
        memset(bitmap, 0, (size_t)atlasSize * atlasSize);
        stbtt_PackBegin(&packContext, bitmap, atlasSize, atlasSize, 0, 2, NULL);
        stbtt_PackSetOversampling(&packContext, 2, 2);
        packedOk = stbtt_PackFontRanges(&packContext, fontTTFData, 0, &range, 1) != 0;
        stbtt_PackEnd(&packContext);
        if (packedOk || atlasSize >= 4096) break;
        delete[] bitmap;
        bitmap = NULL;
        atlasSize *= 2;
    }

    atlas.atlasWidth = atlasSize;
    atlas.atlasHeight = atlasSize;

    unsigned char* rgbaBitmap = new unsigned char[(size_t)atlasSize * atlasSize * 4];
    for (size_t i = 0; i < (size_t)atlasSize * atlasSize; ++i) {
        rgbaBitmap[i * 4 + 0] = 255;
        rgbaBitmap[i * 4 + 1] = 255;
        rgbaBitmap[i * 4 + 2] = 255;
        rgbaBitmap[i * 4 + 3] = bitmap[i];
    }

    unsigned char* flippedBitmap = new unsigned char[(size_t)atlasSize * atlasSize * 4];
    flipBitmapVertical(flippedBitmap, rgbaBitmap, atlasSize, atlasSize);

    glGenTextures(1, &atlas.texture);
    glBindTexture(GL_TEXTURE_2D, atlas.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlasSize, atlasSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, flippedBitmap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    delete[] flippedBitmap;
    delete[] rgbaBitmap;
    delete[] bitmap;

    atlas.chars.clear();
    for (int i = 0; i < numChars; ++i) {
        const stbtt_packedchar& pc = packedChars[i];
        // 未打包成功的项坐标全为 0，跳过以免用无效 UV 画出空白
        if (pc.x1 <= 0 && pc.y1 <= 0) {
            if (glyphCodepoints[i] >= 128) {
                std::cerr << "Font atlas packed failed: U+" << std::hex
                          << glyphCodepoints[i] << std::dec
                          << " (size " << pixelHeight << ", atlas " << atlasSize << ")" << std::endl;
            }
            continue;
        }
        UTF8CharInfo info;
        info.codepoint = glyphCodepoints[i];
        info.u0 = pc.x0 / (float)atlasSize;
        info.v0 = 1.0f - pc.y0 / (float)atlasSize;
        info.u1 = pc.x1 / (float)atlasSize;
        info.v1 = 1.0f - pc.y1 / (float)atlasSize;
        info.x0 = pc.xoff;
        info.x1 = pc.xoff2;
        info.y0 = pc.yoff;
        info.y1 = pc.yoff2;
        info.advance = pc.xadvance;
        atlas.chars.push_back(info);
    }

    float scale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
    atlas.size = pixelHeight;
    atlas.ascent  = fontAscent  * scale;
    atlas.descent = fontDescent * scale;

    return atlas.texture != 0;
}

static UTF8FontCache* ensureUTF8FontCache(float fontSize, const char* text) {
    if (!fontTTFData) return nullptr;

    std::vector<int> newCodepoints;
    std::set<int> seen;
    collectUTF8Codepoints(text, newCodepoints, seen);

    const int key = (int)fontSize;
    std::map<int, UTF8FontCache>::iterator it = s_utf8FontCaches.find(key);
    bool needRebuild = false;
    std::vector<int> merged;

    if (it == s_utf8FontCaches.end()) {
        needRebuild = !newCodepoints.empty();
        merged = newCodepoints;
    } else {
        UTF8FontCache& existing = it->second;
        if (fabsf(existing.pixelHeight - fontSize) > 0.5f) needRebuild = true;
        std::set<int> existingSet(existing.codepoints.begin(), existing.codepoints.end());
        merged = existing.codepoints;
        for (int cp : newCodepoints) {
            if (!existingSet.count(cp)) {
                existingSet.insert(cp);
                merged.push_back(cp);
                needRebuild = true;
            }
        }
    }

    if (needRebuild) {
        UTF8FontCache rebuilt;
        rebuilt.pixelHeight = fontSize;
        rebuilt.codepoints = merged;
        if (buildUTF8FontAtlas(rebuilt.atlas, fontSize, merged)) {
            for (const auto& ch : rebuilt.atlas.chars) {
                rebuilt.charMap[ch.codepoint] = ch;
            }
            if (it != s_utf8FontCaches.end()) {
                if (it->second.atlas.texture != 0) glDeleteTextures(1, &it->second.atlas.texture);
                it->second = std::move(rebuilt);
            } else {
                s_utf8FontCaches[key] = std::move(rebuilt);
            }
        } else if (it == s_utf8FontCaches.end()) {
            return nullptr;
        }
    }

    it = s_utf8FontCaches.find(key);
    if (it == s_utf8FontCaches.end() || it->second.atlas.texture == 0) return nullptr;
    return &it->second;
}

// 换谱面时预热文字图集（现在渲染时也会自动按需补字，这里只做预热）
void primeUTF8TextAtlas(float fontSize, const char* sampleText) {
    if (!sampleText || !*sampleText) return;
    ensureUTF8FontCache(fontSize, sampleText);
}

bool initFont() {
    FILE* file = fopen(UI_FONT_PATH, "rb");
    if (!file) {
        std::cerr << "Failed to open font: " << UI_FONT_PATH << std::endl;
        return false;
    }
    fseek(file, 0, SEEK_END);
    fontTTFSize = ftell(file);
    fseek(file, 0, SEEK_SET);
    fontTTFData = new unsigned char[fontTTFSize];
    fread(fontTTFData, 1, fontTTFSize, file);
    fclose(file);

    if (!stbtt_InitFont(&fontInfo, fontTTFData, stbtt_GetFontOffsetForIndex(fontTTFData, 0))) {
        std::cerr << "Failed to init font" << std::endl;
        delete[] fontTTFData;
        fontTTFData = NULL;
        return false;
    }

    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(&fontInfo, &ascent, &descent, &lineGap);
    fontAscent = (float)ascent;
    fontDescent = (float)descent;
    fontLineGap = (float)lineGap;

    rebuildFontAtlases();
    return true;
}

static float s_lastBuiltUiScale = -1.0f;

void rebuildFontAtlases() {
    // 窗口尺寸回调
    if (!fontTTFData) return;

    if (fontAtlas24.texture != 0) glDeleteTextures(1, &fontAtlas24.texture);
    if (fontAtlas64.texture != 0) glDeleteTextures(1, &fontAtlas64.texture);
    if (fontAtlas20.texture != 0) glDeleteTextures(1, &fontAtlas20.texture);
    if (fontAtlas28.texture != 0) glDeleteTextures(1, &fontAtlas28.texture);
    fontAtlas24.texture = fontAtlas64.texture = fontAtlas20.texture = fontAtlas28.texture = 0;

    buildFontAtlas(fontAtlas24, UI_FONT_SIZE_PX * uiScale);
    buildFontAtlas(fontAtlas64, UI_COMBO_NUM_SIZE_PX * uiScale);
    buildFontAtlas(fontAtlas20, UI_COMBO_LABEL_SIZE_PX * uiScale);
    buildFontAtlas(fontAtlas28, UI_SCORE_SIZE_PX * uiScale);

    fontTexture = fontAtlas24.texture;
    memcpy(fontChars, fontAtlas24.chars, sizeof(fontChars));
    fontScale = stbtt_ScaleForPixelHeight(&fontInfo, UI_FONT_SIZE_PX * uiScale);

    for (auto& pair : s_utf8FontCaches) {
        if (pair.second.atlas.texture != 0) glDeleteTextures(1, &pair.second.atlas.texture);
    }
    s_utf8FontCaches.clear();
    s_missingGlyphs.clear();

    s_lastBuiltUiScale = uiScale;
}

void cleanupFont() {
    if (fontAtlas24.texture != 0) glDeleteTextures(1, &fontAtlas24.texture);
    if (fontAtlas64.texture != 0) glDeleteTextures(1, &fontAtlas64.texture);
    if (fontAtlas20.texture != 0) glDeleteTextures(1, &fontAtlas20.texture);
    if (fontAtlas28.texture != 0) glDeleteTextures(1, &fontAtlas28.texture);
    fontAtlas24.texture = fontAtlas64.texture = fontAtlas20.texture = fontAtlas28.texture = 0;
    fontTexture = 0;
    
    for (auto& p : s_dynamicAsciiAtlases) {
	    if (p.second.texture != 0) glDeleteTextures(1, &p.second.texture);
	}
	s_dynamicAsciiAtlases.clear();

    for (auto& pair : s_utf8FontCaches) {
        if (pair.second.atlas.texture != 0) {
            glDeleteTextures(1, &pair.second.atlas.texture);
        }
    }
    s_utf8FontCaches.clear();
    s_missingGlyphs.clear();

    delete[] fontBitmap;
    fontBitmap = NULL;
    delete[] fontTTFData;
    fontTTFData = NULL;
}

FontAtlas* getFontAtlas(float fontSize) {
    int key = (int)(fontSize + 0.5f);
    if (key < 4) key = 4;

    auto it = s_dynamicAsciiAtlases.find(key);
    if (it != s_dynamicAsciiAtlases.end()) return &it->second;

    FontAtlas atlas;
    if (buildFontAtlas(atlas, (float)key)) {
        s_dynamicAsciiAtlases[key] = std::move(atlas);
        return &s_dynamicAsciiAtlases[key];
    }
    // 兜底回退
    if (key >= 50) return &fontAtlas64;
    if (key >= 25) return &fontAtlas28;
    if (key >= 22) return &fontAtlas24;
    return &fontAtlas20;
}

float getTextWidth(const char* text, float fontSize) {
    FontAtlas* atlas = getFontAtlas(fontSize);
    float width = 0.0f;
    while (*text) {
        unsigned char c = (unsigned char)*text;
        if (c < 128) width += atlas->chars[c].advance;
        text++;
    }
    return width;
}

// screenY 语义
void renderText(const char* text, float screenX, float screenY, float fontSize,
                float stretchX, float stretchY) {
    FontAtlas* atlas = getFontAtlas(fontSize);
    if (atlas->texture == 0) return;

    float x = screenX;
	float baselineY = screenY + ((atlas->ascent + atlas->descent) * 0.5f
	                            + atlas->size * CENTER_ADJUST) * stretchY;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, atlas->texture);

    glBegin(GL_QUADS);
    while (*text) {
        unsigned char c = (unsigned char)*text;
        if (c >= 128) { text++; continue; }
        const CharInfo& ch = atlas->chars[c];
        if (ch.advance <= 0.0f) { text++; continue; }

        float x0 = x + ch.x0 * stretchX;
        float y0 = baselineY - ch.y0 * stretchY;
        float x1 = x + ch.x1 * stretchX;
        float y1 = baselineY - ch.y1 * stretchY;

        glTexCoord2f(ch.u0, ch.v1); glVertex2f(x0, y1);
        glTexCoord2f(ch.u1, ch.v1); glVertex2f(x1, y1);
        glTexCoord2f(ch.u1, ch.v0); glVertex2f(x1, y0);
        glTexCoord2f(ch.u0, ch.v0); glVertex2f(x0, y0);

        x += ch.advance * stretchX;
        text++;
    }
    glEnd();

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// ============================================================
// UTF-8 文本渲染
// ============================================================

static UTF8CharInfo* findUTF8Char(UTF8FontCache& cache, int codepoint) {
    auto it = cache.charMap.find(codepoint);
    return it != cache.charMap.end() ? &it->second : nullptr;
}

// 在已开启 blend/texture 的状态下连续绘制一段 UTF-8 文本，不改颜色与 GL 开关
static void drawUTF8TextRun(const char* text, float x, float baselineY,
                            float stretchX, float stretchY,
                            UTF8FontCache& cache, FontAtlas* asciiAtlas) {
    UTF8FontAtlas& utf8Atlas = cache.atlas;
    const char* p = text;
    while (*p) {
        int cp, bytes;
        if (!decodeUTF8(p, cp, bytes)) {
            p++;
            continue;
        }

        if (cp < 128) {
            if (asciiAtlas->texture == 0) { p += bytes; continue; }
            glBindTexture(GL_TEXTURE_2D, asciiAtlas->texture);
            const CharInfo& ch = asciiAtlas->chars[cp];
            if (ch.advance <= 0.0f) { p += bytes; continue; }

            float x0 = x + ch.x0 * stretchX;
            float y0 = baselineY - ch.y0 * stretchY;
            float x1 = x + ch.x1 * stretchX;
            float y1 = baselineY - ch.y1 * stretchY;

            glBegin(GL_QUADS);
                glTexCoord2f(ch.u0, ch.v1); glVertex2f(x0, y1);
                glTexCoord2f(ch.u1, ch.v1); glVertex2f(x1, y1);
                glTexCoord2f(ch.u1, ch.v0); glVertex2f(x1, y0);
                glTexCoord2f(ch.u0, ch.v0); glVertex2f(x0, y0);
            glEnd();
            x += ch.advance * stretchX;
        } else {
            UTF8CharInfo* ch = findUTF8Char(cache, cp);
            if (!ch) { x += utf8Atlas.size * 0.5f * stretchX; p += bytes; continue; }

            glBindTexture(GL_TEXTURE_2D, utf8Atlas.texture);

            float x0 = x + ch->x0 * stretchX;
            float y0 = baselineY - ch->y0 * stretchY;
            float x1 = x + ch->x1 * stretchX;
            float y1 = baselineY - ch->y1 * stretchY;

            glBegin(GL_QUADS);
                glTexCoord2f(ch->u0, ch->v1); glVertex2f(x0, y1);
                glTexCoord2f(ch->u1, ch->v1); glVertex2f(x1, y1);
                glTexCoord2f(ch->u1, ch->v0); glVertex2f(x1, y0);
                glTexCoord2f(ch->u0, ch->v0); glVertex2f(x0, y0);
            glEnd();
            x += ch->advance * stretchX;
        }

        p += bytes;
    }
}

float getUTF8TextWidth(const char* text, float fontSize, float stretchX) {
    UTF8FontCache* cache = ensureUTF8FontCache(fontSize, text);
    if (!cache) return getTextWidth(text, fontSize) * stretchX;

    const UTF8FontAtlas& atlas = cache->atlas;
    float width = 0.0f;
    const char* p = text;
    while (*p) {
        int cp, bytes;
        if (decodeUTF8(p, cp, bytes)) {
            if (cp < 128) {
                FontAtlas* fa = getFontAtlas(fontSize);
                width += fa->chars[cp].advance;
            } else {
                UTF8CharInfo* ch = findUTF8Char(*cache, cp);
                if (ch) width += ch->advance;
                else width += atlas.size * 0.5f;
            }
            p += bytes;
        } else {
            p++;
        }
    }
    return width * stretchX;
}

// screenY 语义
void renderUTF8Text(const char* text, float screenX, float screenY, float fontSize,
                    float stretchX, float stretchY) {
    UTF8FontCache* cache = ensureUTF8FontCache(fontSize, text);
    if (!cache) {
        renderText(text, screenX, screenY, fontSize, stretchX, stretchY);
        return;
    }

    UTF8FontAtlas& utf8Atlas = cache->atlas;

    float baselineY = screenY + ((utf8Atlas.ascent + utf8Atlas.descent) * 0.5f
                                 + utf8Atlas.size * CENTER_ADJUST) * stretchY;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);

    drawUTF8TextRun(text, screenX, baselineY, stretchX, stretchY, *cache, getFontAtlas(fontSize));

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// 两段文本共用同一变换与颜色状态渲染，中间插入 gap，整体右对齐到 rightX。
// 难度符号与定数走同一条绘制流程，不再各自独立定位/设置 GL 状态。
static void renderUTF8TextPair(const char* left, const char* right, float gap,
                               float rightX, float centerY, float fontSize) {
    if (!left) left = "";
    if (!right) right = "";
    const bool hasRight = *right != '\0';

    // 先补齐两段码点，避免绘制中途重建图集导致缓存指针失效
    ensureUTF8FontCache(fontSize, left);
    UTF8FontCache* cache = ensureUTF8FontCache(fontSize, right);
    if (!cache) {
        const float leftW  = getTextWidth(left, fontSize);
        const float rightW = hasRight ? getTextWidth(right, fontSize) : 0.0f;
        const float totalW = leftW + (hasRight ? gap + rightW : 0.0f);
        renderText(left, rightX - totalW, centerY, fontSize);
        if (hasRight) renderText(right, rightX - rightW, centerY, fontSize);
        return;
    }

    const float leftW  = getUTF8TextWidth(left, fontSize);
    const float rightW = hasRight ? getUTF8TextWidth(right, fontSize) : 0.0f;
    const float totalW = leftW + (hasRight ? gap + rightW : 0.0f);
    const float baselineY = centerY +
        ((cache->atlas.ascent + cache->atlas.descent) * 0.5f
         + cache->atlas.size * CENTER_ADJUST);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    FontAtlas* asciiAtlas = getFontAtlas(fontSize);
    drawUTF8TextRun(left, rightX - totalW, baselineY, 1.0f, 1.0f, *cache, asciiAtlas);
    if (hasRight)
        drawUTF8TextRun(right, rightX - rightW, baselineY, 1.0f, 1.0f, *cache, asciiAtlas);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

void intToString(int value, char* out, int maxLen) {
    if (value == 0) {
        out[0] = '0';
        out[1] = '\0';
        return;
    }
    char temp[32];
    int i = 0;
    int v = value;
    while (v > 0 && i < 31) {
        temp[i++] = '0' + (v % 10);
        v /= 10;
    }
    int j = 0;
    while (i > 0 && j < maxLen - 1) {
        out[j++] = temp[--i];
    }
    out[j] = '\0';
}

// 圆环弧段
static void drawRingArc(float cx, float cy, float rIn, float rOut,
                        float a0, float a1, int segs) {
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_TRIANGLE_STRIP);
    for (int i = 0; i <= segs; ++i) {
        const float a = a0 + (a1 - a0) * (float)i / (float)segs;
        const float c = cosf(a), s = sinf(a);
        glVertex2f(cx + rIn * c, cy + rIn * s);
        glVertex2f(cx + rOut * c, cy + rOut * s);
    }
    glEnd();
    glDisable(GL_BLEND);
}

static int getUIBindingId(const std::string& value) {
    if (value == "pause" || value == "1") return 1;
    if (value == "combonumber" || value == "2") return 2;
    if (value == "combo" || value == "3") return 3;
    if (value == "score" || value == "4") return 4;
    if (value == "bar" || value == "5") return 5;
    if (value == "name" || value == "6") return 6;
    if (value == "level" || value == "7") return 7;
    return 0;
}

static const JudgeLineRenderState* findUIBindingState(int bindingId) {
    if (!chartState.chartLoaded || bindingId <= 0) return nullptr;
    const size_t count = std::min(
        chartState.currentChart.judgeLines.size(), chartState.lineStates.size());
    for (size_t i = 0; i < count; ++i) {
        if (getUIBindingId(chartState.currentChart.judgeLines[i].attachUI) == bindingId) {
            return &chartState.lineStates[i];
        }
    }
    return nullptr;
}

static void pushUIBindingTransform(const JudgeLineRenderState* state,
                                  float anchorX, float anchorY) {
    if (!state) return;
    const float offsetX = pixelsToWorldX != 0.0f
        ? state->waveOffsetX / pixelsToWorldX : 0.0f;
    const float offsetY = pixelsToWorldY != 0.0f
        ? state->waveOffsetY / pixelsToWorldY : 0.0f;
    glTranslatef(anchorX + offsetX, anchorY + offsetY, 0.0f);
    glRotatef(state->rotate, 0.0f, 0.0f, 1.0f);
    glScalef(state->scaleX, state->scaleY, 1.0f);
    glTranslatef(-anchorX, -anchorY, 0.0f);
}

void renderUI() {
    // UI 和演奏区共用同一套宽高比限制：宽屏时 HUD 排在边条以内
    glViewport(playfieldViewportX, 0, playfieldViewportW, windowHeight);

    const float uiW = (float)playfieldViewportW;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, uiW, 0, windowHeight, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    // ============================================================
    // 统一布局参数
    // ============================================================
    const float padX = UI_TEXT_MARGIN_PX * 1.6f * uiScale;   // 水平边距
    const float padY = UI_TEXT_MARGIN_PX * 1.0f * uiScale;   // 垂直边距
    const float scoreSize      = UI_SCORE_SIZE_PX  * uiScale;
    const float bottomFontSize = UI_FONT_SIZE_PX   * uiScale;

    // 顶部行
    const float topRowCenterY    = windowHeight - padY - scoreSize * 0.5f;
    // 底部行
    const float bottomRowCenterY = padY + bottomFontSize * 0.5f;

    // ============================================================
    // 开场入场动画
    // ============================================================
    struct IntroGroup { float alpha; float dy; };
    auto introGroup = [](float a, float b, float dir) -> IntroGroup {
        float p = chartIntroProgress;
        float t = (b > a) ? (p - a) / (b - a) : 1.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float e = applyEasing(t, EASE_IN_OUT_CUBIC);
        IntroGroup g;
        g.alpha = uiGlobalAlpha;   // 不做 alpha 变化
        g.dy    = (1.0f - e) * 34.0f * uiScale * dir;
        return g;
    };
	const IntroGroup gTop = introGroup(0.1f, 0.65f,  1.5f);   // 顶行：从上方滑入
	const IntroGroup gBot = introGroup(0.1f, 0.65f, -1.5f);   // 底行：从下方滑入
	const IntroGroup gBar = introGroup(0.00f, 0.55f,  1.0f);   // 进度条：从上方滑入

    // ---------------- 进度条 ----------------
    const float progressDuration = chartState.musicDuration > 0.0f
        ? chartState.musicDuration : chartState.currentChart.meta.duration;
    if (chartState.chartLoaded && progressDuration > 0.0f) {
        const JudgeLineRenderState* binding = findUIBindingState(5);
        glPushMatrix();
        glTranslatef(0.0f, gBar.dy, 0.0f);

        const float PROGRESS_BAR_HEIGHT = 4.0f * uiScale;
        const float PROGRESS_HEAD_SIZE  = 8.0f * uiScale;

        float progress = (float)(chartState.chartCurrentTime / progressDuration);
        if (progress > 1.0f) progress = 1.0f;
        if (progress < 0.0f) progress = 0.0f;

        float barY = windowHeight - PROGRESS_BAR_HEIGHT;
        float progressWidth = uiW * progress;
        pushUIBindingTransform(binding, 0.0f, barY + PROGRESS_BAR_HEIGHT * 0.5f);
        const float barAlpha = gBar.alpha * (binding ? binding->alpha : 1.0f);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        glColor4f(0.7f, 0.7f, 0.7f, barAlpha);
        glBegin(GL_QUADS);
            glVertex2f(0,             barY);
            glVertex2f(progressWidth, barY);
            glVertex2f(progressWidth, barY + PROGRESS_BAR_HEIGHT);
            glVertex2f(0,             barY + PROGRESS_BAR_HEIGHT);
        glEnd();

        float headX = progressWidth;
        float headY = barY + PROGRESS_BAR_HEIGHT * 0.5f;
        float halfHead = PROGRESS_HEAD_SIZE * 0.25f;
        glColor4f(1.0f, 1.0f, 1.0f, barAlpha);
        glBegin(GL_QUADS);
            glVertex2f(headX - halfHead / 4, headY - halfHead);
            glVertex2f(headX + halfHead / 4, headY - halfHead);
            glVertex2f(headX + halfHead / 4, headY + halfHead);
            glVertex2f(headX - halfHead / 4, headY + halfHead);
        glEnd();

        glDisable(GL_BLEND);

        glPopMatrix();
    }

    // ============================================================
    // 顶行
    // ============================================================
    glPushMatrix();
    glTranslatef(0.0f, gTop.dy, 0.0f);

    glColor4f(1.0f, 1.0f, 1.0f, gTop.alpha);

    // ---------------- 暂停按钮 ----------------
    if (texPause != 0) {
        const JudgeLineRenderState* binding = findUIBindingState(1);
        float pauseSize = UI_PAUSE_SIZE_PX * uiScale;
        float px = padX;
        float py = topRowCenterY - pauseSize * 0.5f;   // 以竖直中心对齐

        glPushMatrix();
        pushUIBindingTransform(binding, px, py + pauseSize);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texPause);
        const float pauseAlpha = gTop.alpha * (binding ? binding->alpha : 1.0f);
        glColor4f(1.0f, 1.0f, 1.0f, pauseAlpha);

        glBegin(GL_QUADS);
            glTexCoord2f(0.0f, 1.0f); glVertex2f(px,             py);
            glTexCoord2f(1.0f, 1.0f); glVertex2f(px + pauseSize, py);
            glTexCoord2f(1.0f, 0.0f); glVertex2f(px + pauseSize, py + pauseSize);
            glTexCoord2f(0.0f, 0.0f); glVertex2f(px,             py + pauseSize);
        glEnd();

        glDisable(GL_TEXTURE_2D);
        glDisable(GL_BLEND);

        // 双击暂停提示
        if (pauseState == PAUSE_NONE && lastPauseClickTime > 0.0) {
            const float remain =
                (float)(PAUSE_DOUBLE_CLICK_SEC - (glfwGetTime() - lastPauseClickTime));
            if (remain > 0.0f) {
                const float frac = remain / (float)PAUSE_DOUBLE_CLICK_SEC;
                const float rOut = pauseSize * 0.95f;
                glColor4f(1.0f, 1.0f, 1.0f, pauseAlpha * 0.45f);
                drawRingArc(px + pauseSize * 0.5f, py + pauseSize * 0.5f,
                            rOut - 2.6f * uiScale, rOut,
                            3.14159265f * 0.5f,
                            3.14159265f * 0.5f - 6.2831853f * frac, 48);
            }
        }
        glPopMatrix();
    }

    // ---------------- 分数 ----------------
    {
        const JudgeLineRenderState* binding = findUIBindingState(4);
        char scoreStr[32];
        snprintf(scoreStr, sizeof(scoreStr), "%07d", score);
        float scoreW = getTextWidth(scoreStr, scoreSize) * 1.04;
        float scoreX = uiW - scoreW - padX + 1;
        glPushMatrix();
        pushUIBindingTransform(binding, uiW - padX,
                               topRowCenterY * 0.99f + scoreSize * 0.5f);
        glColor4f(1.0f, 1.0f, 1.0f,
                 gTop.alpha * (binding ? binding->alpha : 1.0f));
        renderText(scoreStr, scoreX, topRowCenterY * 0.99, scoreSize);
        glPopMatrix();
    }

    glPopMatrix();

    // ============================================================
    // 底行
    // ============================================================
    glPushMatrix();
    glTranslatef(0.0f, gBot.dy, 0.0f);

    // ---------------- 歌名 ----------------
    {
        const JudgeLineRenderState* binding = findUIBindingState(6);
        const char* songName = chartState.chartLoaded
            ? chartState.currentChart.meta.name.c_str()
            : UI_SONG_NAME;
        glPushMatrix();
        pushUIBindingTransform(binding, padX,
                               bottomRowCenterY - bottomFontSize * 0.5f);
        glColor4f(1.0f, 1.0f, 1.0f,
                 gBot.alpha * (binding ? binding->alpha : 1.0f));
        renderUTF8Text(songName, padX, bottomRowCenterY, bottomFontSize);
        glPopMatrix();
    }

    // ---------------- 等级 ----------------
    {
        const JudgeLineRenderState* binding = findUIBindingState(7);
        const char* levelText = chartState.chartLoaded
            ? chartState.currentChart.meta.level.c_str()
            : UI_LEVEL_TEXT;
        // 难度符号（如 IN/EZ/AT，不带数字）与定数（如 15）共用一次变换与绘制流程，
        // 只在两段之间留出比默认空格更宽的间距；定数仍贴右边缘。
        const std::string lv(levelText);
        std::string diff, rating;
        const size_t sp = lv.find_first_of(" \t");
        if (sp != std::string::npos) {
            diff = lv.substr(0, sp);
            rating = lv.substr(sp);
            while (!rating.empty() && (rating[0] == ' ' || rating[0] == '\t'))
                rating.erase(rating.begin());
        } else {
            diff = lv;
        }
        const float gap = 10.0f * uiScale;
        const float levelRight = uiW - padX;

        glPushMatrix();
        pushUIBindingTransform(binding, levelRight,
                               bottomRowCenterY - bottomFontSize * 0.5f);
        glColor4f(1.0f, 1.0f, 1.0f,
                 gBot.alpha * (binding ? binding->alpha : 1.0f));
        renderUTF8TextPair(diff.c_str(), rating.c_str(), gap,
                           levelRight, bottomRowCenterY, bottomFontSize);
        glPopMatrix();
    }

    glPopMatrix();

    // ---------------- Combo ----------------
    if (comboCount >= 3) {
        char comboStr[16];
        intToString(comboCount, comboStr, 16);

        float numSize   = UI_COMBO_NUM_SIZE_PX   * uiScale;
        float labelSize = UI_COMBO_LABEL_SIZE_PX * uiScale;
        const char* comboLabel = Autoplay ? "AUTOPLAY" : "COMBO";

        float numW   = getTextWidth(comboStr,   numSize);
        float labelW = getTextWidth(comboLabel, labelSize);

        float numX   = (uiW - numW)   * 0.5f;
        float labelX = (uiW - labelW) * 0.5f;

        // 数字中心
        float numCenterY = windowHeight - UI_COMBO_MARGIN_PX * uiScale - numSize * 0.65f;
        // 标签放在数字正下方
        float labelCenterY = numCenterY - numSize * 0.4f - labelSize * 0.5f - 2.0f * uiScale;

        const JudgeLineRenderState* numberBinding = findUIBindingState(2);
        glPushMatrix();
        pushUIBindingTransform(numberBinding, uiW * 0.5f, numCenterY);
        glColor4f(1.0f, 1.0f, 1.0f,
                 uiGlobalAlpha * (numberBinding ? numberBinding->alpha : 1.0f));
        renderText(comboStr, numX, numCenterY, numSize);
        glPopMatrix();

        const JudgeLineRenderState* labelBinding = findUIBindingState(3);
        glPushMatrix();
        pushUIBindingTransform(labelBinding, uiW * 0.5f, labelCenterY);
        glColor4f(1.0f, 1.0f, 1.0f,
                 uiGlobalAlpha * (labelBinding ? labelBinding->alpha : 1.0f));
        renderText(comboLabel, labelX, labelCenterY, labelSize);
        glPopMatrix();
    }

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

bool isPauseButtonAt(float x, float y) {
    if (texPause == 0) return false;

    const float uiW = (float)playfieldViewportW;
    const float padX = UI_TEXT_MARGIN_PX * 1.6f * uiScale;
    const float padY = UI_TEXT_MARGIN_PX * uiScale;
    const float pauseSize = UI_PAUSE_SIZE_PX * uiScale;
    const float scoreSize = UI_SCORE_SIZE_PX * uiScale;
    const float topRowCenterY = windowHeight - padY - scoreSize * 0.5f;
    const float px = padX;
    const float py = topRowCenterY - pauseSize * 0.5f;
    const float anchorX = px;
    const float anchorY = py + pauseSize;

    const JudgeLineRenderState* binding = findUIBindingState(1);
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float rotate = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    if (binding) {
        if (fabsf(binding->scaleX) <= 1e-6f ||
            fabsf(binding->scaleY) <= 1e-6f) {
            return false;
        }
        offsetX = pixelsToWorldX != 0.0f
            ? binding->waveOffsetX / pixelsToWorldX : 0.0f;
        offsetY = pixelsToWorldY != 0.0f
            ? binding->waveOffsetY / pixelsToWorldY : 0.0f;
        rotate = binding->rotate;
        scaleX = binding->scaleX;
        scaleY = binding->scaleY;
    }

    const float radians = rotate * (float)(M_PI / 180.0);
    const float dx = x - (anchorX + offsetX);
    const float dy = y - (anchorY + offsetY);
    const float localX = (cosf(radians) * dx + sinf(radians) * dy) / scaleX;
    const float localY = (-sinf(radians) * dx + cosf(radians) * dy) / scaleY;
    const float hitPadding = pauseSize * 0.5f;
    return localX >= -hitPadding && localX <= pauseSize + hitPadding &&
           localY >= -pauseSize - hitPadding && localY <= hitPadding;
}

// ============================================================
// 暂停界面
// ============================================================

static GLuint s_pauseBlurTex = 0;
static int s_pauseBlurWidth = 0, s_pauseBlurHeight = 0;
static bool s_pauseBlurSnapshotReady = false;
static bool s_pauseBlurSnapshotAttempted = false;

static bool ensurePauseBlurSnapshot();
static void resetPauseBlurSnapshot();

void renderPauseOverlay() {
    if (pauseState == PAUSE_NONE && pauseOverlayAlpha <= 0.001f && pauseBlurAmount <= 0.001f) {
        resetPauseBlurSnapshot();
        return;
    }
    if (pauseOverlayAlpha <= 0.001f && pauseBlurAmount <= 0.001f) return;

    glViewport(0, 0, windowWidth, windowHeight);

    const float uiW = (float)playfieldViewportW;
    const float dimL = -(float)playfieldViewportX;
    const float dimR = (float)windowWidth - (float)playfieldViewportX;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(dimL, dimR, 0, windowHeight, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    if (pauseBlurAmount > 0.001f && ensurePauseBlurSnapshot()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, s_pauseBlurTex);
        glColor4f(1.0f, 1.0f, 1.0f, pauseBlurAmount);
        glBegin(GL_QUADS);
            glTexCoord2f(0.0f, 0.0f); glVertex2f(dimL, 0.0f);
            glTexCoord2f(1.0f, 0.0f); glVertex2f(dimR, 0.0f);
            glTexCoord2f(1.0f, 1.0f); glVertex2f(dimR, (float)windowHeight);
            glTexCoord2f(0.0f, 1.0f); glVertex2f(dimL, (float)windowHeight);
        glEnd();
        glDisable(GL_TEXTURE_2D);
    }

    const double countdownElapsed = pauseState == PAUSE_COUNTDOWN
        ? std::max(0.0, glfwGetTime() - countdownStartTime) : 0.0;
    const float buttonExitT = std::min((float)(countdownElapsed / 0.15), 1.0f);
    const float buttonExitEased = buttonExitT * buttonExitT * (3.0f - 2.0f * buttonExitT);

    // ---- 暗色遮罩（带过渡） ----
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_TEXTURE_2D);
    glColor4f(0.0f, 0.0f, 0.0f, pauseOverlayAlpha);
    glBegin(GL_QUADS);
        glVertex2f(dimL, 0);
        glVertex2f(dimR, 0);
        glVertex2f(dimR, windowHeight);
        glVertex2f(dimL, windowHeight);
    glEnd();

    // ---- 暂停按钮（倒计时开始后淡出并下滑） ----
    if (pauseState == PAUSE_PAUSED || pauseState == PAUSE_COUNTDOWN) {
        float btnAlpha = (pauseOverlayAlpha > 0.0f) ? (pauseOverlayAlpha / 0.70f) : 0.0f;
        if (btnAlpha > 1.0f) btnAlpha = 1.0f;
        btnAlpha *= 1.0f - buttonExitEased;
        const float buttonOffsetX = -120.0f * uiScale * buttonExitEased;

        // 保持贴图宽高比，整体缩小
        const float BTN_BASE = 40.0f * uiScale;   // 原来 80
        const float BTN_GAP  = 90.0f * uiScale;

        auto calcSize = [](int tw, int th, float base, float& w, float& h) {
		    if (tw > 0 && th > 0) {
		        float aspect = (float)tw / (float)th;
		        h = base;                  // 高度固定为基准
		        w = base * aspect;         // 宽度按宽高比
		    } else {
		        w = base; h = base;
		    }
		};
		
        float backW, backH, restartW, restartH, resumeW, resumeH;
        calcSize(texBackW,    texBackH,    BTN_BASE, backW,    backH);
        calcSize(texRestartW, texRestartH, BTN_BASE, restartW, restartH);
        calcSize(texResumeW,  texResumeH,  BTN_BASE, resumeW,  resumeH);

        float totalWidth = backW + restartW + resumeW + BTN_GAP * 2.0f;
        float startX     = (uiW - totalWidth) * 0.5f;
        float centerY    = windowHeight * 0.5f;

        auto drawBtn = [&](GLuint tex, float x, float w, float h) {
            if (tex == 0) return;
            x += buttonOffsetX;
            float y = centerY - h * 0.5f;   // 各自按高度垂直居中
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, tex);
            glColor4f(1.0f, 1.0f, 1.0f, btnAlpha);
            glBegin(GL_QUADS);
                glTexCoord2f(0.0f, 1.0f); glVertex2f(x,         y);
                glTexCoord2f(1.0f, 1.0f); glVertex2f(x + w,     y);
                glTexCoord2f(1.0f, 0.0f); glVertex2f(x + w,     y + h);
                glTexCoord2f(0.0f, 0.0f); glVertex2f(x,         y + h);
            glEnd();
            glDisable(GL_TEXTURE_2D);
        };

        float bx = startX;
        drawBtn(texBack,    bx, backW,    backH);     bx += backW    + BTN_GAP;
        drawBtn(texRestart, bx, restartW, restartH);  bx += restartW + BTN_GAP;
        drawBtn(texResume,  bx, resumeW,  resumeH);
    }

    // ---- 倒计时数字 ----
    if (pauseState == PAUSE_COUNTDOWN) {
        float fontSize = 100.0f * uiScale;
        const float textY = windowHeight * 0.5f;
        const float slideDistance = 120.0f * uiScale;
        const float transition = (float)(fmod(countdownElapsed, 1.0) / 0.15);
        const float t = std::min(transition, 1.0f);
        const float eased = t * t * (3.0f - 2.0f * t);

        auto drawCountdownNumber = [&](int number, float xOffset, float alpha) {
            char countStr[8];
            snprintf(countStr, sizeof(countStr), "%d", number);
            const float textW = getTextWidth(countStr, fontSize);
            const float textX = (uiW - textW) * 0.5f + xOffset;
            glColor4f(1.0f, 1.0f, 1.0f, alpha);
            renderText(countStr, textX, textY, fontSize);
        };

        if (countdownElapsed >= 1.0 && t < 1.0f) {
            drawCountdownNumber(countdownNumber + 1,
                -slideDistance * eased, 1.0f - eased);
        }
        drawCountdownNumber(countdownNumber,
            slideDistance * (1.0f - eased), eased);
    }

    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

// ============================================================
// 全屏黑场遮罩（淡出淡入用）
// ============================================================
void renderScreenFadeOverlay() {
    if (screenFadeAlpha <= 0.001f) return;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, windowWidth, 0, windowHeight, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_TEXTURE_2D);
    glColor4f(0.0f, 0.0f, 0.0f, screenFadeAlpha);
    glBegin(GL_QUADS);
        glVertex2f(0, 0);
        glVertex2f(windowWidth, 0);
        glVertex2f(windowWidth, windowHeight);
        glVertex2f(0, windowHeight);
    glEnd();

    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

// ============================================================
// 纹理加载
// ============================================================
static float s_anisotropy = 0.0f;   // 0 = 还没查过

static float getMaxAnisotropy() {
    if (s_anisotropy == 0.0f) {
        s_anisotropy = 1.0f;
        if (phiGLHasAnisotropy()) {
            float maxA = 1.0f;
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxA);
            s_anisotropy = maxA > 8.0f ? 8.0f : maxA;
        }
    }
    return s_anisotropy;
}

// 假定目标纹理已经绑定
static void applySmoothFiltering() {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const bool canMipmap = phiGLHasMipmap();
    if (!canMipmap) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        return;
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    const float maxA = getMaxAnisotropy();
    if (maxA > 1.0f) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, maxA);
    }
}

GLuint loadTexture(const char* path, int* outW, int* outH) {
    stbi_set_flip_vertically_on_load(true);
    int width, height, channels;
    unsigned char* data = stbi_load(path, &width, &height, &channels, 4);
    if (!data) {
        std::cerr << "Failed to load texture: " << path
                  << " reason=" << (stbi_failure_reason() ? stbi_failure_reason() : "?")
                  << " errno=" << errno << std::endl;
        if (outW) *outW = 0;
        if (outH) *outH = 0;
        return 0;
    }

    GLuint texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    applySmoothFiltering();
    stbi_image_free(data);

    if (outW) *outW = width;
    if (outH) *outH = height;
    return texture;
}

GLuint getNoteTexture(int type, bool isMulti) {
    if (isMulti && doubleHint) {
        switch (type) {
            case NOTE_TYPE_TAP:   return texTapMH   ? texTapMH   : texTap;
            case NOTE_TYPE_DRAG:  return texDragMH  ? texDragMH  : texDrag;
            case NOTE_TYPE_FLICK: return texFlickMH ? texFlickMH : texFlick;
            case NOTE_TYPE_HOLD:  return texHoldMH  ? texHoldMH  : texHold;
            default:              return texTap;
        }
    }
    switch (type) {
        case NOTE_TYPE_TAP:   return texTap;
        case NOTE_TYPE_DRAG:  return texDrag;
        case NOTE_TYPE_FLICK: return texFlick;
        case NOTE_TYPE_HOLD:  return texHold;
        default:              return texTap;
    }
}

struct NoteTextureRegion {
    GLuint texture;
    float u0, v0, uScale, vScale;
};

static GLuint s_noteAtlasTexture = 0;
static NoteTextureRegion s_noteAtlasRegions[8] = {};

bool initNoteTextureAtlas() {
    if (s_noteAtlasTexture != 0) return true;

    const GLuint textures[8] = {
        texTap, texDrag, texFlick, texHold,
        texTapMH, texDragMH, texFlickMH, texHoldMH
    };
    const int widths[8] = {
        texTapW, texDragW, texFlickW, texHoldW,
        texTapMHW, texDragMHW, texFlickMHW, texHoldMHW
    };
    const int heights[8] = {
        texTapH, texDragH, texFlickH, texHoldH,
        texTapMHH, texDragMHH, texFlickMHH, texHoldMHH
    };

    struct AtlasSource {
        GLuint texture;
        int width;
        int height;
        std::vector<unsigned char> pixels;
    };
    std::vector<AtlasSource> sources;
    sources.reserve(8);
    int maxSourceWidth = 0;
    int maxSourceHeight = 0;
    for (int i = 0; i < 8; ++i) {
        if (textures[i] == 0 || widths[i] <= 0 || heights[i] <= 0) continue;
        int sourceIndex = 0;
        while (sourceIndex < (int)sources.size() &&
               sources[sourceIndex].texture != textures[i]) {
            ++sourceIndex;
        }
        if (sourceIndex == (int)sources.size()) {
            sources.emplace_back();
            AtlasSource& source = sources.back();
            source.texture = textures[i];
            source.width = widths[i];
            source.height = heights[i];
            source.pixels.resize((size_t)source.width * source.height * 4);
            maxSourceWidth = std::max(maxSourceWidth, widths[i]);
            maxSourceHeight = std::max(maxSourceHeight, heights[i]);
        }
    }
    if (sources.empty()) return false;

    // mipmap 会把格边和留白一起平均，留白至少要撑到第 2 级 mip
    const int NOTE_ATLAS_PAD = 4;
    const int cellWidth = maxSourceWidth + NOTE_ATLAS_PAD * 2;
    const int cellHeight = maxSourceHeight + NOTE_ATLAS_PAD * 2;
    GLint maxTextureSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    if (cellWidth > maxTextureSize / 4 || cellHeight > maxTextureSize / 2) {
        std::cerr << "[Notes] Note textures exceed the supported atlas size" << std::endl;
        return false;
    }
    const int atlasWidth = cellWidth * 4;
    const int atlasHeight = cellHeight * 2;
    std::vector<unsigned char> atlasPixels(
        (size_t)atlasWidth * atlasHeight * 4, 0);

    GLint previousTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
    for (size_t i = 0; i < sources.size(); ++i) {
        AtlasSource& source = sources[i];
        glBindTexture(GL_TEXTURE_2D, source.texture);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      source.pixels.data());
        const int cellX = (int)(i % 4) * cellWidth;
        const int cellY = (int)(i / 4) * cellHeight;
        for (int y = -NOTE_ATLAS_PAD; y < source.height + NOTE_ATLAS_PAD; ++y) {
            const int sourceY = std::max(0, std::min(y, source.height - 1));
            for (int x = -NOTE_ATLAS_PAD; x < source.width + NOTE_ATLAS_PAD; ++x) {
                const int sourceX = std::max(0, std::min(x, source.width - 1));
                const unsigned char* src =
                    source.pixels.data() +
                    ((size_t)sourceY * source.width + sourceX) * 4;
                unsigned char* dst =
                    atlasPixels.data() +
                    ((size_t)(cellY + y + NOTE_ATLAS_PAD) * atlasWidth
                     + cellX + x + NOTE_ATLAS_PAD) * 4;
                memcpy(dst, src, 4);
            }
        }
    }

    glGenTextures(1, &s_noteAtlasTexture);
    if (s_noteAtlasTexture == 0) {
        glBindTexture(GL_TEXTURE_2D, (GLuint)previousTexture);
        std::cerr << "[Notes] Failed to create note texture atlas" << std::endl;
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, s_noteAtlasTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlasWidth, atlasHeight, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, atlasPixels.data());
    applySmoothFiltering();
    glBindTexture(GL_TEXTURE_2D, (GLuint)previousTexture);

    for (int i = 0; i < 8; ++i) {
        if (textures[i] == 0 || widths[i] <= 0 || heights[i] <= 0) continue;
        for (size_t sourceIndex = 0; sourceIndex < sources.size(); ++sourceIndex) {
            if (sources[sourceIndex].texture != textures[i]) continue;
            const int cellX = (int)(sourceIndex % 4) * cellWidth;
            const int cellY = (int)(sourceIndex / 4) * cellHeight;
            s_noteAtlasRegions[i].texture = textures[i];
            s_noteAtlasRegions[i].u0 = (float)(cellX + NOTE_ATLAS_PAD) / atlasWidth;
            s_noteAtlasRegions[i].v0 = (float)(cellY + NOTE_ATLAS_PAD) / atlasHeight;
            s_noteAtlasRegions[i].uScale = (float)widths[i] / atlasWidth;
            s_noteAtlasRegions[i].vScale = (float)heights[i] / atlasHeight;
            break;
        }
    }
    return true;
}

void cleanupNoteTextureAtlas() {
    if (s_noteAtlasTexture != 0) {
        glDeleteTextures(1, &s_noteAtlasTexture);
        s_noteAtlasTexture = 0;
    }
    memset(s_noteAtlasRegions, 0, sizeof(s_noteAtlasRegions));
}

static const NoteTextureRegion* getNoteTextureRegion(GLuint texture) {
    for (int i = 0; i < 8; ++i) {
        if (s_noteAtlasRegions[i].texture == texture) {
            return &s_noteAtlasRegions[i];
        }
    }
    return nullptr;
}

void getNoteTextureSize(int type, bool isMulti, int* outW, int* outH) {
    if (isMulti && doubleHint) {
        switch (type) {
            case NOTE_TYPE_TAP:
                if (texTapMHW > 0) { *outW = texTapMHW; *outH = texTapMHH; }
                else { *outW = texTapW; *outH = texTapH; } break;
            case NOTE_TYPE_DRAG:
                if (texDragMHW > 0) { *outW = texDragMHW; *outH = texDragMHH; }
                else { *outW = texDragW; *outH = texDragH; } break;
            case NOTE_TYPE_FLICK:
                if (texFlickMHW > 0) { *outW = texFlickMHW; *outH = texFlickMHH; }
                else { *outW = texFlickW; *outH = texFlickH; } break;
            case NOTE_TYPE_HOLD:
                if (texHoldMHW > 0) { *outW = texHoldMHW; *outH = texHoldMHH; }
                else { *outW = texHoldW; *outH = texHoldH; } break;
            default: *outW = texTapW; *outH = texTapH; break;
        }
    } else {
        switch (type) {
            case NOTE_TYPE_TAP:   *outW = texTapW;   *outH = texTapH;   break;
            case NOTE_TYPE_DRAG:  *outW = texDragW;  *outH = texDragH;  break;
            case NOTE_TYPE_FLICK: *outW = texFlickW; *outH = texFlickH; break;
            case NOTE_TYPE_HOLD:  *outW = texHoldW;  *outH = texHoldH;  break;
            default:              *outW = texTapW;   *outH = texTapH;   break;
        }
    }
}

// ============================================================
// 资源包贴图
// ============================================================

static GLuint s_holdBodyTex = 0;
static GLuint s_holdBodyTexMH = 0;
static GLuint s_particleTexture = 0;

static void deleteNoteTextures() {
    GLuint* textures[] = {
        &texTap, &texDrag, &texFlick, &texHold,
        &texTapMH, &texDragMH, &texFlickMH, &texHoldMH,
        &hitFxTexture, &s_holdBodyTex, &s_holdBodyTexMH, &s_particleTexture
    };
    for (GLuint* texture : textures) {
        if (*texture != 0) {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    texTapW = texTapH = 0;
    texDragW = texDragH = 0;
    texFlickW = texFlickH = 0;
    texHoldW = texHoldH = 0;
    texTapMHW = texTapMHH = 0;
    texDragMHW = texDragMHH = 0;
    texFlickMHW = texFlickMHH = 0;
    texHoldMHW = texHoldMHH = 0;
}

// 从 hold 贴图裁出 body 段
static GLuint buildHoldBodyTexture(GLuint holdTex, int texW, int texH,
                                   int tailPx, int headPx) {
    const int bodyH = texH - tailPx - headPx;
    if (holdTex == 0 || texW <= 0 || bodyH <= 0) return 0;

    std::vector<unsigned char> pixels((size_t)texW * texH * 4);
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    glBindTexture(GL_TEXTURE_2D, holdTex);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

    std::vector<unsigned char> body((size_t)texW * bodyH * 4);
    // stb 已上下翻转：行 texH-tailPx-1 是尾部边界，行 headPx 是头部边界；
    // 倒序拷贝成 top-left 顺序
    for (int row = 0; row < bodyH; ++row) {
        const int srcRow = texH - tailPx - 1 - row;
        memcpy(body.data() + (size_t)row * texW * 4,
               pixels.data() + (size_t)srcRow * texW * 4,
               (size_t)texW * 4);
    }

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texW, bodyH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, body.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glBindTexture(GL_TEXTURE_2D, (GLuint)previous);
    return texture;
}

// 加载资源包里的贴图
void loadResourcePackTextures() {
    cleanupNoteTextureAtlas();
    deleteNoteTextures();

    struct NoteTextureSpec {
        const char* packName;
        const char* fallback;
        GLuint* texture;
        int* width;
        int* height;
    };
    const NoteTextureSpec specs[] = {
        {"click.png",    "assets/click.png",      &texTap,     &texTapW,     &texTapH},
        {"click_mh.png", "assets/click_mh.png",   &texTapMH,   &texTapMHW,   &texTapMHH},
        {"drag.png",     "assets/drag.png",     &texDrag,    &texDragW,    &texDragH},
        {"drag_mh.png",  "assets/drag_mh.png",  &texDragMH,  &texDragMHW,  &texDragMHH},
        {"flick.png",    "assets/flick.png",    &texFlick,   &texFlickW,   &texFlickH},
        {"flick_mh.png", "assets/flick_mh.png", &texFlickMH, &texFlickMHW, &texFlickMHH},
        {"hold.png",     "assets/hold.png",     &texHold,    &texHoldW,    &texHoldH},
        {"hold_mh.png",  "assets/hold_mh.png",  &texHoldMH,  &texHoldMHW,  &texHoldMHH},
    };
    for (const NoteTextureSpec& spec : specs) {
        const std::string path = resourcePackTexture(spec.packName, spec.fallback);
        *spec.texture = loadTexture(path.c_str(), spec.width, spec.height);
    }
    hitFxTexture = loadTexture(
        resourcePackTexture("hit_fx.png", "assets/hit_fx.png").c_str());

    const std::string particlePath = resourcePackFile("particle.png");
    if (!particlePath.empty()) {
        s_particleTexture = loadTexture(particlePath.c_str());
    }

    if (g_resourcePack.holdRepeat) {
        s_holdBodyTex = buildHoldBodyTexture(texHold, texHoldW, texHoldH,
                                             g_resourcePack.holdAtlasTail,
                                             g_resourcePack.holdAtlasHead);
        s_holdBodyTexMH = buildHoldBodyTexture(texHoldMH, texHoldMHW, texHoldMHH,
                                               g_resourcePack.holdAtlasMHTail,
                                               g_resourcePack.holdAtlasMHHead);
    }

    if (!initNoteTextureAtlas()) {
        std::cerr << "Note texture atlas unavailable; using individual note textures"
                  << std::endl;
    }
}

void reloadResourcePackTextures() {
    loadResourcePackTextures();
}

void cleanupResourcePackTextures() {
    cleanupNoteTextureAtlas();
    deleteNoteTextures();
}

// ============================================================
// 背景模糊
// ============================================================

static GLuint s_blurProg = 0;
static GLint  s_blurTexLoc    = -1;
static GLint  s_blurTexelLoc  = -1;
static GLint  s_blurDirLoc    = -1;
static GLint  s_blurRadiusLoc = -1;

// 曲绘模糊图
static GLuint s_bgBlurTex = 0;
static int    s_bgBlurW = 0, s_bgBlurH = 0;

const char* BLUR_VS =
    "#version 120\n"
    "varying vec2 vTexCoord;\n"
    "void main() {\n"
    "    vTexCoord = gl_MultiTexCoord0.xy;\n"
    "    gl_Position = gl_Vertex;\n"
    "}\n";

static const char* BLUR_FS =
    "#version 120\n"
    "uniform sampler2D uTexture;\n"
    "uniform vec2 uTexelSize;\n"
    "uniform vec2 uDirection;\n"
    "uniform float uRadius;\n"
    "varying vec2 vTexCoord;\n"
    "void main() {\n"
    "    float w[5];\n"
    "    w[0] = 0.227027;\n"
    "    w[1] = 0.194595;\n"
    "    w[2] = 0.121622;\n"
    "    w[3] = 0.054054;\n"
    "    w[4] = 0.016216;\n"
    "    vec2 off = uTexelSize * uDirection * uRadius;\n"
    "    vec4 sum = texture2D(uTexture, vTexCoord) * w[0];\n"
    "    for (int i = 1; i < 5; ++i) {\n"
    "        sum += texture2D(uTexture, vTexCoord + off * float(i)) * w[i];\n"
    "        sum += texture2D(uTexture, vTexCoord - off * float(i)) * w[i];\n"
    "    }\n"
    "    gl_FragColor = sum;\n"
    "}\n";

GLuint compileShader(GLenum type, const char* src, const char* label) {
    // 源码统一按 GLSL 120 写
    const char* adapted = phiGLAdaptShader(src, type);
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &adapted, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        std::cerr << "[" << label << "] Shader compile failed: " << log << std::endl;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkShaderPair(const char* vsSrc, const char* fsSrc, const char* label) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc, label);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc, label);
    if (vs == 0 || fs == 0) return 0;

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        std::cerr << "[" << label << "] Program link failed: " << log << std::endl;
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

// uniform 只有在程序是当前绑定时才生效，所以先 glUseProgram 再设采样器
void bindShaderTex(int unit, GLint loc, GLuint tex) {
    glActiveTexture((GLenum)(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnable(GL_TEXTURE_2D);
    if (loc >= 0) glUniform1i(loc, unit);
}

static bool initBlurShader() {
    if (s_blurProg != 0) return true;

    GLuint vs = compileShader(GL_VERTEX_SHADER, BLUR_VS, "Blur");
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, BLUR_FS, "Blur");
    if (vs == 0 || fs == 0) return false;

    s_blurProg = glCreateProgram();
    glAttachShader(s_blurProg, vs);
    glAttachShader(s_blurProg, fs);
    glLinkProgram(s_blurProg);

    GLint ok = 0;
    glGetProgramiv(s_blurProg, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(s_blurProg, sizeof(log), NULL, log);
        std::cerr << "[Blur] Program link failed: " << log << std::endl;
        glDeleteProgram(s_blurProg);
        s_blurProg = 0;
        glDeleteShader(vs);
        glDeleteShader(fs);
        return false;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);

    s_blurTexLoc    = glGetUniformLocation(s_blurProg, "uTexture");
    s_blurTexelLoc  = glGetUniformLocation(s_blurProg, "uTexelSize");
    s_blurDirLoc    = glGetUniformLocation(s_blurProg, "uDirection");
    s_blurRadiusLoc = glGetUniformLocation(s_blurProg, "uRadius");
    return true;
}

static void createFbo(GLuint& fbo, GLuint& tex, int w, int h) {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, tex, 0);

    GLuint stencilRb = 0;
    glGenRenderbuffers(1, &stencilRb);
    glBindRenderbuffer(GL_RENDERBUFFER, stencilRb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, stencilRb);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void deleteFbo(GLuint& fbo, GLuint& tex) {
    if (fbo != 0) {
        // 顺便清掉下可能挂载的 renderbuffer
        GLint rb = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGetFramebufferAttachmentParameteriv(
            GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &rb);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (rb != 0) {
            GLuint rbuf = (GLuint)rb;
            glDeleteRenderbuffers(1, &rbuf);
        }
        glDeleteFramebuffers(1, &fbo);
        fbo = 0;
    }
    if (tex != 0) { glDeleteTextures(1, &tex); tex = 0; }
}

// 噪域遮罩网格用的普通 RGBA8 目标：无 stencil，尺寸是 1/4 窗口的非 2 次幂，
// 所以必须确认附件完整，不能像 createFbo 那样假定成功。
bool createPlainFbo(GLuint& fbo, GLuint& tex, int w, int h, bool nearest) {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    GLint filter = nearest ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, tex, 0);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

// ============================================================
// 曲绘模糊图
// ============================================================

static void boxBlurH(const unsigned char* src, unsigned char* dst,
                     int w, int h, int r) {
    const int count = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        const unsigned char* row = src + (size_t)y * w * 4;
        unsigned char* out = dst + (size_t)y * w * 4;

        int sr = 0, sg = 0, sb = 0, sa = 0;
        for (int k = -r; k <= r; ++k) {
            int x = k < 0 ? 0 : (k >= w ? w - 1 : k);
            const unsigned char* c = row + x * 4;
            sr += c[0]; sg += c[1]; sb += c[2]; sa += c[3];
        }

        for (int x = 0; x < w; ++x) {
            out[x * 4 + 0] = (unsigned char)(sr / count);
            out[x * 4 + 1] = (unsigned char)(sg / count);
            out[x * 4 + 2] = (unsigned char)(sb / count);
            out[x * 4 + 3] = (unsigned char)(sa / count);

            int addX = x + r + 1; if (addX > w - 1) addX = w - 1;
            int subX = x - r;     if (subX < 0)     subX = 0;
            const unsigned char* a = row + addX * 4;
            const unsigned char* s = row + subX * 4;
            sr += a[0] - s[0]; sg += a[1] - s[1];
            sb += a[2] - s[2]; sa += a[3] - s[3];
        }
    }
}

static void boxBlurV(const unsigned char* src, unsigned char* dst,
                     int w, int h, int r) {
    const int count = 2 * r + 1;
    for (int x = 0; x < w; ++x) {
        int sr = 0, sg = 0, sb = 0, sa = 0;
        for (int k = -r; k <= r; ++k) {
            int y = k < 0 ? 0 : (k >= h ? h - 1 : k);
            const unsigned char* c = src + ((size_t)y * w + x) * 4;
            sr += c[0]; sg += c[1]; sb += c[2]; sa += c[3];
        }

        for (int y = 0; y < h; ++y) {
            unsigned char* out = dst + ((size_t)y * w + x) * 4;
            out[0] = (unsigned char)(sr / count);
            out[1] = (unsigned char)(sg / count);
            out[2] = (unsigned char)(sb / count);
            out[3] = (unsigned char)(sa / count);

            int addY = y + r + 1; if (addY > h - 1) addY = h - 1;
            int subY = y - r;     if (subY < 0)     subY = 0;
            const unsigned char* a = src + ((size_t)addY * w + x) * 4;
            const unsigned char* s = src + ((size_t)subY * w + x) * 4;
            sr += a[0] - s[0]; sg += a[1] - s[1];
            sb += a[2] - s[2]; sa += a[3] - s[3];
        }
    }
}

void rebuildBackgroundBlurTexture() {
    if (s_bgBlurTex != 0) { glDeleteTextures(1, &s_bgBlurTex); s_bgBlurTex = 0; }
    s_bgBlurW = s_bgBlurH = 0;
    if (bgTexture == 0 || bgTextureW <= 0 || bgTextureH <= 0) return;

    const int downscale = COVER_BLUR_DOWNSCALE > 0 ? COVER_BLUR_DOWNSCALE : 1;
    int w = bgTextureW / downscale;
    int h = bgTextureH / downscale;
    if (w < 4) w = 4;
    if (h < 4) h = 4;

    GLuint fbo = 0, tex = 0;
    if (!createPlainFbo(fbo, tex, w, h, false)) {
        if (fbo != 0) glDeleteFramebuffers(1, &fbo);
        if (tex != 0) glDeleteTextures(1, &tex);
        std::cerr << "[Cover] blur FBO incomplete; using unblurred cover" << std::endl;
        return;
    }

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLint prevViewport[4];
    glGetIntegerv(GL_VIEWPORT, prevViewport);
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevTex2D = glIsEnabled(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, bgTexture);
    GLint prevMinFilter = GL_LINEAR;
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &prevMinFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    bool anisoTouched = phiGLHasAnisotropy();
    GLfloat prevAniso = 1.0f;
    if (anisoTouched) {
        glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &prevAniso);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, bgTexture);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(-1.0f, -1.0f);
        glTexCoord2f(1, 0); glVertex2f( 1.0f, -1.0f);
        glTexCoord2f(1, 1); glVertex2f( 1.0f,  1.0f);
        glTexCoord2f(0, 1); glVertex2f(-1.0f,  1.0f);
    glEnd();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();

    std::vector<unsigned char> pixels((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (!prevTex2D) glDisable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, bgTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, prevMinFilter);
    if (anisoTouched) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, prevAniso);
    }

    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);

    if (COVER_BLUR_RADIUS > 0 && COVER_BLUR_ITERATIONS > 0) {
        std::vector<unsigned char> tmp(pixels.size());
        for (int it = 0; it < COVER_BLUR_ITERATIONS; ++it) {
            boxBlurH(pixels.data(), tmp.data(), w, h, COVER_BLUR_RADIUS);
            boxBlurV(tmp.data(), pixels.data(), w, h, COVER_BLUR_RADIUS);
        }
    }

    glGenTextures(1, &s_bgBlurTex);
    glBindTexture(GL_TEXTURE_2D, s_bgBlurTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    s_bgBlurW = w;
    s_bgBlurH = h;

    glColor4f(1, 1, 1, 1);
}

void cleanupBackgroundBlur() {
    if (s_bgBlurTex != 0) { glDeleteTextures(1, &s_bgBlurTex); s_bgBlurTex = 0; }
    s_bgBlurW = s_bgBlurH = 0;
    if (s_pauseBlurTex != 0) { glDeleteTextures(1, &s_pauseBlurTex); s_pauseBlurTex = 0; }
    s_pauseBlurWidth = s_pauseBlurHeight = 0;
    if (s_blurProg != 0) { glDeleteProgram(s_blurProg); s_blurProg = 0; }

    cleanupBlockAreas();
}

void drawFullscreenQuad() {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, -1.0f);
        glTexCoord2f(1.0f, 0.0f); glVertex2f( 1.0f, -1.0f);
        glTexCoord2f(1.0f, 1.0f); glVertex2f( 1.0f,  1.0f);
        glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f,  1.0f);
    glEnd();

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

static void blurPass(GLuint srcTex, GLuint dstFbo, int w, int h,
                     float dirX, float dirY, float radius) {
    glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
    glViewport(0, 0, w, h);

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);

    glUseProgram(s_blurProg);
    glUniform1i(s_blurTexLoc, 0);
    glUniform2f(s_blurTexelLoc, 1.0f / (float)w, 1.0f / (float)h);
    glUniform2f(s_blurDirLoc, dirX, dirY);
    glUniform1f(s_blurRadiusLoc, radius);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    glEnable(GL_TEXTURE_2D);

    glColor4f(1, 1, 1, 1);
    drawFullscreenQuad();

    glUseProgram(0);
}

static void resetPauseBlurSnapshot() {
    s_pauseBlurSnapshotReady = false;
    s_pauseBlurSnapshotAttempted = false;
}

static bool ensurePauseBlurSnapshot() {
    if (s_pauseBlurSnapshotReady &&
        s_pauseBlurWidth == windowWidth && s_pauseBlurHeight == windowHeight)
        return true;
    if (s_pauseBlurWidth != windowWidth || s_pauseBlurHeight != windowHeight) {
        s_pauseBlurSnapshotReady = false;
        s_pauseBlurSnapshotAttempted = false;
    }
    if (s_pauseBlurSnapshotAttempted) return false;
    s_pauseBlurSnapshotAttempted = true;
    if (windowWidth <= 0 || windowHeight <= 0) return false;

    const int downscale = COVER_BLUR_DOWNSCALE > 0 ? COVER_BLUR_DOWNSCALE : 1;
    int w = windowWidth / downscale;
    int h = windowHeight / downscale;
    if (w < 4) w = 4;
    if (h < 4) h = 4;

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLint prevViewport[4];
    glGetIntegerv(GL_VIEWPORT, prevViewport);
    const GLboolean prevBlend = glIsEnabled(GL_BLEND);
    const GLboolean prevTex2D = glIsEnabled(GL_TEXTURE_2D);

    // 把当前已渲染好的帧抓成全分辨率纹理
    GLuint fullTex = 0;
    glGenTextures(1, &fullTex);
    glBindTexture(GL_TEXTURE_2D, fullTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, windowWidth, windowHeight, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, windowWidth, windowHeight);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0,
                        windowWidth, windowHeight);

    // 双线性降到 1/N 小 FBO
    GLuint smallFbo = 0, smallTex = 0;
    if (!createPlainFbo(smallFbo, smallTex, w, h, false)) {
        glDeleteTextures(1, &fullTex);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, smallFbo);
    glViewport(0, 0, w, h);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, fullTex);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(-1.0f, -1.0f);
        glTexCoord2f(1, 0); glVertex2f( 1.0f, -1.0f);
        glTexCoord2f(1, 1); glVertex2f( 1.0f,  1.0f);
        glTexCoord2f(0, 1); glVertex2f(-1.0f,  1.0f);
    glEnd();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();

    // 小图回读转CPU 可分离 box blur
    std::vector<unsigned char> pixels((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (COVER_BLUR_RADIUS > 0 && COVER_BLUR_ITERATIONS > 0) {
        std::vector<unsigned char> tmp(pixels.size());
        for (int it = 0; it < COVER_BLUR_ITERATIONS; ++it) {
            boxBlurH(pixels.data(), tmp.data(), w, h, COVER_BLUR_RADIUS);
            boxBlurV(tmp.data(), pixels.data(), w, h, COVER_BLUR_RADIUS);
        }
    }

    // 结果存成小纹理
    if (s_pauseBlurTex == 0) glGenTextures(1, &s_pauseBlurTex);
    glBindTexture(GL_TEXTURE_2D, s_pauseBlurTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    deleteFbo(smallFbo, smallTex);
    glDeleteTextures(1, &fullTex);

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (!prevTex2D) glDisable(GL_TEXTURE_2D);
    glColor4f(1, 1, 1, 1);

    s_pauseBlurWidth = windowWidth;
    s_pauseBlurHeight = windowHeight;
    s_pauseBlurSnapshotReady = true;
    return true;
}

// 场景捕获 + 模糊后处理（暂停用）

static GLuint s_sceneFbo      = 0, s_sceneTex      = 0;
static GLuint s_sceneBlurFbo  = 0, s_sceneBlurTex  = 0;
static int    s_sceneFboW = 0, s_sceneFboH = 0;

static void ensureSceneFbos(int w, int h) {
    if (s_sceneFbo != 0 && s_sceneFboW == w && s_sceneFboH == h) return;
    deleteFbo(s_sceneFbo, s_sceneTex);
    deleteFbo(s_sceneBlurFbo, s_sceneBlurTex);
    s_sceneFboW = w;
    s_sceneFboH = h;
    createFbo(s_sceneFbo,     s_sceneTex,     w, h);
    createFbo(s_sceneBlurFbo, s_sceneBlurTex, w, h);
}

bool beginSceneCapture() {
    if (!initBlurShader()) return false;
    ensureSceneFbos(windowWidth, windowHeight);
    if (s_sceneFbo == 0) return false;

    glBindFramebuffer(GL_FRAMEBUFFER, s_sceneFbo);
    glViewport(0, 0, windowWidth, windowHeight);
    glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

void endSceneCaptureAndRender(float blurAmount) {
    if (s_sceneTex == 0 || s_sceneBlurTex == 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, windowWidth, windowHeight);
        return;
    }

    float radius = 0.5f + blurAmount * 2.5f;

    blurPass(s_sceneTex,     s_sceneBlurFbo, windowWidth, windowHeight, 1.0f, 0.0f, radius);
    blurPass(s_sceneBlurTex, s_sceneFbo,     windowWidth, windowHeight, 0.0f, 1.0f, radius);
    // 结果落在 s_sceneTex

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, windowWidth, windowHeight);
    glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, 1, 0, 1, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s_sceneTex);
    glColor4f(1, 1, 1, 1);

    glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 0);
        glTexCoord2f(1, 0); glVertex2f(1, 0);
        glTexCoord2f(1, 1); glVertex2f(1, 1);
        glTexCoord2f(0, 1); glVertex2f(0, 1);
    glEnd();

    glDisable(GL_TEXTURE_2D);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

void cleanupSceneCapture() {
    deleteFbo(s_sceneFbo,     s_sceneTex);
    deleteFbo(s_sceneBlurFbo, s_sceneBlurTex);
    s_sceneFboW = s_sceneFboH = 0;
    if (s_pauseBlurTex != 0) { glDeleteTextures(1, &s_pauseBlurTex); s_pauseBlurTex = 0; }
    s_pauseBlurWidth = s_pauseBlurHeight = 0;
    resetPauseBlurSnapshot();
}

static void coverUvForAspect(int texW, int texH, float dstAspect,
                             float& u0, float& v0, float& u1, float& v1) {
    u0 = 0.0f; v0 = 0.0f; u1 = 1.0f; v1 = 1.0f;
    if (texW <= 0 || texH <= 0) return;

    float srcAspect = (float)texW / (float)texH;
    if (srcAspect > dstAspect) {
        float frac = dstAspect / srcAspect;
        u0 = (1.0f - frac) * 0.5f;
        u1 = 1.0f - u0;
    } else if (srcAspect < dstAspect) {
        float frac = srcAspect / dstAspect;
        v0 = (1.0f - frac) * 0.5f;
        v1 = 1.0f - v0;
    }
}

void renderBackground() {
    if (bgTexture == 0) return;

    glViewport(0, 0, windowWidth, windowHeight);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(orthoLeftFull, orthoRightFull, orthoBottom, orthoTop, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);

    float aspect = (float)windowWidth / (float)windowHeight;
    float bgW = orthoRightFull - orthoLeftFull;
    float bgH = bgW / aspect;
    if (bgH < orthoTop - orthoBottom) {
        bgH = orthoTop - orthoBottom;
        bgW = bgH * aspect;
    }
    float x0 = -bgW * 0.5f, x1 = bgW * 0.5f;
    float y0 = -bgH * 0.5f, y1 = bgH * 0.5f;

    const bool blurred = (s_bgBlurTex != 0);
    GLuint coverTex = blurred ? s_bgBlurTex : bgTexture;
    int coverW = blurred ? s_bgBlurW : bgTextureW;
    int coverH = blurred ? s_bgBlurH : bgTextureH;

    float u0, v0, u1, v1;
    coverUvForAspect(coverW, coverH, aspect, u0, v0, u1, v1);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, coverTex);
    glColor4f(0.7f, 0.7f, 0.7f, 1.0f);

    glBegin(GL_QUADS);
        glTexCoord2f(u0, v0); glVertex2f(x0, y0);
        glTexCoord2f(u1, v0); glVertex2f(x1, y0);
        glTexCoord2f(u1, v1); glVertex2f(x1, y1);
        glTexCoord2f(u0, v1); glVertex2f(x0, y1);
    glEnd();

    glDisable(GL_TEXTURE_2D);
    glColor4f(0, 0, 0, backgroundDimAlpha);
    glBegin(GL_QUADS);
        glVertex2f(x0, y0);
        glVertex2f(x1, y0);
        glVertex2f(x1, y1);
        glVertex2f(x0, y1);
    glEnd();

    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);

    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

// ============================================================
// 演奏区俩边条
// ============================================================
void renderPlayfieldBars() {
    if (playfieldViewportW >= windowWidth) return;
    if (bgTexture == 0 || s_bgBlurTex == 0) return;

    float introAlpha = applyEasing(chartIntroProgress, EASE_IN_OUT_CUBIC);
    if (introAlpha < 0.0f) introAlpha = 0.0f;
    if (introAlpha > 1.0f) introAlpha = 1.0f;
    const float barAlpha = (introAlpha < uiGlobalAlpha) ? introAlpha : uiGlobalAlpha;
    if (barAlpha <= 0.001f) return;

    const float aspect = (float)windowWidth / (float)windowHeight;
    float u0, v0, u1, v1;
    coverUvForAspect(s_bgBlurW, s_bgBlurH, aspect, u0, v0, u1, v1);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, windowWidth, 0, windowHeight, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    const float winW = (float)windowWidth;
    const float h = (float)windowHeight;
    const float leftEdge  = (float)playfieldViewportX;
    const float rightEdge = (float)(playfieldViewportX + playfieldViewportW);
    const float leftUv    = u0 + (leftEdge / winW) * (u1 - u0);
    const float rightUv   = u0 + (rightEdge / winW) * (u1 - u0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s_bgBlurTex);
    glColor4f(PLAYFIELD_BAR_TINT, PLAYFIELD_BAR_TINT, PLAYFIELD_BAR_TINT, barAlpha);
    glBegin(GL_QUADS);
        glTexCoord2f(u0,     v0); glVertex2f(0.0f,     0.0f);
        glTexCoord2f(leftUv, v0); glVertex2f(leftEdge, 0.0f);
        glTexCoord2f(leftUv, v1); glVertex2f(leftEdge, h);
        glTexCoord2f(u0,     v1); glVertex2f(0.0f,     h);
        glTexCoord2f(rightUv, v0); glVertex2f(rightEdge,          0.0f);
        glTexCoord2f(u1,      v0); glVertex2f(winW,               0.0f);
        glTexCoord2f(u1,      v1); glVertex2f(winW,               h);
        glTexCoord2f(rightUv, v1); glVertex2f(rightEdge,          h);
    glEnd();

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

// ============================================================
// 全屏模糊曲绘背景
// ============================================================

void renderBlurredFullscreenBackground(float alpha, float dimAlpha) {
    if (bgTexture == 0) return;

    const bool blurred = (s_bgBlurTex != 0);
    GLuint coverTex = blurred ? s_bgBlurTex : bgTexture;
    int coverW = blurred ? s_bgBlurW : bgTextureW;
    int coverH = blurred ? s_bgBlurH : bgTextureH;

    const float aspect = (float)windowWidth / (float)windowHeight;
    float u0, v0, u1, v1;
    coverUvForAspect(coverW, coverH, aspect, u0, v0, u1, v1);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, coverTex);
    glColor4f(1, 1, 1, alpha);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glBegin(GL_QUADS);
        glTexCoord2f(u0, v0); glVertex2f(-1, -1);
        glTexCoord2f(u1, v0); glVertex2f( 1, -1);
        glTexCoord2f(u1, v1); glVertex2f( 1,  1);
        glTexCoord2f(u0, v1); glVertex2f(-1,  1);
    glEnd();

    glDisable(GL_TEXTURE_2D);

    if (dimAlpha > 0.0f) {
        glColor4f(0.0f, 0.0f, 0.0f, dimAlpha);
        glBegin(GL_QUADS);
            glVertex2f(-1, -1);
            glVertex2f( 1, -1);
            glVertex2f( 1,  1);
            glVertex2f(-1,  1);
        glEnd();
    }

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();

    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
}

// ============================================================
// 判定线绘制顺序
// ============================================================

// 与官方 Chart::order 保持一致：按 zOrder 升序，相同 zOrder 用谱面原始下标稳定排序。
// 官方会把 attachUI 的线从 order 中排除；这里保留它们，但各渲染入口仍会跳过，
// 因此结果一致。
static const std::vector<int>& getJudgeLineDrawOrder() {
    static std::vector<int> order;
    const int count = chartState.activeLineCount;
    order.resize((size_t)count);
    for (int i = 0; i < count; ++i) order[(size_t)i] = i;
    std::sort(order.begin(), order.end(), [](int a, int b) {
        const int za = chartState.currentChart.judgeLines[a].zOrder;
        const int zb = chartState.currentChart.judgeLines[b].zOrder;
        return za != zb ? za < zb : a < b;
    });
    return order;
}

// ============================================================
// Note 渲染
// ============================================================

static std::vector<float> s_noteBatch;

void renderNotes() {
    float halfW = noteHalfWidthWorld();

    const float clipPadX = (orthoRight - orthoLeft) * 0.02f;
    const float clipPadY = (orthoTop - orthoBottom) * 0.02f;
    const float clipLeft   = orthoLeft   - clipPadX;
    const float clipRight  = orthoRight  + clipPadX;
    const float clipBottom = orthoBottom - clipPadY;
    const float clipTop    = orthoTop    + clipPadY;

    const int renderCount = chartState.chartLoaded
        ? (int)activeNoteIndices.size()
        : (int)notes.size();
    s_noteBatch.clear();
    if (s_noteBatch.capacity() < (size_t)renderCount * 32) {
        s_noteBatch.reserve((size_t)renderCount * 32);
    }

    bool batchInitialized = false;
    bool batchHasTexture = false;
    GLuint batchTexture = 0;
    const NoteTextureRegion* currentUvRegion = nullptr;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const auto flushBatch = [&]() {
        if (s_noteBatch.empty()) return;
        if (batchHasTexture) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, batchTexture);
        } else {
            glDisable(GL_TEXTURE_2D);
        }

        const float* base = s_noteBatch.data();
        const GLsizei stride = 8 * (GLsizei)sizeof(float);
        glVertexPointer(2, GL_FLOAT, stride, base);
        glTexCoordPointer(2, GL_FLOAT, stride, base + 2);
        glColorPointer(4, GL_FLOAT, stride, base + 4);
        glDrawArrays(GL_QUADS, 0, (GLsizei)(s_noteBatch.size() / 8));
        s_noteBatch.clear();
    };

    const auto appendQuad = [&](const float corners[4][2], const float uvs[4][2],
                                float r, float g, float b, float a) {
        for (int corner = 0; corner < 4; ++corner) {
            const float u = currentUvRegion
                ? currentUvRegion->u0 + uvs[corner][0] * currentUvRegion->uScale
                : uvs[corner][0];
            const float v = currentUvRegion
                ? currentUvRegion->v0 + uvs[corner][1] * currentUvRegion->vScale
                : uvs[corner][1];
            s_noteBatch.push_back(corners[corner][0]);
            s_noteBatch.push_back(corners[corner][1]);
            s_noteBatch.push_back(u);
            s_noteBatch.push_back(v);
            s_noteBatch.push_back(r);
            s_noteBatch.push_back(g);
            s_noteBatch.push_back(b);
            s_noteBatch.push_back(a);
        }
    };

    // 音符也按所属判定线的 zOrder 排序，保持同 zOrder 内原有的时间顺序。
    // 这样低层级的线不会盖住高层级的音符，和官方“按 line order 逐线绘制”一致。
    static std::vector<int> noteDrawOrder;
    static std::vector<int> lineRank;
    noteDrawOrder.clear();
    noteDrawOrder.reserve((size_t)renderCount);
    for (int pos = 0; pos < renderCount; ++pos) {
        noteDrawOrder.push_back(chartState.chartLoaded ? activeNoteIndices[pos] : pos);
    }

    const std::vector<int>& lineOrder = getJudgeLineDrawOrder();
    const int lineCount = (int)lineOrder.size();
    lineRank.assign((size_t)lineCount + 1, lineCount);
    for (int r = 0; r < lineCount; ++r) {
        lineRank[(size_t)lineOrder[(size_t)r]] = r;
    }
    std::stable_sort(noteDrawOrder.begin(), noteDrawOrder.end(), [&](int a, int b) {
        int la = notes[a].judgeLineIdx;
        int lb = notes[b].judgeLineIdx;
        if (la < 0 || la >= lineCount) la = lineCount;
        if (lb < 0 || lb >= lineCount) lb = lineCount;
        return lineRank[(size_t)la] < lineRank[(size_t)lb];
    });

    for (int pos = 0; pos < renderCount; ++pos) {
        const int i = noteDrawOrder[(size_t)pos];
        const Note& n = notes[i];
        if (!n.active) continue;
        // PEZ/RPE 的 note Alpha 为负数时视为隐藏，不参与渲染
        if (n.alpha < 0.0f) continue;

        int lineIdx = n.judgeLineIdx;
        if (lineIdx < 0 || lineIdx >= chartState.activeLineCount) continue;

        const JudgeLineRenderState& Is = chartState.lineStates[lineIdx];
        // 判定线 Alpha（不透明度）为负时，该线上的 note 不渲染
        if (Is.alpha < 0.0f) continue;

        float lineCenterX = Is.waveOffsetX;
        float lineCenterY = Is.waveOffsetY;

        const float posX = n.activationPosX;
        const float noteSize = n.activationSize;
        const float yOffset = n.activationYOffset;
        const float skewAngle = n.renderSkewAngle;

        float noteAlpha = n.renderAlpha;
        if (n.visibleTime < n.chartTime) {
            const float fadeEnd = n.chartTime - n.visibleTime;
            if (fadeEnd > 0.0f) {
                float k = (float)chartState.chartCurrentTime / fadeEnd;
                if (k < 0.0f) k = 0.0f;
                else if (k > 1.0f) k = 1.0f;
                noteAlpha *= k;
            }
        }
        // alphaControl 等叠加后若为负，也不渲染
        if (noteAlpha < 0.0f) continue;

        float tintR = n.tintR, tintG = n.tintG, tintB = n.tintB;

        // hold miss：半透明
        if (n.holdMissGhost) {
            noteAlpha *= HOLD_MISS_GHOST_ALPHA;
        }

        // 判定后视觉
        if (n.judgedVisual) {
            // miss
            float fadeK = (n.judgeFadeDuration > 1e-4f)
                ? n.judgeFadeTimer / n.judgeFadeDuration : 1.0f;
            if (fadeK < 0.0f) fadeK = 0.0f;
            else if (fadeK > 1.0f) fadeK = 1.0f;
            noteAlpha *= (1.0f - fadeK);

            // bad
            if (n.judgeResult == JUDGE_BAD) {
                tintR = BAD_NOTE_TINT[0];
                tintG = BAD_NOTE_TINT[1];
                tintB = BAD_NOTE_TINT[2];
            }
        }

        const float side = n.above ? 1.0f : -1.0f;

        float offsetX = rpeToWorldX(posX) * Is.lineDirX;
        float offsetY = rpeToWorldX(posX) * Is.lineDirY;
        float yOffsetWorld = rpeToWorldY(yOffset) * side;

        // ============================================================
        // 屏幕外剔除
        // ============================================================
        {
            const float baseR = halfW * noteSize * 1.6f;

            // Hold 是一段线段，只检查其中一个端点会错误剔除跨入屏幕的长条。
            if (n.type != NOTE_TYPE_HOLD) {
                float cx = lineCenterX + Is.lineNormalX * (n.dist + yOffsetWorld) + offsetX;
                float cy = lineCenterY + Is.lineNormalY * (n.dist + yOffsetWorld) + offsetY;

                const float r = baseR + 0.25f;
                if (cx + r < clipLeft || cx - r > clipRight ||
                    cy + r < clipBottom || cy - r > clipTop) {
                    continue;
                }
            }
        }
        const bool pastHit = chartState.chartLoaded &&
            (float)chartState.chartCurrentTime >= n.chartTime;
        const bool waitingJudgement = pastHit && !n.headJudged;
        const bool judgedVisualNote =
            n.judgedVisual || n.holdMissGhost || n.positionFrozen;
        const bool bypassCover = waitingJudgement || judgedVisualNote;
        // 越线处理始终应用：忽略谱面的 isCover 字段，越线的 note 一律不绘制。
        // 判定中/判定后视觉（bypassCover）仍保留例外，避免判定反馈被误隐藏。
        if (n.type != NOTE_TYPE_HOLD &&
            !bypassCover &&
            side * (n.dist + yOffsetWorld) < 0.0f) {
            continue;
        }

        GLuint texture = getNoteTexture(n.type, n.isMulti);
        bool hasTexture = (texture != 0);
        const NoteTextureRegion* noteUvRegion =
            hasTexture ? getNoteTextureRegion(texture) : nullptr;
        const GLuint effectiveTexture = hasTexture
            ? (noteUvRegion ? s_noteAtlasTexture : texture)
            : 0;
        if (!batchInitialized || batchTexture != effectiveTexture) {
            flushBatch();
            batchTexture = effectiveTexture;
            batchHasTexture = hasTexture;
            batchInitialized = true;
        }
        currentUvRegion = noteUvRegion;

        if (n.type == NOTE_TYPE_HOLD) {
        	
            float headDist, tailDist;
            
            if (!n.holdStarted) {
                headDist = pastHit ? 0.0f : n.dist;

                float tailIntegral =
                    n.holdSpeedIntegralToEnd - getCurrentHoldSpeedIntegral(lineIdx);
                if (tailIntegral < 0.0f) tailIntegral = 0.0f;
                float tailDistFromLine = ppsToWorldSpeedY(n.speed) * tailIntegral;
                if (!n.above) tailDistFromLine = -tailDistFromLine;
                tailDist = tailDistFromLine;
            } else {
                headDist = 0.0f;
                tailDist = n.dist;
            }

            // 越线处理始终应用：忽略谱面的 isCover 字段（hold 同上）。
            if (!bypassCover &&
                side * (0.5f * (headDist + tailDist) + yOffsetWorld) < 0.0f) {
                continue;
            }

            float headCx = lineCenterX + offsetX + Is.lineNormalX * (headDist + yOffsetWorld);
            float headCy = lineCenterY + offsetY + Is.lineNormalY * (headDist + yOffsetWorld);

            float outSign = (tailDist >= headDist) ? 1.0f : -1.0f;
            float outX = Is.lineNormalX * outSign;
            float outY = Is.lineNormalY * outSign;

            float connLength = fabsf(tailDist - headDist);

            // 资源包 atlas：holdAtlas = [尾部像素, 头部像素]
            const bool useMHHold = n.isMulti && doubleHint &&
                                   texHoldMHW > 0 && texHoldMHH > 0;
            const int holdTexW = useMHHold ? texHoldMHW : texHoldW;
            const int holdTexH = useMHHold ? texHoldMHH : texHoldH;
            const int atlasTailPx = useMHHold ? g_resourcePack.holdAtlasMHTail
                                              : g_resourcePack.holdAtlasTail;
            const int atlasHeadPx = useMHHold ? g_resourcePack.holdAtlasMHHead
                                              : g_resourcePack.holdAtlasHead;

            if (connLength > 0.001f && hasTexture && holdTexW > 0 && holdTexH > 0) {
                const float noteHalfWidth = halfW * noteSize;
                const float hw = noteHalfWidth;
                const float headHalfH = noteHalfWidth * (float)atlasHeadPx / (float)holdTexW;
                const float tailHalfH = noteHalfWidth * (float)atlasTailPx / (float)holdTexW;
                const float skewRad = skewAngle * M_PI / 180.0f;

                const float headV = (float)atlasHeadPx / (float)holdTexH;
                const float tailV = (float)(holdTexH - atlasTailPx) / (float)holdTexH;

                const auto useBatchTexture = [&](GLuint tex,
                                                 const NoteTextureRegion* region) {
                    if (!batchInitialized || batchTexture != tex) {
                        flushBatch();
                        batchTexture = tex;
                        batchHasTexture = (tex != 0);
                        batchInitialized = true;
                    }
                    currentUvRegion = region;
                };

                // 从头部锚点起沿 out（头 -> 尾）画 [s0, s1] 段，v 从 v0 渐变到 v1
                const auto appendHoldQuad = [&](float s0, float s1,
                                                float v0, float v1) {
                    const float skew0 = tanf(skewRad) * s0;
                    const float skew1 = tanf(skewRad) * s1;
                    const float corners[4][2] = {
                        {headCx - hw * Is.lineDirX + s0 * outX + skew0 * Is.lineDirX,
                         headCy - hw * Is.lineDirY + s0 * outY + skew0 * Is.lineDirY},
                        {headCx + hw * Is.lineDirX + s0 * outX + skew0 * Is.lineDirX,
                         headCy + hw * Is.lineDirY + s0 * outY + skew0 * Is.lineDirY},
                        {headCx + hw * Is.lineDirX + s1 * outX + skew1 * Is.lineDirX,
                         headCy + hw * Is.lineDirY + s1 * outY + skew1 * Is.lineDirY},
                        {headCx - hw * Is.lineDirX + s1 * outX + skew1 * Is.lineDirX,
                         headCy - hw * Is.lineDirY + s1 * outY + skew1 * Is.lineDirY}
                    };
                    const float uvs[4][2] = {
                        {0.0f, v0}, {1.0f, v0}, {1.0f, v1}, {0.0f, v1}
                    };
                    appendQuad(corners, uvs, tintR, tintG, tintB, noteAlpha);
                };

                // body：[头锚点, 尾锚点]。
                // (长度 / 音符宽度) * (texW / bodyH) 个 tile 从尾端 v=0 起向头部平铺
                const GLuint bodyTex = useMHHold ? s_holdBodyTexMH : s_holdBodyTex;
                const int bodyPxH = holdTexH - atlasTailPx - atlasHeadPx;
                if (g_resourcePack.holdRepeat && bodyTex != 0 && bodyPxH > 0) {
                    const float tiles = connLength / (noteHalfWidth * 2.0f) *
                                        ((float)holdTexW / (float)bodyPxH);
                    useBatchTexture(bodyTex, nullptr);
                    appendHoldQuad(0.0f, connLength, tiles, 0.0f);
                } else {
                    useBatchTexture(effectiveTexture, noteUvRegion);
                    appendHoldQuad(0.0f, connLength, headV, tailV);
                }

                if (!pastHit && (!n.holdStarted || g_resourcePack.holdKeepHead)) {
                    useBatchTexture(effectiveTexture, noteUvRegion);
                    if (g_resourcePack.holdCompact) {
                        appendHoldQuad(-headHalfH, headHalfH, 0.0f, headV);
                    } else {
                        appendHoldQuad(-headHalfH * 2.0f, 0.0f, 0.0f, headV);
                    }
                }

                // 尾帽：始终在尾锚点外侧（compact 围绕尾锚点）
                useBatchTexture(effectiveTexture, noteUvRegion);
                if (g_resourcePack.holdCompact) {
                    appendHoldQuad(connLength - tailHalfH, connLength + tailHalfH,
                                   tailV, 1.0f);
                } else {
                    appendHoldQuad(connLength, connLength + tailHalfH * 2.0f,
                                   tailV, 1.0f);
                }
                
                
                

            } else if (connLength > 0.001f) {
                // 无纹理兜底
                float connCorners[4][2];
                float connLocal[4][2] = {
                    {-halfW * noteSize, 0},
                    { halfW * noteSize, 0},
                    { halfW * noteSize, connLength},
                    {-halfW * noteSize, connLength}
                };
                float skewRad = skewAngle * M_PI / 180.0f;
                float skewOffset = tanf(skewRad) * connLength;
                connLocal[2][0] += skewOffset;
                connLocal[3][0] += skewOffset;
                for (int c = 0; c < 4; ++c) {
                    connCorners[c][0] = headCx + connLocal[c][0] * Is.lineDirX
                                              + connLocal[c][1] * outX;
                    connCorners[c][1] = headCy + connLocal[c][0] * Is.lineDirY
                                              + connLocal[c][1] * outY;
                }
                const float corners[4][2] = {
                    {connCorners[0][0], connCorners[0][1]},
                    {connCorners[1][0], connCorners[1][1]},
                    {connCorners[2][0], connCorners[2][1]},
                    {connCorners[3][0], connCorners[3][1]}
                };
                const float uvs[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
                appendQuad(corners, uvs, tintR, tintG, tintB, noteAlpha);
            }
        } else {
            // 非 hold —— 与原逻辑一致
            float cx = lineCenterX + Is.lineNormalX * (n.dist + yOffsetWorld) + offsetX;
            float cy = lineCenterY + Is.lineNormalY * (n.dist + yOffsetWorld) + offsetY;

            float noteHalfH;
            int texW = 0, texH = 0;
            getNoteTextureSize(n.type, n.isMulti, &texW, &texH);
            if (texW > 0 && texH > 0) {
                float aspectRatio = (float)texH / (float)texW;
                noteHalfH = halfW * aspectRatio;
            } else {
                // 无贴图时的 fallback 高度与宽度同源，保证任意宽高比下比例一致
                noteHalfH = noteHalfHeightWorld();
            }

            float skewRad = skewAngle * M_PI / 180.0f;
            float finalDirX    = Is.lineDirX    + Is.lineNormalX * tanf(skewRad);
            float finalDirY    = Is.lineDirY    + Is.lineNormalY * tanf(skewRad);
            float finalNormalX = Is.lineNormalX;
            float finalNormalY = Is.lineNormalY;

            const float noteHalfWidth = halfW * noteSize;
            const float noteHalfHeight = noteHalfH * noteSize;
            const float localX[4] = {
                -noteHalfWidth, noteHalfWidth, noteHalfWidth, -noteHalfWidth
            };
            const float localY[4] = {
                -noteHalfHeight, -noteHalfHeight, noteHalfHeight, noteHalfHeight
            };
            float corners[4][2];
            for (int corner = 0; corner < 4; ++corner) {
                corners[corner][0] = cx + localX[corner] * finalDirX +
                    localY[corner] * finalNormalX;
                corners[corner][1] = cy + localX[corner] * finalDirY +
                    localY[corner] * finalNormalY;
            }
            // 反面音符
            const float v0 = n.above ? 0.0f : 1.0f;
            const float v1 = n.above ? 1.0f : 0.0f;
            const float uvs[4][2] = {{0.0f, v0}, {1.0f, v0}, {1.0f, v1}, {0.0f, v1}};
            appendQuad(corners, uvs, tintR, tintG, tintB, noteAlpha);
        }
    }

    flushBatch();
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// ============================================================
// 判定线贴图（RPE texturePath）
// ============================================================

struct LineTexture {
    GLuint id = 0;
    int w = 0;
    int h = 0;
};

static std::string s_chartTextureRoot;
static std::map<std::string, LineTexture> s_lineTextures;

void setChartTextureRoot(const char* dir) {
    s_chartTextureRoot = dir ? dir : "";
    for (std::map<std::string, LineTexture>::iterator it = s_lineTextures.begin();
         it != s_lineTextures.end(); ++it) {
        if (it->second.id != 0) glDeleteTextures(1, &it->second.id);
    }
    s_lineTextures.clear();
}

// 加载失败也缓存（id=0），否则每帧都会重复 stat 同一个不存在的路径
static const LineTexture* getLineTexture(const std::string& relativePath) {
    std::string key = s_chartTextureRoot.empty()
        ? relativePath : s_chartTextureRoot + "/" + relativePath;
    std::map<std::string, LineTexture>::iterator it = s_lineTextures.find(key);
    if (it != s_lineTextures.end()) return &it->second;
    LineTexture& tex = s_lineTextures[key];
    tex.id = loadTexture(key.c_str(), &tex.w, &tex.h);
    return &tex;
}

// ============================================================
// 判定线渲染
// ============================================================

void renderJudgeLines() {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 固定世界空间线长（不随窗口大小变化）
    const float LINE_HALF_LENGTH_WORLD =
        (lineLengthPx / (float)REFERENCE_WIDTH) * WORLD_WIDTH * 0.5f;

    const std::vector<int>& lineOrder = getJudgeLineDrawOrder();
    for (int orderPos = 0; orderPos < (int)lineOrder.size(); ++orderPos) {
        const int i = lineOrder[(size_t)orderPos];
        const JudgeLineRenderState& ls = chartState.lineStates[i];
        const JudgeLine& line = chartState.currentChart.judgeLines[i];

        // 文字线和绑定 UI 的判定线不绘制可见线条
        if (line.isTextLine || line.isMarkerTexture || getUIBindingId(line.attachUI) != 0) continue;

        float cx = ls.waveOffsetX;
        float cy = ls.waveOffsetY;

        // 判定线入场/出场：围绕世界坐标中心沿全局 X 轴折叠，
        // 不修改谱面事件提供的局部 scaleX，避免更新事件时动画被复位。
        float lineAnimationScale = judgeLineAnimationScaleX;
        if (lineAnimationScale < 0.0f) lineAnimationScale = 0.0f;
        if (lineAnimationScale > 1.0f) lineAnimationScale = 1.0f;
        glPushMatrix();
        glTranslatef(cx, cy, 0.0f);
        glScalef(lineAnimationScale, 1.0f, 1.0f);
        glTranslatef(-cx, -cy, 0.0f);

        float dx = ls.lineDirX;
        float dy = ls.lineDirY;

        float nx = ls.lineNormalX;
        float ny = ls.lineNormalY;

        float r = ls.colorR / 255.0f;
        float g = ls.colorG / 255.0f;
        float b = ls.colorB / 255.0f;

        glColor4f(r, g, b, ls.alpha);

        // 贴图线
        // 缩放作用在旋转后的局部系上
        if (line.isTextureLine) {
            const LineTexture* tex = getLineTexture(line.texturePath);
            if (tex->id != 0) {
                const float u = (orthoTop - orthoBottom) / 1350.0f;
                const float hw = 0.5f * (float)tex->w * ls.scaleX * u;
                const float hh = 0.5f * (float)tex->h * ls.scaleY * u;

                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, tex->id);
                glBegin(GL_QUADS);
                    glTexCoord2f(0.0f, 0.0f);
                    glVertex2f(cx - hw * dx - hh * nx, cy - hw * dy - hh * ny);
                    glTexCoord2f(1.0f, 0.0f);
                    glVertex2f(cx + hw * dx - hh * nx, cy + hw * dy - hh * ny);
                    glTexCoord2f(1.0f, 1.0f);
                    glVertex2f(cx + hw * dx + hh * nx, cy + hw * dy + hh * ny);
                    glTexCoord2f(0.0f, 1.0f);
                    glVertex2f(cx - hw * dx + hh * nx, cy - hw * dy + hh * ny);
                glEnd();
                glDisable(GL_TEXTURE_2D);
                glPopMatrix();
                continue;
            }
        }

        float adaptiveLineWidth = LINE_WIDTH_PX * ((float)windowHeight / (float)REFERENCE_HEIGHT);
        float halfWidth = pxToWorldY(adaptiveLineWidth) * 0.5f * ls.scaleY;

        float halfLine = LINE_HALF_LENGTH_WORLD * ls.scaleX;

        float x0 = cx - halfLine * dx;
        float y0 = cy - halfLine * dy;
        float x1 = cx + halfLine * dx;
        float y1 = cy + halfLine * dy;

        glBegin(GL_QUADS);
            glVertex2f(x0 - halfWidth * nx, y0 - halfWidth * ny);
            glVertex2f(x1 - halfWidth * nx, y1 - halfWidth * ny);
            glVertex2f(x1 + halfWidth * nx, y1 + halfWidth * ny);
            glVertex2f(x0 + halfWidth * nx, y0 + halfWidth * ny);
        glEnd();
        glPopMatrix();
    }

    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// ============================================================
// 打击特效
// ============================================================

static GLuint s_particleProgram = 0;
static GLuint s_particleVbo = 0;
static GLint s_particleStartLoc = -1;
static GLint s_particleDeltaLoc = -1;
static GLint s_particleSizeLoc = -1;
static GLint s_particleElapsedLoc = -1;
static GLint s_particleColorLoc = -1;
static GLint s_particleLifeLoc = -1;
static GLint s_particleFadeStartLoc = -1;
static GLint s_particleFadeDurationLoc = -1;
static GLint s_particleMaxPointSizeLoc = -1;
static GLint s_particleTexLoc = -1;
static GLint s_particleUseTexLoc = -1;
static GLfloat s_particleMaxPointSize = 64.0f;
static std::vector<float> s_hitSpriteBatch;
static std::vector<float> s_hitParticleBatch;

static const char* PARTICLE_VS =
    "#version 120\n"
    "attribute vec2 aStart;\n"
    "attribute vec2 aDelta;\n"
    "attribute float aSize;\n"
    "attribute float aElapsed;\n"
    "attribute vec3 aColor;\n"
    "uniform float uParticleLife;\n"
    "uniform float uFadeStart;\n"
    "uniform float uFadeDuration;\n"
    "uniform float uMaxPointSize;\n"
    "varying vec3 vColor;\n"
    "varying float vElapsed;\n"
    "void main() {\n"
    "    float t = clamp(aElapsed / uParticleLife, 0.0, 1.0);\n"
    "    float invT = 1.0 - t;\n"
    "    float invT2 = invT * invT;\n"
    "    float eased = 1.0 - invT2 * invT2;\n"
    "    gl_Position = gl_ModelViewProjectionMatrix * vec4(aStart + aDelta * eased, 0.0, 1.0);\n"
    "    float fadeT = clamp((aElapsed - uFadeStart) / uFadeDuration, 0.0, 1.0);\n"
    "    gl_PointSize = min(aSize * (1.0 - 0.3 * fadeT), uMaxPointSize);\n"
    "    vColor = aColor;\n"
    "    vElapsed = aElapsed;\n"
    "}\n";

static const char* PARTICLE_FS =
    "#version 120\n"
    "uniform float uFadeStart;\n"
    "uniform float uFadeDuration;\n"
    "uniform sampler2D uTex;\n"
    "uniform float uUseTex;\n"
    "varying vec3 vColor;\n"
    "varying float vElapsed;\n"
    "void main() {\n"
    "    float fade = 1.0 - clamp((vElapsed - uFadeStart) / uFadeDuration, 0.0, 1.0);\n"
    "    vec3 rgb = vColor;\n"
    "    float alpha = 1.0;\n"
    "    if (uUseTex > 0.5) {\n"
    "        vec4 tex = texture2D(uTex, vec2(gl_PointCoord.x, 1.0 - gl_PointCoord.y));\n"
    "        rgb *= tex.rgb;\n"
    "        alpha = tex.a;\n"
    "    }\n"
    "    gl_FragColor = vec4(rgb, alpha * fade);\n"
    "}\n";

static bool initParticleRenderer() {
    if (s_particleProgram != 0 && s_particleVbo != 0) return true;

    GLuint vs = compileShader(GL_VERTEX_SHADER, PARTICLE_VS, "Particles");
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, PARTICLE_FS, "Particles");
    if (vs == 0 || fs == 0) {
        if (vs != 0) glDeleteShader(vs);
        if (fs != 0) glDeleteShader(fs);
        return false;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        char log[1024];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        std::cerr << "[Particles] Program link failed: " << log << std::endl;
        glDeleteProgram(program);
        return false;
    }

    s_particleProgram = program;
    s_particleStartLoc = glGetAttribLocation(program, "aStart");
    s_particleDeltaLoc = glGetAttribLocation(program, "aDelta");
    s_particleSizeLoc = glGetAttribLocation(program, "aSize");
    s_particleElapsedLoc = glGetAttribLocation(program, "aElapsed");
    s_particleColorLoc = glGetAttribLocation(program, "aColor");
    s_particleLifeLoc = glGetUniformLocation(program, "uParticleLife");
    s_particleFadeStartLoc = glGetUniformLocation(program, "uFadeStart");
    s_particleFadeDurationLoc = glGetUniformLocation(program, "uFadeDuration");
    s_particleMaxPointSizeLoc = glGetUniformLocation(program, "uMaxPointSize");
    s_particleTexLoc = glGetUniformLocation(program, "uTex");
    s_particleUseTexLoc = glGetUniformLocation(program, "uUseTex");

    if (s_particleStartLoc < 0 || s_particleDeltaLoc < 0 ||
        s_particleSizeLoc < 0 ||
        s_particleElapsedLoc < 0 || s_particleColorLoc < 0 ||
        s_particleLifeLoc < 0 ||
        s_particleFadeStartLoc < 0 || s_particleFadeDurationLoc < 0 ||
        s_particleMaxPointSizeLoc < 0 ||
        s_particleTexLoc < 0 || s_particleUseTexLoc < 0) {
        std::cerr << "[Particles] Required shader input was optimized out or unavailable"
                  << std::endl;
        glDeleteProgram(s_particleProgram);
        s_particleProgram = 0;
        return false;
    }

    glGenBuffers(1, &s_particleVbo);
    if (s_particleVbo == 0) {
        std::cerr << "[Particles] Failed to create particle vertex buffer" << std::endl;
        glDeleteProgram(s_particleProgram);
        s_particleProgram = 0;
        return false;
    }

    GLfloat pointSizeRange[2] = {1.0f, 64.0f};
    glGetFloatv(GL_ALIASED_POINT_SIZE_RANGE, pointSizeRange);
    if (pointSizeRange[1] > 0.0f) s_particleMaxPointSize = pointSizeRange[1];
    return true;
}

void initHitEffects(int reserveCount) {
    hitEffects.clear();
    if (reserveCount > 0) hitEffects.reserve((size_t)reserveCount);
    for (int i = 0; i < reserveCount; ++i) {
        HitEffect he = {};
        he.active = false;
        hitEffects.push_back(he);
    }

    resetHitEffectTracking((int)hitEffects.size());
    if (reserveCount > 0) {
        s_hitSpriteBatch.reserve((size_t)reserveCount * 32);
        s_hitParticleBatch.reserve((size_t)reserveCount * PARTICLES_PER_HIT * 9);
    }
    if (!initParticleRenderer()) {
        std::cerr << "[Particles] Shader renderer initialization failed; particle effects are disabled"
                  << std::endl;
    }
}

void cleanupHitEffects() {
    if (s_particleVbo != 0) {
        glDeleteBuffers(1, &s_particleVbo);
        s_particleVbo = 0;
    }
    if (s_particleProgram != 0) {
        glDeleteProgram(s_particleProgram);
        s_particleProgram = 0;
    }
    s_hitSpriteBatch.clear();
    s_hitParticleBatch.clear();
    activeHitEffectIndices.clear();
}

// 清除残留打击特效
void clearHitEffects() {
    resetHitEffectTracking((int)hitEffects.size());
    for (HitEffect& effect : hitEffects) {
        effect.active = false;
        effect.particlesActive = false;
    }
}

// ============================================================
// 打击特效批量渲染。
// ============================================================

void renderHitEffects() {
    if (hitEffects.empty()) return;

    const float currentTime =
        (float)(chartState.chartCurrentTime + accumulator);
    const float halfSize = (FX_SIZE_PX / (float)REFERENCE_WIDTH) *
                           (orthoRight - orthoLeft) * 0.5f;

    s_hitSpriteBatch.clear();
    s_hitParticleBatch.clear();
    if (activeHitEffectIndices.empty()) return;

    const bool hasSpriteTex = (hitFxTexture != 0);

    const int fxCols = (g_resourcePack.hitFxCols > 0) ? g_resourcePack.hitFxCols : 1;
    const int fxRows = (g_resourcePack.hitFxRows > 0) ? g_resourcePack.hitFxRows : 1;
    int fxFrames = resourcePackFxFrames();
    if (fxFrames <= 0) fxFrames = 1;
    const float fxDuration = (g_resourcePack.hitFxDuration > 0.0001f)
                                 ? g_resourcePack.hitFxDuration : 0.0001f;
    const float invCols = 1.0f / (float)fxCols;
    const float invRows = 1.0f / (float)fxRows;
    const float particleSizeScale =
        (float)windowHeight / (orthoTop - orthoBottom);
    size_t spriteQuadCount = 0;
    size_t particleCount = 0;
    for (int index : activeHitEffectIndices) {
        const HitEffect& effect = hitEffects[index];
        const float fxElapsed = currentTime - effect.startTime;
        if (hasSpriteTex && fxElapsed >= 0.0f && fxElapsed < fxDuration) {
            ++spriteQuadCount;
        }
        if (effect.particlesActive && fxElapsed >= 0.0f && fxElapsed < fxDuration) {
            particleCount += PARTICLES_PER_HIT;
        }
    }
    s_hitSpriteBatch.resize(spriteQuadCount * 32);
    s_hitParticleBatch.resize(particleCount * 9);
    float* spriteVertex = s_hitSpriteBatch.data();
    float* particleVertex = s_hitParticleBatch.data();

    // 以 (cx,cy) 为中心、按 (cosA,sinA) 旋转的四边形；rot=0 时退化为轴对齐
    const auto appendSpriteQuad = [&](float cx, float cy, float half,
                                      float cosA, float sinA,
                                      float uL, float uR, float vB, float vT,
                                      float r, float g, float b) {
        const float local[4][2] = {
            {-half, -half}, {half, -half}, {half, half}, {-half, half}
        };
        const float uv[4][2] = {
            {uL, vB}, {uR, vB}, {uR, vT}, {uL, vT}
        };
        for (int k = 0; k < 4; ++k) {
            const float lx = local[k][0];
            const float ly = local[k][1];
            *spriteVertex++ = cx + lx * cosA - ly * sinA;
            *spriteVertex++ = cy + lx * sinA + ly * cosA;
            *spriteVertex++ = uv[k][0];
            *spriteVertex++ = uv[k][1];
            *spriteVertex++ = r;
            *spriteVertex++ = g;
            *spriteVertex++ = b;
            *spriteVertex++ = 1.0f;
        }
    };

    for (int i : activeHitEffectIndices) {
        const HitEffect& he = hitEffects[i];

        const float fxR = he.colorR;
        const float fxG = he.colorG;
        const float fxB = he.colorB;
        const float fxElapsed = currentTime - he.startTime;

        if (hasSpriteTex && fxElapsed >= 0.0f && fxElapsed < fxDuration) {
            int frame = (int)((fxElapsed / fxDuration) * fxFrames);
            if (frame >= fxFrames) frame = fxFrames - 1;
            if (frame < 0) frame = 0;
            const int col = frame % fxCols;
            const int row = frame / fxCols;

            const float uL = col       * invCols;
            const float uR = (col + 1) * invCols;
            const float vT = 1.0f - row       * invRows;
            const float vB = 1.0f - (row + 1) * invRows;

            const float drawHalf = halfSize * g_resourcePack.hitFxScale;
            // 谱面角度在世界系里是顺时针（line 方向向量取 -angle），这里同步取反
            const float rot = g_resourcePack.hitFxRotate ? -he.rotation : 0.0f;
            appendSpriteQuad(he.x, he.y, drawHalf, cosf(rot), sinf(rot),
                             uL, uR, vB, vT, fxR, fxG, fxB);
        }

        if (he.particlesActive && fxElapsed >= 0.0f && fxElapsed < fxDuration) {
            for (int j = 0; j < PARTICLES_PER_HIT; ++j) {
                const Particle& p = he.particles[j];
                *particleVertex++ = p.startX;
                *particleVertex++ = p.startY;
                *particleVertex++ = p.deltaX;
                *particleVertex++ = p.deltaY;
                *particleVertex++ = p.baseSize * particleSizeScale;
                *particleVertex++ = fxElapsed;
                *particleVertex++ = fxR;
                *particleVertex++ = fxG;
                *particleVertex++ = fxB;
            }
        }
    }

    if (s_hitSpriteBatch.empty() && s_hitParticleBatch.empty()) return;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (!s_hitSpriteBatch.empty() && hasSpriteTex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, hitFxTexture);

        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        const float* base = s_hitSpriteBatch.data();
        const GLsizei stride = 8 * sizeof(float);
        glVertexPointer  (2, GL_FLOAT, stride, base);
        glTexCoordPointer(2, GL_FLOAT, stride, base + 2);
        glColorPointer   (4, GL_FLOAT, stride, base + 4);

        glDrawArrays(GL_QUADS, 0, (GLsizei)(s_hitSpriteBatch.size() / 8));

        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisable(GL_TEXTURE_2D);
    }

    // ---------- 4) 每个粒子仅上传一个实例数据并作为 GPU 点精灵绘制 ----------
    if (!s_hitParticleBatch.empty() && s_particleProgram != 0 && s_particleVbo != 0) {
        const GLuint attribs[5] = {
            (GLuint)s_particleStartLoc, (GLuint)s_particleDeltaLoc,
            (GLuint)s_particleSizeLoc, (GLuint)s_particleElapsedLoc,
            (GLuint)s_particleColorLoc
        };

        glUseProgram(s_particleProgram);
        glBindBuffer(GL_ARRAY_BUFFER, s_particleVbo);
        glBufferData(GL_ARRAY_BUFFER,
                     (GLsizeiptr)(s_hitParticleBatch.size() * sizeof(float)),
                     s_hitParticleBatch.data(), GL_STREAM_DRAW);

        const GLsizei stride = 9 * (GLsizei)sizeof(float);
        for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(attribs[i]);
        glVertexAttribPointer((GLuint)s_particleStartLoc, 2, GL_FLOAT, GL_FALSE, stride, (const void*)0);
        glVertexAttribPointer((GLuint)s_particleDeltaLoc, 2, GL_FLOAT, GL_FALSE, stride,
                              (const void*)(2 * sizeof(float)));
        glVertexAttribPointer((GLuint)s_particleSizeLoc, 1, GL_FLOAT, GL_FALSE, stride,
                              (const void*)(4 * sizeof(float)));
        glVertexAttribPointer((GLuint)s_particleElapsedLoc, 1, GL_FLOAT, GL_FALSE, stride,
                              (const void*)(5 * sizeof(float)));
        glVertexAttribPointer((GLuint)s_particleColorLoc, 3, GL_FLOAT, GL_FALSE, stride,
                              (const void*)(6 * sizeof(float)));

        glUniform1f(s_particleLifeLoc, fxDuration);
        glUniform1f(s_particleFadeStartLoc, fxDuration * 0.6f);
        glUniform1f(s_particleFadeDurationLoc, fxDuration * 0.4f);
        glUniform1f(s_particleMaxPointSizeLoc, s_particleMaxPointSize);
        // 有 particle.png 时按点精灵采样并染色；没有就保持纯色方块
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_particleTexture);
        glUniform1i(s_particleTexLoc, 0);
        glUniform1f(s_particleUseTexLoc, s_particleTexture != 0 ? 1.0f : 0.0f);
        if (s_particleTexture != 0) glEnable(GL_TEXTURE_2D);

        glEnable(GL_VERTEX_PROGRAM_POINT_SIZE);
        glEnable(GL_POINT_SPRITE);
        glDrawArrays(GL_POINTS, 0, (GLsizei)(s_hitParticleBatch.size() / 9));

        for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(attribs[i]);
        glDisable(GL_VERTEX_PROGRAM_POINT_SIZE);
        glDisable(GL_POINT_SPRITE);
        if (s_particleTexture != 0) glDisable(GL_TEXTURE_2D);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glUseProgram(0);
    }

    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// ============================================================
// Text Events 渲染
// ============================================================

void renderTextEvents() {
    const std::vector<int>& lineOrder = getJudgeLineDrawOrder();
    for (int orderPos = 0; orderPos < (int)lineOrder.size(); ++orderPos) {
        const int i = lineOrder[(size_t)orderPos];
        const JudgeLineRenderState& ls = chartState.lineStates[i];
        // 只有文字线画文字
        if (!chartState.currentChart.judgeLines[i].isTextLine) continue;
        if (ls.currentText.empty()) continue;

        glMatrixMode(GL_PROJECTION);
        glPushMatrix();
        glLoadIdentity();
        glOrtho(0, playfieldViewportW, 0, windowHeight, -1, 1);

        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
        glLoadIdentity();

        float screenX = (ls.waveOffsetX - orthoLeft) / (orthoRight - orthoLeft) * (float)playfieldViewportW;
        float screenY = (ls.waveOffsetY - orthoBottom) / (orthoTop - orthoBottom) * windowHeight;

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(ls.colorR / 255.0f, ls.colorG / 255.0f, ls.colorB / 255.0f,
                  ls.textAlpha * ls.alpha);

        // 在线的局部系里画：非均匀缩放必须沿线的方向/法向，斜线上的文字也随之旋转。
        // 这个正交块是各向同性的（px/世界单位在 xy 上相同），所以像素系里的旋转等价。
        glTranslatef(screenX, screenY, 0.0f);
        glRotatef(-ls.rotate, 0.0f, 0.0f, 1.0f);

        float fontSize = UI_FONT_SIZE_PX * uiScale;
        float textW = getUTF8TextWidth(ls.currentText.c_str(), fontSize, ls.scaleX);

        // 局部原点就是判定线位置：screenY 语义（文字竖直中心）等价于 y = 0
        renderUTF8Text(ls.currentText.c_str(), -textW * 0.5f, 0.0f, fontSize,
                       ls.scaleX, ls.scaleY);

        glDisable(GL_BLEND);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

        glMatrixMode(GL_MODELVIEW);
        glPopMatrix();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
    }
}

// ============================================================
// extra.json 全屏特效
// ============================================================

static bool   s_fxDisabled  = false;   // 基础设施坏 → 粘住，整帧回到今天的路径
static bool   s_fxRedirect  = false;   // 本帧是否走了特效目标
static int    s_fxW = 0, s_fxH = 0;
static GLuint s_fxMsFbo = 0, s_fxMsRb = 0, s_fxMsTex = 0;   // 阶段 1：多重采样（或降级单采样）


struct FxPair { GLuint fbo[2]; GLuint tex[2]; int w, h, cur; };
static FxPair s_win, s_crop;

struct FxDefaultU { std::string name; int kind; float v[4]; };
struct FxProgram {
    unsigned long long key;
    GLuint prog;                                    // 0 = 编译失败，粘在缓存里不再重试
    GLint texLoc, timeLoc, sizeLoc, uvScaleLoc;
    std::vector<FxDefaultU> defaults;
    std::vector<std::pair<std::string, GLint> > locs;   // location 查询缓存
};
static std::vector<FxProgram> s_fxProgs;

// ---- 预设表：取自 prpr/src/core/shaders/*.glsl，靠 normalizeGlsl 转成桌面 120 ----

static const char* FX_PRESET_CHROMATIC =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/chromatic-abberation/\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float sampleCount; // %3% int 1..64\n"
    "uniform float power; // %0.01%\n"
    "\n"
    "vec3 chromatic_slice(float t) {\n"
    "  vec3 res = vec3(1.0 - t, 1.0 - abs(t - 1.0), t - 1.0);\n"
    "  return max(res, 0.0);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec3 sum = vec3(0.0);\n"
    "  vec3 c = vec3(0.0);\n"
    "  vec2 offset = (uv - vec2(0.5)) * vec2(1, -1);\n"
    "  int sample_count = int(sampleCount);\n"
    "  for (int i = 0; i < 64; ++i) {\n"
    "    if (i >= sample_count) break;\n"
    "    float t = 2.0 * float(i) / float(sample_count - 1); // range 0.0->2.0\n"
    "    vec3 slice = vec3(1.0 - t, 1.0 - abs(t - 1.0), t - 1.0);\n"
    "    slice = max(slice, 0.0);\n"
    "    sum += slice;\n"
    "    vec2 slice_offset = (t - 1.0) * power * offset;\n"
    "    c += slice * texture2D(screenTexture, uv + slice_offset).rgb;\n"
    "  }\n"
    "  gl_FragColor.rgb = c / sum;\n"
    "}\n";

static const char* FX_PRESET_CIRCLE_BLUR =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/artsy-circle-blur-type-thingy/\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float size; // %10.0%\n"
    "\n"
    "void main() {\n"
    "  vec4 c = texture2D(screenTexture, uv);\n"
    "  float len = dot(c, c);\n"
    "  vec2 pixel_size = 1.0 / screenSize;\n"
    "  for (float x = -size; x < size; x++) {\n"
    "    for (float y = -size; y < size; ++y) {\n"
    "      if (x * x + y * y > size * size) continue;\n"
    "      vec4 new_c = texture2D(screenTexture, uv + pixel_size * vec2(x, y));\n"
    "      float new_len = dot(new_c, new_c);\n"
    "      if (new_len > len) {\n"
    "        len = new_len;\n"
    "        c = new_c;\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "  gl_FragColor = c;\n"
    "}\n";

static const char* FX_PRESET_FISHEYE =
    "#version 100\n"
    "// Adapted from https://www.shadertoy.com/view/4s2GRR\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float power; // %-0.1%\n"
    "\n"
    "void main() {\n"
    "  vec2 p = vec2(uv.x, uv.y * screenSize.y / screenSize.x);\n"
    "  float aspect = screenSize.x / screenSize.y;\n"
    "  vec2 m = vec2(0.5, 0.5 / aspect);\n"
    "  vec2 d = p - m;\n"
    "  float r = sqrt(dot(d, d));\n"
    "\n"
    "  float new_power = (2.0 * 3.141592 / (2.0 * sqrt(dot(m, m)))) * power;\n"
    "\n"
    "  float bind = new_power > 0.0? sqrt(dot(m, m)): (aspect < 1.0? m.x: m.y);\n"
    "\n"
    "  vec2 nuv;\n"
    "  if (new_power > 0.0)\n"
    "    nuv = m + normalize(d) * tan(r * new_power) * bind / tan(bind * new_power);\n"
    "  else\n"
    "    nuv = m + normalize(d) * atan(r * -new_power * 10.0) * bind / atan(-new_power * bind * 10.0);\n"
    "\n"
    "  gl_FragColor = texture2D(screenTexture, vec2(nuv.x, nuv.y * aspect));\n"
    "}\n";

static const char* FX_PRESET_GLITCH =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/glitch-effect-shader/\n"
    "precision highp float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform sampler2D screenTexture;\n"
    "uniform float time;\n"
    "\n"
    "uniform float power; // %0.03%\n"
    "uniform float rate; // %0.6% 0..1\n"
    "uniform float speed; // %5.0%\n"
    "uniform float blockCount; // %30.5%\n"
    "uniform float colorRate; // %0.01% 0..1\n"
    "\n"
    "float my_trunc(float x) {\n"
    "  return x < 0.0? -floor(-x): floor(x);\n"
    "}\n"
    "\n"
    "float random(float seed) {\n"
    "  return fract(543.2543 * sin(dot(vec2(seed, seed), vec2(3525.46, -54.3415))));\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  float enable_shift = float(random(my_trunc(time * speed)) < rate);\n"
    "\n"
    "  vec2 fixed_uv = uv;\n"
    "  fixed_uv.x += (random((my_trunc(uv.y * blockCount) / blockCount) + time) - 0.5) * power * enable_shift;\n"
    "\n"
    "  vec4 pixel_color = texture2D(screenTexture, fixed_uv);\n"
    "  pixel_color.r = mix(\n"
    "    pixel_color.r,\n"
    "    texture2D(screenTexture, fixed_uv + vec2(colorRate, 0.0)).r,\n"
    "    enable_shift\n"
    "  );\n"
    "  pixel_color.b = mix(\n"
    "    pixel_color.b,\n"
    "    texture2D(screenTexture, fixed_uv + vec2(-colorRate, 0.0)).b,\n"
    "    enable_shift\n"
    "  );\n"
    "  gl_FragColor = pixel_color;\n"
    "}\n";

static const char* FX_PRESET_GRAYSCALE =
    "# version 100\n"
    "// Adapted from https://www.shadertoy.com/view/lsdXDH\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float factor; // %1.0% 0..1\n"
    "\n"
    "void main() {\n"
    "  vec3 color = texture2D(screenTexture, uv).xyz;\n"
    "  vec3 lum = vec3(0.299, 0.587, 0.114);\n"
    "  vec3 gray = vec3(dot(lum, color));\n"
    "  gl_FragColor = vec4(mix(color, gray, factor), 1.0);\n"
    "}\n";

static const char* FX_PRESET_NOISE =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/screen-noise-effect-shader/\n"
    "precision highp float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float seed; // %81.0%\n"
    "uniform float power; // %0.03% 0..1\n"
    "\n"
    "vec2 random(vec2 pos) {\n"
    "  return fract(sin(vec2(dot(pos, vec2(12.9898,78.233)), dot(pos, vec2(-148.998,-65.233)))) * 43758.5453);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec2 new_uv = uv + (random(uv + vec2(seed, 0.0)) - vec2(0.5, 0.5)) * power;\n"
    "  gl_FragColor = texture2D(screenTexture, new_uv);\n"
    "}\n";

static const char* FX_PRESET_PIXEL =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/pixelate-2/\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float size; // %10.0%\n"
    "\n"
    "void main() {\n"
    "  vec2 factor = screenSize / size;\n"
    "  float x = floor(uv.x * factor.x + 0.5) / factor.x;\n"
    "  float y = floor(uv.y * factor.y + 0.5) / factor.y;\n"
    "  gl_FragColor = texture2D(screenTexture, vec2(x, y));\n"
    "}\n";

static const char* FX_PRESET_RADIAL_BLUR =
    "#version 100\n"
    "// Adapted from https://godotshaders.com/shader/radical-blur-shader/\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float centerX; // %0.5% 0..1\n"
    "uniform float centerY; // %0.5% 0..1\n"
    "uniform float power; // %0.01% 0..1\n"
    "uniform float sampleCount; // %6% int 1..64\n"
    "\n"
    "void main() {\n"
    "  vec2 direction = uv - vec2(centerX, centerY);\n"
    "  vec3 c = vec3(0.0);\n"
    "  float f = 1.0 / sampleCount;\n"
    "  vec2 screen_uv = uv / 2.0 + vec2(0.5, 0.5);\n"
    "  for (float i = 0.0; i < 64.0; ++i) {\n"
    "    if (i >= sampleCount) break;\n"
    "    c += texture2D(screenTexture, uv - power * direction * i).rgb * f;\n"
    "  }\n"
    "  gl_FragColor.rgb = c;\n"
    "}\n";

static const char* FX_PRESET_SHOCKWAVE =
    "#version 100\n"
    "// Adapted from https://www.shadertoy.com/view/llj3Dz\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform float progress; // %0.2% 0..1\n"
    "uniform float centerX; // %0.5% 0..1\n"
    "uniform float centerY; // %0.5% 0..1\n"
    "uniform float width; // %0.1%\n"
    "uniform float distortion; // %0.8%\n"
    "uniform float expand; // %10.0%\n"
    "\n"
    "void main() {\n"
    "  float aspect = screenSize.y / screenSize.x;\n"
    "\n"
    "  vec2 center = vec2(centerX, centerY);\n"
    "  center.y = (center.y - 0.5) * aspect + 0.5;\n"
    "\n"
    "  vec2 tex_coord = uv;\n"
    "    tex_coord.y = (tex_coord.y - 0.5) * aspect + 0.5;\n"
    "  float dist = distance(tex_coord, center);\n"
    "\n"
    "  if (progress - width <= dist && dist <= progress + width) {\n"
    "    float diff = dist - progress;\n"
    "    float scale_diff = 1.0 - pow(abs(diff * expand), distortion);\n"
    "    float dt = diff * scale_diff;\n"
    "\n"
    "    vec2 dir = normalize(tex_coord - center);\n"
    "\n"
    "    tex_coord += ((dir * dt) / (progress * dist * 40.0));\n"
    "    gl_FragColor = texture2D(screenTexture, vec2(tex_coord.x, (tex_coord.y - 0.5) / aspect + 0.5));\n"
    "\n"
    "    gl_FragColor += (gl_FragColor * scale_diff) / (progress * dist * 40.0);\n"
    "  } else {\n"
    "    gl_FragColor = texture2D(screenTexture, vec2(tex_coord.x, (tex_coord.y - 0.5) / aspect + 0.5));\n"
    "  }\n"
    "}\n";

static const char* FX_PRESET_VIGNETTE =
    "#version 100\n"
    "// Adapted from https://www.shadertoy.com/view/lsKSWR\n"
    "precision mediump float;\n"
    "\n"
    "varying lowp vec2 uv;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D screenTexture;\n"
    "\n"
    "uniform vec4 color; // %0.0, 0.0, 0.0, 1.0%\n"
    "uniform float extend; // %0.25% 0..1\n"
    "uniform float radius; // %15.0%\n"
    "\n"
    "void main() {\n"
    "  vec2 new_uv = uv * (1.0 - uv.yx);\n"
    "  float vig = new_uv.x * new_uv.y * radius;\n"
    "  vig = pow(vig, extend);\n"
    "  gl_FragColor = mix(color, texture2D(screenTexture, uv), vig);\n"
    "}\n";

struct FxPreset { const char* name; const char* src; };
static const FxPreset FX_PRESETS[] = {
    { "chromatic",  FX_PRESET_CHROMATIC  },
    { "circleBlur", FX_PRESET_CIRCLE_BLUR },
    { "fisheye",    FX_PRESET_FISHEYE    },
    { "glitch",     FX_PRESET_GLITCH     },
    { "grayscale",  FX_PRESET_GRAYSCALE  },
    { "noise",      FX_PRESET_NOISE      },
    { "pixel",      FX_PRESET_PIXEL      },
    { "radialBlur", FX_PRESET_RADIAL_BLUR },
    { "shockwave",  FX_PRESET_SHOCKWAVE  },
    { "vignette",   FX_PRESET_VIGNETTE   },
};
static const int FX_PRESET_COUNT = (int)(sizeof(FX_PRESETS) / sizeof(FX_PRESETS[0]));

// 引擎顶点着色器：uv = (texcoord - 0.5) * UVScale + 0.5
static const char* FX_VS =
    "#version 120\n"
    "varying vec2 uv;\n"
    "uniform vec2 UVScale;\n"
    "void main() {\n"
    "    gl_Position = gl_Vertex;\n"
    "    uv = (gl_MultiTexCoord0.xy - vec2(0.5)) * UVScale + vec2(0.5);\n"
    "}\n";

static bool fxIsIdChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

// 词级删掉 lowp / mediump / highp（桌面 120 没有精度限定词）
static void fxStripWord(std::string& s, const char* w) {
    const size_t n = strlen(w);
    size_t pos = 0;
    while ((pos = s.find(w, pos)) != std::string::npos) {
        const bool lb = (pos == 0) || !fxIsIdChar(s[pos - 1]);
        const bool rb = (pos + n >= s.size()) || !fxIsIdChar(s[pos + n]);
        if (lb && rb) s.erase(pos, n);
        pos += n;
    }
}

// ES 1.00 → 桌面 120：删版本行（含 `# version 100`）、删 precision 整句、删精度限定词
static std::string normalizeGlsl(const std::string& src) {
    std::string out = "#version 120\n";
    size_t i = 0;
    while (i < src.size()) {
        size_t j = src.find('\n', i);
        if (j == std::string::npos) j = src.size();
        std::string line = src.substr(i, j - i);
        i = (j < src.size()) ? j + 1 : j;
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);

        const size_t k = line.find_first_not_of(" \t");
        if (k != std::string::npos) {
            if (line[k] == '#') {
                const size_t m = line.find_first_not_of(" \t", k + 1);
                if (m != std::string::npos && line.compare(m, 7, "version") == 0) continue;
            }
            if (line.compare(k, 9, "precision") == 0 &&
                (k + 9 >= line.size() || line[k + 9] == ' ' || line[k + 9] == '\t')) {
                continue;
            }
        }
        fxStripWord(line, "lowp");
        fxStripWord(line, "mediump");
        fxStripWord(line, "highp");
        out += line;
        out += '\n';
    }
    return out;
}

static unsigned long long fxHash(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < s.size(); ++i) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return h;
}

// 不用正则：在正文里逐处找 uniform 声明，取 // %…% 之间的默认值（同 DEF_REGEX）
static void scanUniformDefaults(const std::string& src, std::vector<FxDefaultU>& out) {
    size_t p = 0;
    while ((p = src.find("uniform", p)) != std::string::npos) {
        const bool lb = (p == 0) || !fxIsIdChar(src[p - 1]);
        if (!lb) { p += 7; continue; }
        size_t q = p + 7;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        size_t t0 = q;
        while (q < src.size() && fxIsIdChar(src[q])) ++q;
        const std::string type = src.substr(t0, q - t0);
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        size_t n0 = q;
        while (q < src.size() && fxIsIdChar(src[q])) ++q;
        const std::string name = src.substr(n0, q - n0);
        p = q;
        if (name.empty()) continue;

        int kind = 0;
        if      (type == "float") kind = 1;
        else if (type == "vec2")  kind = 2;
        else if (type == "vec4")  kind = 4;
        else continue;

        while (q < src.size() && (src[q] == ' ' || src[q] == '\t' || src[q] == '\n' || src[q] == '\r')) ++q;
        if (q >= src.size() || src[q] != ';') continue;
        ++q;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        if (q + 1 >= src.size() || src[q] != '/' || src[q + 1] != '/') continue;
        q += 2;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) ++q;
        if (q >= src.size() || src[q] != '%') continue;
        const size_t v0 = ++q;
        const size_t v1 = src.find('%', v0);
        if (v1 == std::string::npos) continue;
        p = v1 + 1;

        const std::string text = src.substr(v0, v1 - v0);
        FxDefaultU d;
        d.name = name;
        d.kind = kind;
        d.v[0] = d.v[1] = d.v[2] = d.v[3] = 0.0f;
        size_t s = 0, cnt = 0;
        while (s < text.size() && cnt < 4) {
            size_t c = text.find(',', s);
            if (c == std::string::npos) c = text.size();
            std::string item = text.substr(s, c - s);
            size_t a = item.find_first_not_of(" \t");
            if (a != std::string::npos) {
                item = item.substr(a);
                item.erase(item.find_last_not_of(" \t") + 1);
                d.v[cnt++] = (float)strtod(item.c_str(), NULL);
            }
            s = c + 1;
        }
        if (cnt >= (size_t)kind) out.push_back(d);   // 数量不足就退回默认 0，不整条特效作废
    }
}

static FxProgram* acquireFxProgram(const ChartEffect& eff) {
    std::string src;
    if (eff.fileSource.empty()) {
        const std::string& nm = eff.shader;
        for (int i = 0; i < FX_PRESET_COUNT; ++i) {
            if (nm == FX_PRESETS[i].name) { src = FX_PRESETS[i].src; break; }
        }
        if (src.empty()) {
            return 0;
        }
    } else {
        src = eff.fileSource;
    }

    const std::string norm = normalizeGlsl(src);
    const unsigned long long key = fxHash(norm);
    for (size_t i = 0; i < s_fxProgs.size(); ++i)
        if (s_fxProgs[i].key == key) return s_fxProgs[i].prog ? &s_fxProgs[i] : 0;

    FxProgram fx;
    fx.key = key;
    fx.prog = linkShaderPair(FX_VS, norm.c_str(), "ExtraFx");
    fx.texLoc = fx.timeLoc = fx.sizeLoc = fx.uvScaleLoc = -1;
    if (fx.prog == 0) {
        s_fxProgs.push_back(fx);   // 失败也占位，避免每帧重复编译
        return 0;
    }
    fx.texLoc     = glGetUniformLocation(fx.prog, "screenTexture");
    fx.timeLoc    = glGetUniformLocation(fx.prog, "time");
    fx.sizeLoc    = glGetUniformLocation(fx.prog, "screenSize");
    fx.uvScaleLoc = glGetUniformLocation(fx.prog, "UVScale");
    scanUniformDefaults(norm, fx.defaults);
    s_fxProgs.push_back(fx);
    return &s_fxProgs.back();
}

static GLint fxLoc(FxProgram& fx, const char* name) {
    for (size_t i = 0; i < fx.locs.size(); ++i)
        if (fx.locs[i].first == name) return fx.locs[i].second;
    GLint l = glGetUniformLocation(fx.prog, name);
    fx.locs.push_back(std::make_pair(std::string(name), l));
    return l;
}

static void freePair(FxPair& p) {
    for (int i = 0; i < 2; ++i) {
        deleteFbo(p.fbo[i], p.tex[i]);
        p.fbo[i] = 0;
        p.tex[i] = 0;
    }
    p.w = p.h = p.cur = 0;
}

static void freeFxTargets() {
    if (s_fxMsRb != 0) { glDeleteRenderbuffers(1, &s_fxMsRb); s_fxMsRb = 0; }
    if (s_fxMsTex != 0) deleteFbo(s_fxMsFbo, s_fxMsTex);
    else if (s_fxMsFbo != 0) { glDeleteFramebuffers(1, &s_fxMsFbo); s_fxMsFbo = 0; }
    freePair(s_win);
    freePair(s_crop);
    s_fxW = s_fxH = 0;
}

static void fxDisable(const char* why) {
    s_fxDisabled = true;
    s_fxRedirect = false;
    freeFxTargets();
    // 半途降级时，本帧剩下的内容回落到后缓冲，别画在已释放的 FBO 上
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, windowWidth, windowHeight);
    char msg[256];
    snprintf(msg, sizeof(msg), "disabled: %s win=%dx%d\n", why, windowWidth, windowHeight);
    std::cerr << "[ExtraFx] " << msg;
}

// 乒乓一律 LINEAR
static bool makePair(FxPair& p, int w, int h) {
    if (p.fbo[0] != 0 && p.fbo[1] != 0 && p.w == w && p.h == h) return true;
    freePair(p);
    if (!createPlainFbo(p.fbo[0], p.tex[0], w, h, false) ||
        !createPlainFbo(p.fbo[1], p.tex[1], w, h, false)) {
        freePair(p);
        return false;
    }
    p.w = w;
    p.h = h;
    p.cur = 0;
    return true;
}

// 非 global 特效的演奏区裁剪目标；窗口尺寸或演奏区宽高比变了都要重建
static bool ensureCropTargets(int pw, int ph) {
    if (pw <= 0 || ph <= 0) return false;
    if (makePair(s_crop, pw, ph)) return true;
    fxDisable("crop fbo incomplete");
    return false;
}

// 阶段 1 落进多重采样目标（驱动给不出样本就退回单采样），特效乒乓是单采样
static bool ensureEffectTargets(int w, int h) {
    if (s_fxMsFbo != 0 && s_fxW == w && s_fxH == h) return true;
    // 没有 FBO/blit 入口点时函数指针为 NULL，直接调用是崩而不是报错
    if (!phiGLHasMipmap()) { fxDisable("no FBO/blit entry points"); return false; }

    freeFxTargets();
    s_fxW = w;
    s_fxH = h;

    GLint maxSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    int ns = MSAA_SAMPLES;
    if (ns > (int)maxSamples) ns = (int)maxSamples;

    if (ns >= 2) {
        glGenFramebuffers(1, &s_fxMsFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, s_fxMsFbo);
        glGenRenderbuffers(1, &s_fxMsRb);
        glBindRenderbuffer(GL_RENDERBUFFER, s_fxMsRb);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, (GLsizei)ns, GL_RGBA8, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, s_fxMsRb);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            fxDisable("multisample fbo incomplete");
            return false;
        }
    } else {
        if (!createPlainFbo(s_fxMsFbo, s_fxMsTex, w, h, true)) {
            fxDisable("fallback stage1 fbo incomplete");
            return false;
        }
    }
    if (!makePair(s_win, w, h)) {
        fxDisable("ping-pong fbo incomplete");
        return false;
    }
    freePair(s_crop);   // 演奏区尺寸跟着窗口走，下次用到再建
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

// 原样搬一块矩形（两边同尺寸，NEAREST 精确无插值），结束后绘制目标就是 dst。
// 裁剪进演奏区目标、结果贴回窗口、搬运两侧黑条都走这里。
static void fxBlit(GLuint src, GLuint dst,
                   int sx0, int sy0, int sx1, int sy1,
                   int dx0, int dy0, int dx1, int dy1) {
    if (sx1 <= sx0 || sy1 <= sy0 || dx1 <= dx0 || dy1 <= dy0) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst);
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, dst);
}

static bool fxInWindow(const ChartEffect& eff, double t) {
    return t >= eff.startSec && t < eff.endSec;
}

// 一趟 pass：把 pair 当前画面当 screenTexture，画进另一张并翻指针。
// 覆盖整张目标、screenSize 也是目标自身尺寸，所以着色器里 1.0/screenSize
// 恰好等于一个屏幕像素，迭代取样不会被插值成阶梯（乒乓是 LINEAR）。
static void runEffectPass(const ChartEffect& eff, FxProgram& fx, FxPair& pair, double tSec) {
    const int w = pair.w, h = pair.h;
    const GLuint inTex  = pair.tex[pair.cur];
    const GLuint outFbo = pair.fbo[1 - pair.cur];
    if (w <= 0 || h <= 0 || outFbo == 0) return;

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT
                 | GL_TEXTURE_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT | GL_CURRENT_BIT
                 | GL_MULTISAMPLE_BIT);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_POLYGON_SMOOTH);
    glDisable(GL_MULTISAMPLE);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glBindFramebuffer(GL_FRAMEBUFFER, outFbo);
    glViewport(0, 0, w, h);

    glUseProgram(fx.prog);
    for (size_t i = 0; i < fx.defaults.size(); ++i) {
        const FxDefaultU& d = fx.defaults[i];
        GLint l = fxLoc(fx, d.name.c_str());
        if (l < 0) continue;
        if (d.kind == 1)      glUniform1f(l, d.v[0]);
        else if (d.kind == 2) glUniform2f(l, d.v[0], d.v[1]);
        else                  glUniform4f(l, d.v[0], d.v[1], d.v[2], d.v[3]);
    }
    for (size_t i = 0; i < eff.vars.size(); ++i) {
        const ExtraAnim& a = eff.vars[i].second;
        float v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        a.eval(tSec, v);
        GLint l = fxLoc(fx, eff.vars[i].first.c_str());
        if (l < 0) continue;
        if (a.kind == 1)      glUniform1f(l, v[0]);
        else if (a.kind == 2) glUniform2f(l, v[0], v[1]);
        else                  glUniform4f(l, v[0], v[1], v[2], v[3]);
    }
    if (fx.timeLoc >= 0)    glUniform1f(fx.timeLoc, (float)tSec);
    if (fx.sizeLoc >= 0)    glUniform2f(fx.sizeLoc, (float)w, (float)h);
    if (fx.uvScaleLoc >= 0) glUniform2f(fx.uvScaleLoc, 1.0f, 1.0f);
    bindShaderTex(0, fx.texLoc, inTex);

    drawFullscreenQuad();

    glUseProgram(0);
    glPopAttrib();
    pair.cur = 1 - pair.cur;
}

// 本帧要不要走特效目标：只要有任何一个特效落在时间窗里
bool beginExtraEffectFrame() {
    s_fxRedirect = false;
    if (!EXTRA_EFFECTS_ENABLED || s_fxDisabled) return false;
    const std::vector<ChartEffect>& effs = chartState.currentChart.extra.effects;
    if (effs.empty()) return false;
    const double t = chartState.chartCurrentTime;
    bool any = false;
    for (size_t i = 0; i < effs.size(); ++i) { if (fxInWindow(effs[i], t)) { any = true; break; } }
    if (!any) return false;
    if (windowWidth <= 0 || windowHeight <= 0) return false;
    if (!ensureEffectTargets(windowWidth, windowHeight)) return false;

    glBindFramebuffer(GL_FRAMEBUFFER, s_fxMsFbo);
    glViewport(0, 0, windowWidth, windowHeight);
    glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    s_fxRedirect = true;
    s_win.cur = 0;
    return true;
}

// 判定线/音符/特效都进了多重采样目标之后：解析成单采样，跑非 global 特效，
// 把最新纹理留作当前绘制目标 —— HUD 与噪域 Active 层于是画在特效之上。
void stepExtraStage1() {
    if (!s_fxRedirect) return;

    // 多重采样 → 单采样就是解析；降级目标本来就是单采样，同一句 1:1 拷贝
    fxBlit(s_fxMsFbo, s_win.fbo[0], 0, 0, s_fxW, s_fxH, 0, 0, s_fxW, s_fxH);
    s_win.cur = 0;

    const std::vector<ChartEffect>& effs = chartState.currentChart.extra.effects;
    const double t = chartState.chartCurrentTime;
    const int px = playfieldViewportX, pw = playfieldViewportW, H = s_fxH;

    bool ran = false;
    for (size_t i = 0; i < effs.size(); ++i) {
        if (effs[i].global || !fxInWindow(effs[i], t)) continue;
        FxProgram* fx = acquireFxProgram(effs[i]);
        if (!fx) continue;
        if (!ran) {
            if (!ensureCropTargets(pw, H)) return;
            fxBlit(s_win.fbo[s_win.cur], s_crop.fbo[0],
                   px, 0, px + pw, H, 0, 0, pw, H);
            s_crop.cur = 0;
            ran = true;
        }
        runEffectPass(effs[i], *fx, s_crop, t);
    }

    if (ran) {
        // 演奏区结果贴回窗口，两侧黑条原样搬过去，窗口乒乓跟着翻一格
        const GLuint srcWin = s_win.fbo[s_win.cur];
        const GLuint dstWin = s_win.fbo[1 - s_win.cur];
        fxBlit(s_crop.fbo[s_crop.cur], dstWin, 0, 0, pw, H, px, 0, px + pw, H);
        fxBlit(srcWin, dstWin, 0, 0, px, H, 0, 0, px, H);
        fxBlit(srcWin, dstWin, px + pw, 0, s_fxW, H, px + pw, 0, s_fxW, H);
        s_win.cur = 1 - s_win.cur;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, s_win.fbo[s_win.cur]);
    glViewport(0, 0, s_fxW, s_fxH);
}

void endExtraEffectFrame(float blurAmount) {
    if (!s_fxRedirect) return;
    s_fxRedirect = false;

    const std::vector<ChartEffect>& effs = chartState.currentChart.extra.effects;
    const double t = chartState.chartCurrentTime;
    for (size_t i = 0; i < effs.size(); ++i) {
        if (!effs[i].global || !fxInWindow(effs[i], t)) continue;
        FxProgram* fx = acquireFxProgram(effs[i]);
        if (!fx) continue;
        runEffectPass(effs[i], *fx, s_win, t);
    }
    const GLuint curFbo = s_win.fbo[s_win.cur];
    const GLuint curTex = s_win.tex[s_win.cur];
    const int W = s_fxW, H = s_fxH;

    if (blurAmount > 0.005f && initBlurShader()) {
        ensureSceneFbos(W, H);
        if (s_sceneFbo != 0) {
            // 搬进暂停模糊的起点，后面两遍模糊与回绘都用现成的
            fxBlit(curFbo, s_sceneFbo, 0, 0, W, H, 0, 0, W, H);
            endSceneCaptureAndRender(blurAmount);
            return;
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, W, H);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, 1, 0, 1, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, curTex);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 0);
        glTexCoord2f(1, 0); glVertex2f(1, 0);
        glTexCoord2f(1, 1); glVertex2f(1, 1);
        glTexCoord2f(0, 1); glVertex2f(0, 1);
    glEnd();
    glDisable(GL_TEXTURE_2D);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

// 换谱面 / 退出
void clearExtraEffectPrograms() {
    for (size_t i = 0; i < s_fxProgs.size(); ++i)
        if (s_fxProgs[i].prog != 0) glDeleteProgram(s_fxProgs[i].prog);
    s_fxProgs.clear();
    s_fxRedirect = false;
    freeFxTargets();
}