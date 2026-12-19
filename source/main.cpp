#include <nds.h>
#include <filesystem.h>
#include <fat.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "asset_ids.h"

static constexpr int SCR_W = 256;
static constexpr int SCR_H = 192;
static constexpr int MAX_GRID = 9;
static constexpr int MAX_SHIPS = 7;
static constexpr int MAX_FEATURES = 8;
static constexpr int MAX_MISSILES = 12;
static constexpr int MAX_TORPS = 4;
static constexpr int MAX_JETS = 2;
static constexpr int MAX_FX = 32;
static constexpr int MAX_MARINE = 14;
static constexpr int MAX_SCHOOLS = 5;
static constexpr int MAX_FISH_PER_SCHOOL = 5;
static constexpr int MAX_CRABS = 4;
static constexpr int MAX_BIRDS = 4;
static constexpr int MAX_DOLPHINS = 2;
static constexpr int MAX_PROPS = 12;
static constexpr int MAX_DROPS = 32;
static constexpr int MAX_THEATERS = 55;

static u16 fbTop[SCR_W * SCR_H];
static u16 fbBot[SCR_W * SCR_H];

static uint32_t gRng = 0x2468ACE1u;
static inline uint32_t rnd32() {
    uint32_t x = gRng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    gRng = x;
    return x;
}
static inline int rndInt(int n) { return (n > 0) ? (int)(rnd32() % (uint32_t)n) : 0; }
static inline float rndF() { return (float)(rnd32() & 0xFFFF) / 65535.0f; }

static inline u16 col15(int r, int g, int b) {
    if (r < 0) r = 0; else if (r > 31) r = 31;
    if (g < 0) g = 0; else if (g > 31) g = 31;
    if (b < 0) b = 0; else if (b > 31) b = 31;
    return (u16)(BIT(15) | r | (g << 5) | (b << 10));
}
static inline u16 rgb8(int r, int g, int b) { return col15(r >> 3, g >> 3, b >> 3); }

// Precomputed 256-entry sin LUT so ARM9 (no FPU) avoids software sinf/cosf every frame
static float gSinLut[256];
static void initTrigLut() {
    for (int i = 0; i < 256; ++i) gSinLut[i] = sinf((float)i * (6.2831853f / 256.0f));
}
static inline float fastSin(float rad) {
    return gSinLut[((int)(rad * 40.743665f)) & 255];
}
static inline float fastCos(float rad) {
    return gSinLut[(((int)(rad * 40.743665f)) + 64) & 255];
}
static inline float wrap01(float v) {
    if (v >= 1.0f) v -= 1.0f;
    else if (v < 0.0f) v += 1.0f;
    if (v >= 1.0f || v < 0.0f) v = 0.0f;
    return v;
}

static inline u16 fastBlend50(u16 a, u16 b) {
    return (u16)(BIT(15) | (((a & 0x7BDEu) + (b & 0x7BDEu)) >> 1));
}
static inline u16 fastBlend25(u16 dst, u16 src) {
    return fastBlend50(dst, fastBlend50(dst, src));
}
static inline u16 fastBlend75(u16 dst, u16 src) {
    return fastBlend50(src, fastBlend50(dst, src));
}
static inline u16 fastBlend12(u16 dst, u16 src) {
    return fastBlend50(dst, fastBlend25(dst, src));
}
static inline u16 fastAddCaustic(u16 a, u16 b) {
    int r = (a & 31) + ((b & 31) >> 2);
    int g = ((a >> 5) & 31) + (((b >> 5) & 31) >> 2);
    int bl = ((a >> 10) & 31) + (((b >> 10) & 31) >> 2);
    if (r > 31) r = 31;
    if (g > 31) g = 31;
    if (bl > 31) bl = 31;
    return (u16)(BIT(15) | r | (g << 5) | (bl << 10));
}
static inline u16 blend15(u16 dst, u16 src, int a) {
    if (a <= 0) return dst;
    if (a >= 28) return src;
    if (a <= 5) return fastBlend12(dst, src);
    if (a <= 11) return fastBlend25(dst, src);
    if (a <= 19) return fastBlend50(dst, src);
    return fastBlend75(dst, src);
}

static inline void putPx(u16* fb, int x, int y, u16 c) {
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) fb[y * SCR_W + x] = c;
}
static inline void putPxA(u16* fb, int x, int y, u16 c, int a) {
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) fb[y * SCR_W + x] = blend15(fb[y * SCR_W + x], c, a);
}
static void fillRect(u16* fb, int x, int y, int w, int h, u16 c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    u32 c32 = (u32)c | ((u32)c << 16);
    for (int j = y; j < y + h; ++j) {
        u16* row = fb + j * SCR_W + x;
        int i = 0;
        if (((uintptr_t)row & 3u) && w > 0) { row[0] = c; i = 1; }
        u32* r32 = (u32*)(row + i);
        int pairs = (w - i) >> 1;
        for (int p = 0; p < pairs; ++p) r32[p] = c32;
        if ((w - i) & 1) row[w - 1] = c;
    }
}
static void fillRectA(u16* fb, int x, int y, int w, int h, u16 c, int a) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 28) { fillRect(fb, x, y, w, h, c); return; }
    if (a <= 5) {
        for (int j = y; j < y + h; ++j) {
            u16* row = fb + j * SCR_W + x;
            for (int i = 0; i < w; ++i) row[i] = fastBlend12(row[i], c);
        }
    } else if (a <= 11) {
        for (int j = y; j < y + h; ++j) {
            u16* row = fb + j * SCR_W + x;
            for (int i = 0; i < w; ++i) row[i] = fastBlend25(row[i], c);
        }
    } else if (a <= 19) {
        for (int j = y; j < y + h; ++j) {
            u16* row = fb + j * SCR_W + x;
            for (int i = 0; i < w; ++i) row[i] = fastBlend50(row[i], c);
        }
    } else {
        for (int j = y; j < y + h; ++j) {
            u16* row = fb + j * SCR_W + x;
            for (int i = 0; i < w; ++i) row[i] = fastBlend75(row[i], c);
        }
    }
}
static void drawRect(u16* fb, int x, int y, int w, int h, u16 c) {
    fillRect(fb, x, y, w, 1, c);
    fillRect(fb, x, y + h - 1, w, 1, c);
    fillRect(fb, x, y, 1, h, c);
    fillRect(fb, x + w - 1, y, 1, h, c);
}
static void drawLine(u16* fb, int x0, int y0, int x1, int y1, u16 c, int a = 31) {
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
        if (a >= 31) putPx(fb, x0, y0, c); else putPxA(fb, x0, y0, c, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
static void fillCircleA(u16* fb, int cx, int cy, int r, u16 c, int a) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int yy = cy + dy;
        if ((unsigned)yy >= SCR_H) continue;
        for (int dx = -r; dx <= r; ++dx)
            if (dx * dx + dy * dy <= r2) putPxA(fb, cx + dx, yy, c, a);
    }
}
static void drawCircleA(u16* fb, int cx, int cy, int r, u16 c, int a) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        putPxA(fb, cx + x, cy + y, c, a); putPxA(fb, cx + y, cy + x, c, a);
        putPxA(fb, cx - y, cy + x, c, a); putPxA(fb, cx - x, cy + y, c, a);
        putPxA(fb, cx - x, cy - y, c, a); putPxA(fb, cx - y, cy - x, c, a);
        putPxA(fb, cx + y, cy - x, c, a); putPxA(fb, cx + x, cy - y, c, a);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

struct Glyph { char ch; uint16_t bits; };
static const Glyph FONT_TABLE[] = {
    {'0',0x7B6F},{'1',0x2497},{'2',0x73E7},{'3',0x73CF},{'4',0x5BC9},
    {'5',0x79CF},{'6',0x79EF},{'7',0x7249},{'8',0x7BEF},{'9',0x7BCF},
    {'A',0x2B6D},{'B',0x6BEB},{'C',0x7247},{'D',0x6B6E},{'E',0x79E7},
    {'F',0x79E4},{'G',0x72EF},{'H',0x5BED},{'I',0x7497},{'J',0x124E},
    {'K',0x5AED},{'L',0x4927},{'M',0x5F6D},{'N',0x6B6D},{'O',0x7B6F},
    {'P',0x7BE4},{'Q',0x7B7F},{'R',0x7AED},{'S',0x79CE},{'T',0x7492},
    {'U',0x5B6F},{'V',0x5B6A},{'W',0x5B7D},{'X',0x5AAD},{'Y',0x5AA2},
    {'Z',0x72A7},{'-',0x01C0},{'+',0x05D0},{':',0x0410},{'!',0x2492},
    {'%',0x52A5},{'/',0x12A4},{'.',0x0002},{',',0x0014},{'(',0x2491},
    {')',0x4492},{'#',0x5F5F},{'?',0x7382},{'*',0x0550},{' ',0x0000}
};
static uint16_t lookupGlyph(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (unsigned i = 0; i < sizeof(FONT_TABLE) / sizeof(FONT_TABLE[0]); ++i)
        if (FONT_TABLE[i].ch == c) return FONT_TABLE[i].bits;
    return 0;
}
static void drawText(u16* fb, int x, int y, const char* s, u16 c, int scale = 1) {
    int cx = x;
    while (*s) {
        uint16_t b = lookupGlyph(*s++);
        for (int r = 0; r < 5; ++r) {
            for (int col = 0; col < 3; ++col) {
                if (b & (1u << (14 - (r * 3 + col)))) {
                    if (scale == 1) putPx(fb, cx + col, y + r, c);
                    else fillRect(fb, cx + col * scale, y + r * scale, scale, scale, c);
                }
            }
        }
        cx += 4 * scale;
    }
}

// =========================================================================
// NITROFS FULL-CATALOG ASSET PACK LOADER (ALL 444 GFX + ALL 133 SFX/RADIO!)
// =========================================================================
struct GfxPakEntry { uint32_t offset; uint16_t w; uint16_t h; uint16_t flags; uint16_t pad; };
struct SfxPakEntry { uint32_t offset; uint32_t len; uint16_t rate; uint16_t flags; };

static uint8_t* gGfxRaw = nullptr;
static const GfxPakEntry* gGfxTable = nullptr;
static uint32_t gGfxCount = 0;

static FILE* gSfxFile = nullptr;
static SfxPakEntry gSfxTable[SFX_COUNT + 8];
static uint32_t gSfxCount = 0;
static bool gNitroOk = false;

static bool initNitroPacks() {
    if (!nitroFSInit(NULL)) return false;

    FILE* fg = std::fopen("nitro:/gfx.pak", "rb");
    if (fg) {
        std::fseek(fg, 0, SEEK_END);
        long sz = std::ftell(fg);
        std::fseek(fg, 0, SEEK_SET);
        if (sz > 16 && sz < 1400000) {
            gGfxRaw = (uint8_t*)std::malloc((size_t)sz);
            if (gGfxRaw) {
                if ((long)std::fread(gGfxRaw, 1, (size_t)sz, fg) == sz &&
                    std::memcmp(gGfxRaw, "NGFX", 4) == 0) {
                    std::memcpy(&gGfxCount, gGfxRaw + 4, 4);
                    gGfxTable = (const GfxPakEntry*)(gGfxRaw + 8);
                } else {
                    std::free(gGfxRaw); gGfxRaw = nullptr; gGfxCount = 0;
                }
            }
        }
        std::fclose(fg);
    }

    gSfxFile = std::fopen("nitro:/sfx.pak", "rb");
    if (gSfxFile) {
        char magic[4]; uint32_t cnt = 0;
        if (std::fread(magic, 1, 4, gSfxFile) == 4 &&
            std::memcmp(magic, "NSFX", 4) == 0 &&
            std::fread(&cnt, 1, 4, gSfxFile) == 4) {
            if (cnt > SFX_COUNT) cnt = SFX_COUNT;
            if (std::fread(gSfxTable, sizeof(SfxPakEntry), cnt, gSfxFile) == cnt) {
                gSfxCount = cnt;
            }
        }
    }
    gNitroOk = (gGfxCount > 0 || gSfxCount > 0);
    return gNitroOk;
}

// =========================================================================
// AUTOMATIC SAVE SYSTEM (FAT / SD CARD VIA BLOCKSDS libnds fat.h)
// Saves current stage, max stage reached, all-time best score & audio pref.
// =========================================================================
static bool gFatOk = false;
static char gSavePath[256] = "fat:/NavalBattleshipDS.sav";
static int gSavedStage = 1;
static int gMaxStage = 1;
static int gBestScore = 0;

static inline void putLE32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static inline uint32_t getLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint32_t calcSaveCsum(uint32_t ver, int st, int maxSt, int best, uint32_t aud) {
    return (ver * 2654435761u) ^
           ((uint32_t)st * 0x9E3779B1u) ^
           ((uint32_t)maxSt * 0x85EBCA77u) ^
           ((uint32_t)best * 0xC2B2AE3Du) ^
           (aud * 0x27D4EB2Fu) ^
           0x5A17C3E9u;
}

static void initSaveStorage() {
    gFatOk = fatInitDefault();
    if (!gFatOk) return;
    char* cwd = fatGetDefaultCwd();
    const char* base = (cwd && cwd[0]) ? cwd : fatGetDefaultDrive();
    if (!base || !base[0]) base = "fat:/";
    size_t blen = std::strlen(base);
    bool hasSlash = (blen > 0 && base[blen - 1] == '/');
    std::snprintf(gSavePath, sizeof(gSavePath), hasSlash ? "%sNavalBattleshipDS.sav" : "%s/NavalBattleshipDS.sav", base);
    if (cwd) std::free(cwd);
}

static bool loadProgress(bool& outAudioOn) {
    gSavedStage = 1;
    gMaxStage = 1;
    gBestScore = 0;
    if (!gFatOk) return false;

    FILE* f = std::fopen(gSavePath, "rb");
    if (!f) return false;
    uint8_t buf[28];
    size_t got = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    if (got != sizeof(buf)) return false;
    if (buf[0] != 'N' || buf[1] != 'B' || buf[2] != 'D' || buf[3] != 'S') return false;

    uint32_t ver   = getLE32(buf + 4);
    int st         = (int)getLE32(buf + 8);
    int maxSt      = (int)getLE32(buf + 12);
    int best       = (int)getLE32(buf + 16);
    uint32_t aud   = getLE32(buf + 20);
    uint32_t csum  = getLE32(buf + 24);
    if (ver != 1u || csum != calcSaveCsum(ver, st, maxSt, best, aud)) return false;

    if (st < 1) st = 1; else if (st > 100) st = 100;
    if (maxSt < st) maxSt = st; else if (maxSt > 100) maxSt = 100;
    if (best < 0) best = 0;

    gSavedStage = st;
    gMaxStage = maxSt;
    gBestScore = best;
    outAudioOn = (aud != 0u);
    return true;
}

static bool saveProgress(int curStage, int bestScore, bool audioOn) {
    if (curStage < 1) curStage = 1; else if (curStage > 100) curStage = 100;
    if (bestScore < 0) bestScore = 0;
    gSavedStage = curStage;
    if (curStage > gMaxStage) gMaxStage = curStage;
    if (bestScore > gBestScore) gBestScore = bestScore;
    if (!gFatOk) return false;

    uint8_t buf[28];
    uint32_t ver = 1u;
    uint32_t aud = audioOn ? 1u : 0u;
    buf[0] = 'N'; buf[1] = 'B'; buf[2] = 'D'; buf[3] = 'S';
    putLE32(buf + 4,  ver);
    putLE32(buf + 8,  (uint32_t)gSavedStage);
    putLE32(buf + 12, (uint32_t)gMaxStage);
    putLE32(buf + 16, (uint32_t)gBestScore);
    putLE32(buf + 20, aud);
    putLE32(buf + 24, calcSaveCsum(ver, gSavedStage, gMaxStage, gBestScore, aud));

    FILE* f = std::fopen(gSavePath, "wb");
    if (!f) return false;
    size_t wrote = std::fwrite(buf, 1, sizeof(buf), f);
    std::fclose(f);
    return wrote == sizeof(buf);
}

static void resetProgress(bool audioOn) {
    gSavedStage = 1;
    gMaxStage = 1;
    gBestScore = 0;
    saveProgress(1, 0, audioOn);
}

static inline const u16* getGfxPixels(GfxId id, int& w, int& h) {
    if (!gGfxRaw || id < 0 || (uint32_t)id >= gGfxCount) return nullptr;
    const GfxPakEntry& e = gGfxTable[id];
    w = e.w; h = e.h;
    return (const u16*)(gGfxRaw + e.offset);
}

// Zero-division 16.16 fixed-point blitter with specialized fast alpha inner loops (15-25x faster on ARM9!)
template <int MODE>
static inline void writeBlitPx(u16& dst, u16 px) {
    if (MODE == 0) dst = px;
    else if (MODE == 1) dst = fastBlend75(dst, px);
    else if (MODE == 2) dst = fastBlend50(dst, px);
    else dst = fastBlend25(dst, px);
}

template <int MODE>
static void blitGfxCore(u16* fb, const u16* pxData, int sw, int sh,
                        int dstX, int dstY, int dstW, int dstH,
                        bool rot90, bool flipX, int x0, int y0, int x1, int y1) {
    if (!rot90) {
        const uint32_t du = ((uint32_t)sw << 16) / (uint32_t)dstW;
        const uint32_t dv = ((uint32_t)sh << 16) / (uint32_t)dstH;
        const int startDx = x0 - dstX;
        const uint32_t uStart = flipX ? ((uint32_t)(dstW - 1 - startDx) * du) : ((uint32_t)startDx * du);
        const int32_t uStep = flipX ? -(int32_t)du : (int32_t)du;
        uint32_t v = (uint32_t)(y0 - dstY) * dv;
        for (int y = y0; y < y1; ++y, v += dv) {
            const u16* srcRow = pxData + (v >> 16) * (uint32_t)sw;
            u16* outRow = fb + y * SCR_W;
            uint32_t u = uStart;
            for (int x = x0; x < x1; ++x, u = (uint32_t)((int32_t)u + uStep)) {
                u16 px = srcRow[u >> 16];
                if (px) writeBlitPx<MODE>(outRow[x], px);
            }
        }
    } else {
        const uint32_t du = ((uint32_t)sw << 16) / (uint32_t)dstH;
        const uint32_t dv = ((uint32_t)sh << 16) / (uint32_t)dstW;
        const int startDx = x0 - dstX;
        const uint32_t vStart = flipX ? ((uint32_t)(dstW - 1 - startDx) * dv) : ((uint32_t)startDx * dv);
        const int32_t vStep = flipX ? -(int32_t)dv : (int32_t)dv;
        uint32_t u = (uint32_t)(y0 - dstY) * du;
        for (int y = y0; y < y1; ++y, u += du) {
            const u16* srcCol = pxData + (u >> 16);
            u16* outRow = fb + y * SCR_W;
            uint32_t v = vStart;
            for (int x = x0; x < x1; ++x, v = (uint32_t)((int32_t)v + vStep)) {
                u16 px = srcCol[(v >> 16) * (uint32_t)sw];
                if (px) writeBlitPx<MODE>(outRow[x], px);
            }
        }
    }
}

static void blitGfx(u16* fb, GfxId id, int dstX, int dstY, int dstW, int dstH,
                    bool rot90 = false, bool flipX = false, int alpha = 31,
                    int clipX0 = 0, int clipY0 = 0, int clipX1 = SCR_W, int clipY1 = SCR_H) {
    int sw = 0, sh = 0;
    const u16* pxData = getGfxPixels(id, sw, sh);
    if (!pxData || sw <= 0 || sh <= 0 || dstW <= 0 || dstH <= 0 || alpha <= 0) return;

    int x0 = (dstX < clipX0) ? clipX0 : dstX;
    int y0 = (dstY < clipY0) ? clipY0 : dstY;
    int x1 = (dstX + dstW > clipX1) ? clipX1 : (dstX + dstW);
    int y1 = (dstY + dstH > clipY1) ? clipY1 : (dstY + dstH);
    if (x0 >= x1 || y0 >= y1) return;

    if (alpha >= 28)      blitGfxCore<0>(fb, pxData, sw, sh, dstX, dstY, dstW, dstH, rot90, flipX, x0, y0, x1, y1);
    else if (alpha >= 20) blitGfxCore<1>(fb, pxData, sw, sh, dstX, dstY, dstW, dstH, rot90, flipX, x0, y0, x1, y1);
    else if (alpha >= 11) blitGfxCore<2>(fb, pxData, sw, sh, dstX, dstY, dstW, dstH, rot90, flipX, x0, y0, x1, y1);
    else                  blitGfxCore<3>(fb, pxData, sw, sh, dstX, dstY, dstW, dstH, rot90, flipX, x0, y0, x1, y1);
}

// =========================================================================
// FULL-CATALOG STREAMING AUDIO ENGINE (ALL 7 AMBIENCE + 51 SFX + 76 RADIO!)
// =========================================================================
static int8_t gAmbOceanBuf[72000];
static int8_t gAmbWeatherBuf[72000];
static int8_t gSfxBuf[2][48000];
static int8_t gRadioBuf[128000];

static int8_t fbCannon[3072];
static int8_t fbHit[4096];
static int8_t fbTorp[4096];
static int8_t fbCrate[2048];
static int8_t fbSonar[4096];

static bool gAudioOn = true;
static int gAmbOceanCh = -1;
static int gAmbWeatherCh = -1;
static SfxId gActiveWeatherAmb = SFX_NONE;
static int gSfxSlotCh[2] = {-1, -1};
static int gSfxNextSlot = 0;
static int gRadioCh = -1;
static int gRadioFramesLeft = 0;
static int gRadioCurPrio = 0;

static void buildFallbackSfx() {
    uint32_t nr = 0xA51F3391u;
    auto noise = [&]() -> float {
        nr = nr * 1664525u + 1013904223u;
        return ((int32_t)(nr >> 16) / 32768.0f) - 1.0f;
    };
    float lp = 0.0f;
    for (int i = 0; i < (int)sizeof(fbCannon); ++i) {
        float t = (float)i / 11025.0f;
        float th = sinf(6.28318f * (155.0f - 110.0f * (t / 0.28f)) * t);
        fbCannon[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (th * 0.75f + noise() * 0.45f) * expf(-t * 15.0f))) * 120.0f);
    }
    lp = 0.0f;
    for (int i = 0; i < (int)sizeof(fbHit); ++i) {
        float t = (float)i / 11025.0f;
        lp = lp * 0.72f + noise() * 0.28f;
        float boom = sinf(6.28318f * (95.0f - 50.0f * t) * t) * 0.55f;
        fbHit[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (boom + lp * 0.95f) * expf(-t * 7.2f))) * 124.0f);
    }
    lp = 0.0f;
    for (int i = 0; i < (int)sizeof(fbTorp); ++i) {
        float t = (float)i / 11025.0f;
        lp = lp * 0.80f + noise() * 0.20f;
        float bub = sinf(6.28318f * (320.0f + 160.0f * sinf(t * 40.0f)) * t) * 0.35f;
        fbTorp[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (lp * 0.85f + bub) * expf(-t * 4.8f))) * 112.0f);
    }
    for (int i = 0; i < (int)sizeof(fbCrate); ++i) {
        float t = (float)i / 11025.0f;
        float freq = (t < 0.09f) ? 660.0f : 990.0f;
        fbCrate[i] = (int8_t)(sinf(6.28318f * freq * t) * expf(-t * 8.0f) * 105.0f);
    }
    for (int i = 0; i < (int)sizeof(fbSonar); ++i) {
        float t = (float)i / 11025.0f;
        fbSonar[i] = (int8_t)(sinf(6.28318f * 1320.0f * t) * expf(-t * 6.8f) * 112.0f);
    }
    DC_FlushRange(fbCannon, sizeof(fbCannon));
    DC_FlushRange(fbHit, sizeof(fbHit));
    DC_FlushRange(fbTorp, sizeof(fbTorp));
    DC_FlushRange(fbCrate, sizeof(fbCrate));
    DC_FlushRange(fbSonar, sizeof(fbSonar));
}

static uint32_t loadSfxIntoBuf(SfxId id, int8_t* dst, uint32_t maxBytes, uint16_t& outRate) {
    if (!gSfxFile || id < 0 || (uint32_t)id >= gSfxCount) return 0;
    const SfxPakEntry& e = gSfxTable[id];
    if (e.flags == 0 || e.len < 64) return 0;
    uint32_t toRead = (e.len < maxBytes) ? e.len : maxBytes;
    toRead &= ~3u;
    std::fseek(gSfxFile, (long)e.offset, SEEK_SET);
    uint32_t got = (uint32_t)std::fread(dst, 1, toRead, gSfxFile);
    if (got < 64) return 0;
    DC_FlushRange(dst, got);
    outRate = e.rate;
    return got;
}

static void playSynth(const int8_t* buf, u32 len, u16 rate, u8 vol = 105) {
    if (!gAudioOn || !buf || len == 0) return;
    soundPlaySample(buf, SoundFormat_8Bit, len, rate, vol, 64, false, 0);
}

static void playSfxId(SfxId id, u8 vol = 92) {
    if (!gAudioOn || id == SFX_NONE) return;
    int slot = gSfxNextSlot;
    gSfxNextSlot ^= 1;
    if (gSfxSlotCh[slot] >= 0) { soundKill(gSfxSlotCh[slot]); gSfxSlotCh[slot] = -1; }
    uint16_t rate = 11025;
    uint32_t len = loadSfxIntoBuf(id, gSfxBuf[slot], sizeof(gSfxBuf[slot]), rate);
    if (len > 0) {
        gSfxSlotCh[slot] = soundPlaySample(gSfxBuf[slot], SoundFormat_8Bit, len, rate, vol, 64, false, 0);
    }
}

enum RadioCat {
    RC_HIT = 0, RC_STREAK, RC_SUNK, RC_LAUNCH, RC_TORP, RC_JETS, RC_SALVO, RC_RECON,
    RC_MISS, RC_ALERT, RC_PANIC_HIT, RC_PANIC_SUNK, RC_MINE, RC_CRATE, RC_START, RC_CHATTER
};

static SfxId pickRadioClip(RadioCat cat, SfxId preferred = SFX_NONE) {
    if (preferred != SFX_NONE && (uint32_t)preferred < gSfxCount && gSfxTable[preferred].flags) return preferred;
    static const SfxId R_HIT[]        = {SFX_RADIO_HIT_01,SFX_RADIO_HIT_02,SFX_RADIO_HIT_03,SFX_RADIO_HIT_04,SFX_RADIO_HIT_05,SFX_RADIO_HIT_06,SFX_RADIO_HIT_07,SFX_COMMS_HIT_TARGET_MP3};
    static const SfxId R_STREAK[]     = {SFX_RADIO_STREAK_01,SFX_RADIO_STREAK_02,SFX_RADIO_STREAK_03,SFX_RADIO_STREAK_04,SFX_RADIO_STREAK_05,SFX_RADIO_STREAK_06};
    static const SfxId R_SUNK[]       = {SFX_RADIO_SUNK_01,SFX_RADIO_SUNK_02,SFX_RADIO_SUNK_03,SFX_RADIO_SUNK_04,SFX_RADIO_SUNK_05,SFX_RADIO_SUNK_06,SFX_RADIO_SUNK_07};
    static const SfxId R_LAUNCH[]     = {SFX_RADIO_LAUNCH_01,SFX_RADIO_LAUNCH_02,SFX_RADIO_LAUNCH_03,SFX_RADIO_LAUNCH_04,SFX_RADIO_LAUNCH_05};
    static const SfxId R_TORP[]       = {SFX_RADIO_TORP_01,SFX_RADIO_TORP_02,SFX_RADIO_TORP_03};
    static const SfxId R_JETS[]       = {SFX_RADIO_JETS_01,SFX_RADIO_JETS_02,SFX_RADIO_JETS_03};
    static const SfxId R_SALVO[]      = {SFX_RADIO_SALVO_01,SFX_RADIO_SALVO_02,SFX_RADIO_SALVO_03};
    static const SfxId R_RECON[]      = {SFX_RADIO_RECON_01,SFX_RADIO_RECON_02,SFX_RADIO_RECON_03,SFX_RADIO_RECON_04};
    static const SfxId R_MISS[]       = {SFX_RADIO_MISS_01,SFX_RADIO_MISS_02,SFX_RADIO_MISS_03,SFX_RADIO_MISS_04};
    static const SfxId R_ALERT[]      = {SFX_RADIO_ALERT_01,SFX_RADIO_ALERT_02,SFX_RADIO_ALERT_03,SFX_RADIO_ALERT_04,SFX_RADIO_ALERT_05};
    static const SfxId R_PANIC_HIT[]  = {SFX_RADIO_PANIC_HIT_01,SFX_RADIO_PANIC_HIT_02,SFX_RADIO_PANIC_HIT_03,SFX_RADIO_PANIC_HIT_04,SFX_RADIO_PANIC_HIT_05,SFX_RADIO_PANIC_HIT_06,SFX_RADIO_PANIC_HIT_07,SFX_RADIO_PANIC_HIT_08,SFX_RADIO_PANIC_HIT_09,SFX_RADIO_PANIC_HIT_10,SFX_RADIO_PANIC_HIT_11,SFX_RADIO_PANIC_HIT_12};
    static const SfxId R_PANIC_SUNK[] = {SFX_RADIO_PANIC_SUNK_01,SFX_RADIO_PANIC_SUNK_02,SFX_RADIO_PANIC_SUNK_03,SFX_RADIO_PANIC_SUNK_04,SFX_RADIO_PANIC_SUNK_05,SFX_RADIO_PANIC_SUNK_06,SFX_RADIO_PANIC_SUNK_07,SFX_RADIO_PANIC_SUNK_08};
    static const SfxId R_CHATTER[]    = {SFX_RADIO_CHATTER_01,SFX_RADIO_CHATTER_02,SFX_RADIO_CHATTER_03,SFX_RADIO_CHATTER_04,SFX_RADIO_CHATTER_05};

    auto pick = [](const SfxId* arr, int n, SfxId fb) -> SfxId {
        int s = rndInt(n);
        for (int i = 0; i < n; ++i) {
            SfxId id = arr[(s + i) % n];
            if ((uint32_t)id < gSfxCount && gSfxTable[id].flags) return id;
        }
        return fb;
    };
    switch (cat) {
        case RC_HIT:        return pick(R_HIT, 8, SFX_COMMS_HIT_TARGET_WAV);
        case RC_STREAK:     return pick(R_STREAK, 6, SFX_COMMS_DIRECT_HIT);
        case RC_SUNK:       return pick(R_SUNK, 7, SFX_COMMS_TARGET_SUNK);
        case RC_LAUNCH:     return pick(R_LAUNCH, 5, SFX_COMMS_ROGER_LAUNCH);
        case RC_TORP:       return pick(R_TORP, 3, SFX_COMMS_TORPEDO_AWAY);
        case RC_JETS:       return pick(R_JETS, 3, SFX_COMMS_AIRSTRIKE);
        case RC_SALVO:      return pick(R_SALVO, 3, SFX_COMMS_SALVO_LAUNCH);
        case RC_RECON:      return pick(R_RECON, 4, SFX_COMMS_SONAR_CONTACT);
        case RC_MISS:       return pick(R_MISS, 4, SFX_COMMS_MISS_SPLASH);
        case RC_ALERT:      return pick(R_ALERT, 5, SFX_COMMS_INCOMING_ALERT);
        case RC_PANIC_HIT:  return pick(R_PANIC_HIT, 12, SFX_COMMS_INCOMING_ALERT);
        case RC_PANIC_SUNK: return pick(R_PANIC_SUNK, 8, SFX_COMMS_INCOMING_ALERT);
        case RC_MINE:       return ((uint32_t)SFX_RADIO_MINE_01 < gSfxCount && gSfxTable[SFX_RADIO_MINE_01].flags) ? SFX_RADIO_MINE_01 : SFX_COMMS_INCOMING_ALERT;
        case RC_CRATE:      return ((uint32_t)SFX_RADIO_CRATE_01 < gSfxCount && gSfxTable[SFX_RADIO_CRATE_01].flags) ? SFX_RADIO_CRATE_01 : SFX_COMMS_ROGER_LAUNCH;
        case RC_START:      return ((uint32_t)SFX_RADIO_START_01 < gSfxCount && gSfxTable[SFX_RADIO_START_01].flags) ? SFX_RADIO_START_01 : SFX_COMMS_ROGER_LAUNCH;
        default:            return pick(R_CHATTER, 5, SFX_COMMS_AMBIENT_CHATTER_0);
    }
}

static void playRadioCat(RadioCat cat, int prio = 2, u8 vol = 122, SfxId pref = SFX_NONE) {
    if (!gAudioOn) return;
    if (gRadioFramesLeft > 0 && prio <= gRadioCurPrio) return;
    SfxId id = pickRadioClip(cat, pref);
    if (id == SFX_NONE) return;
    if (gRadioCh >= 0) { soundKill(gRadioCh); gRadioCh = -1; }
    uint16_t rate = 11025;
    uint32_t len = loadSfxIntoBuf(id, gRadioBuf, sizeof(gRadioBuf), rate);
    if (len > 0) {
        gRadioCh = soundPlaySample(gRadioBuf, SoundFormat_8Bit, len, rate, vol, 64, false, 0);
        if (gRadioCh >= 0) {
            gRadioCurPrio = prio;
            gRadioFramesLeft = (int)((len * 60u) / (rate > 0 ? rate : 11025u)) + 10;
        }
    }
}

static void updateAudioAmbience(SfxId desiredWeather) {
    if (!gAudioOn) {
        if (gAmbOceanCh >= 0)   { soundKill(gAmbOceanCh); gAmbOceanCh = -1; }
        if (gAmbWeatherCh >= 0) { soundKill(gAmbWeatherCh); gAmbWeatherCh = -1; }
        if (gRadioCh >= 0)      { soundKill(gRadioCh); gRadioCh = -1; gRadioFramesLeft = 0; }
        gActiveWeatherAmb = SFX_NONE;
        return;
    }
    if (gAmbOceanCh < 0) {
        uint16_t rate = 11025;
        uint32_t len = loadSfxIntoBuf(SFX_AMB_OCEAN_CALM, gAmbOceanBuf, sizeof(gAmbOceanBuf), rate);
        if (len > 0) gAmbOceanCh = soundPlaySample(gAmbOceanBuf, SoundFormat_8Bit, len, rate, 34, 64, true, 0);
    }
    if (desiredWeather != gActiveWeatherAmb) {
        if (gAmbWeatherCh >= 0) { soundKill(gAmbWeatherCh); gAmbWeatherCh = -1; }
        gActiveWeatherAmb = desiredWeather;
        if (desiredWeather != SFX_NONE) {
            uint16_t rate = 11025;
            uint32_t len = loadSfxIntoBuf(desiredWeather, gAmbWeatherBuf, sizeof(gAmbWeatherBuf), rate);
            if (len > 0) gAmbWeatherCh = soundPlaySample(gAmbWeatherBuf, SoundFormat_8Bit, len, rate, 36, 64, true, 0);
        }
    }
}

enum ShipClass { SH_CARRIER = 0, SH_BATTLESHIP, SH_DESTROYER, SH_SUBMARINE, SH_CORVETTE, SH_GUNBOAT };
enum WeaponType { W_CANNON = 0, W_SONAR, W_TORPEDO, W_SALVO, W_JETS, W_SAT };
enum WeatherType { WX_CLEAR = 0, WX_SUNSET, WX_MIST, WX_STORM, WX_NIGHT, WX_SNOW, WX_AURORA };
enum IslandStyle { ISL_TROPICAL = 0, ISL_ATOLL, ISL_ICEBERG, ISL_VOLCANO, ISL_CLIFF };

enum BiomeRegion {
    REG_ARCTIC = 0, REG_ANTARCTIC, REG_TROPICAL, REG_MEDITERRANEAN, REG_FJORD,
    REG_DESERT, REG_VOLCANIC, REG_BIOLUM, REG_ATLANTIC, REG_KELP,
    REG_MANGROVE, REG_JAPAN, REG_CARIBBEAN, REG_BARRIER_REEF, REG_ATLANTIS,
    REG_NORTH_SEA, REG_MARIANA
};

struct TheaterDef {
    const char* name;
    BiomeRegion region;
    IslandStyle isl;
    uint8_t flags;
    WeatherType wx[4];
};

static constexpr uint8_t TF_ICE = 1, TF_VOLC = 2, TF_BIOLUM = 4;

static const TheaterDef THEATERS[MAX_THEATERS] = {
    {"TROPICAL LAGOON",  REG_TROPICAL,     ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_STORM,WX_NIGHT}},
    {"ANTARCTIC SEA",    REG_ANTARCTIC,    ISL_ICEBERG,  TF_ICE,            {WX_SNOW,WX_CLEAR,WX_AURORA,WX_MIST}},
    {"MEDITERRANEAN",    REG_MEDITERRANEAN,ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_MIST}},
    {"EMERALD FJORD",    REG_FJORD,        ISL_CLIFF,    0,                 {WX_MIST,WX_CLEAR,WX_STORM,WX_NIGHT}},
    {"RED SEA COAST",    REG_DESERT,       ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_SUNSET}},
    {"MAGMA ARCHIPEL",   REG_VOLCANIC,     ISL_VOLCANO,  TF_VOLC,           {WX_SUNSET,WX_NIGHT,WX_STORM,WX_MIST}},
    {"BIOLUM ABYSS",     REG_BIOLUM,       ISL_CLIFF,    TF_BIOLUM,         {WX_NIGHT,WX_AURORA,WX_MIST,WX_STORM}},
    {"CORAL ATOLL",      REG_TROPICAL,     ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_STORM}},
    {"GLACIER PASS",     REG_ARCTIC,       ISL_ICEBERG,  TF_ICE,            {WX_CLEAR,WX_SNOW,WX_AURORA,WX_SNOW}},
    {"NORTH ATLANTIC",   REG_ATLANTIC,     ISL_CLIFF,    0,                 {WX_MIST,WX_STORM,WX_NIGHT,WX_CLEAR}},
    {"PARROT BAY",       REG_TROPICAL,     ISL_TROPICAL, 0,                 {WX_SUNSET,WX_CLEAR,WX_STORM,WX_NIGHT}},
    {"CRIMSON DESERT",   REG_DESERT,       ISL_CLIFF,    0,                 {WX_SUNSET,WX_NIGHT,WX_CLEAR,WX_MIST}},
    {"ARCTIC ICEFIELD",  REG_ARCTIC,       ISL_ICEBERG,  TF_ICE,            {WX_CLEAR,WX_SNOW,WX_AURORA,WX_MIST}},
    {"MACAW ISLES",      REG_TROPICAL,     ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_STORM}},
    {"JELLY TRENCH",     REG_BIOLUM,       ISL_CLIFF,    TF_BIOLUM,         {WX_AURORA,WX_NIGHT,WX_MIST,WX_STORM}},
    {"NORDIC FJORD",     REG_FJORD,        ISL_CLIFF,    TF_ICE,            {WX_MIST,WX_SNOW,WX_AURORA,WX_CLEAR}},
    {"ANTARCTIC SHELF",  REG_ANTARCTIC,    ISL_ICEBERG,  TF_ICE,            {WX_CLEAR,WX_SNOW,WX_AURORA,WX_MIST}},
    {"MONTEREY KELP",    REG_KELP,         ISL_CLIFF,    0,                 {WX_MIST,WX_CLEAR,WX_SUNSET,WX_NIGHT}},
    {"BIG SUR COAST",    REG_KELP,         ISL_CLIFF,    0,                 {WX_CLEAR,WX_MIST,WX_STORM,WX_SUNSET}},
    {"PATAGONIA KELP",   REG_KELP,         ISL_CLIFF,    0,                 {WX_MIST,WX_STORM,WX_CLEAR,WX_NIGHT}},
    {"TASMANIA KELP",    REG_KELP,         ISL_CLIFF,    0,                 {WX_CLEAR,WX_MIST,WX_SUNSET,WX_STORM}},
    {"CHANNEL ISLES",    REG_KELP,         ISL_CLIFF,    0,                 {WX_CLEAR,WX_SUNSET,WX_MIST,WX_NIGHT}},
    {"AMAZON DELTA",     REG_MANGROVE,     ISL_TROPICAL, 0,                 {WX_CLEAR,WX_STORM,WX_MIST,WX_SUNSET}},
    {"SUNDARBANS",       REG_MANGROVE,     ISL_TROPICAL, 0,                 {WX_MIST,WX_CLEAR,WX_STORM,WX_NIGHT}},
    {"EVERGLADES",       REG_MANGROVE,     ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_STORM,WX_MIST}},
    {"PHANG NGA BAY",    REG_MANGROVE,     ISL_TROPICAL, 0,                 {WX_SUNSET,WX_CLEAR,WX_MIST,WX_NIGHT}},
    {"MIYAJIMA STRAIT",  REG_JAPAN,        ISL_CLIFF,    0,                 {WX_SUNSET,WX_CLEAR,WX_MIST,WX_NIGHT}},
    {"SETO INLAND SEA",  REG_JAPAN,        ISL_CLIFF,    0,                 {WX_CLEAR,WX_MIST,WX_SUNSET,WX_NIGHT}},
    {"OKINAWA STRAIT",   REG_JAPAN,        ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_STORM,WX_NIGHT}},
    {"HOKKAIDO SEA",     REG_JAPAN,        ISL_CLIFF,    0,                 {WX_MIST,WX_SNOW,WX_CLEAR,WX_NIGHT}},
    {"TSUSHIMA STRAIT",  REG_JAPAN,        ISL_CLIFF,    0,                 {WX_STORM,WX_MIST,WX_CLEAR,WX_SUNSET}},
    {"TORTUGA COVE",     REG_CARIBBEAN,    ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_STORM,WX_NIGHT}},
    {"NASSAU BASTION",   REG_CARIBBEAN,    ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_STORM}},
    {"BERMUDA SEA",      REG_CARIBBEAN,    ISL_ATOLL,    0,                 {WX_MIST,WX_STORM,WX_NIGHT,WX_SUNSET}},
    {"PORT ROYAL",       REG_CARIBBEAN,    ISL_TROPICAL, 0,                 {WX_SUNSET,WX_CLEAR,WX_STORM,WX_NIGHT}},
    {"CAYMAN SHOALS",    REG_CARIBBEAN,    ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_CLEAR,WX_NIGHT}},
    {"BARRIER REEF",     REG_BARRIER_REEF, ISL_ATOLL,    0,                 {WX_CLEAR,WX_CLEAR,WX_SUNSET,WX_NIGHT}},
    {"BORA BORA",        REG_BARRIER_REEF, ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_CLEAR,WX_NIGHT}},
    {"FIJI GARDENS",     REG_BARRIER_REEF, ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_STORM,WX_CLEAR}},
    {"PALAU ATOLLS",     REG_BARRIER_REEF, ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_CLEAR}},
    {"SUNKEN ATLANTIS",  REG_ATLANTIS,     ISL_CLIFF,    TF_BIOLUM,         {WX_CLEAR,WX_SUNSET,WX_AURORA,WX_NIGHT}},
    {"SANTORINI",        REG_ATLANTIS,     ISL_CLIFF,    0,                 {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_MIST}},
    {"POSEIDON GATES",   REG_ATLANTIS,     ISL_CLIFF,    TF_BIOLUM,         {WX_MIST,WX_CLEAR,WX_AURORA,WX_NIGHT}},
    {"MARBLE CITY",      REG_ATLANTIS,     ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_MIST,WX_NIGHT}},
    {"NORTH SEA RIGS",   REG_NORTH_SEA,    ISL_CLIFF,    0,                 {WX_MIST,WX_STORM,WX_CLEAR,WX_NIGHT}},
    {"ENGLISH CHANNEL",  REG_NORTH_SEA,    ISL_CLIFF,    0,                 {WX_STORM,WX_MIST,WX_CLEAR,WX_NIGHT}},
    {"BALTIC CORRIDOR",  REG_NORTH_SEA,    ISL_CLIFF,    0,                 {WX_MIST,WX_SNOW,WX_CLEAR,WX_NIGHT}},
    {"DOGGER BANK",      REG_NORTH_SEA,    ISL_CLIFF,    0,                 {WX_STORM,WX_NIGHT,WX_MIST,WX_CLEAR}},
    {"MARIANA TRENCH",   REG_MARIANA,      ISL_VOLCANO,  TF_VOLC|TF_BIOLUM, {WX_NIGHT,WX_AURORA,WX_STORM,WX_MIST}},
    {"CHALLENGER DEEP",  REG_MARIANA,      ISL_CLIFF,    TF_BIOLUM,         {WX_AURORA,WX_NIGHT,WX_MIST,WX_STORM}},
    {"TONGA RIFT",       REG_MARIANA,      ISL_VOLCANO,  TF_VOLC|TF_BIOLUM, {WX_NIGHT,WX_STORM,WX_AURORA,WX_SUNSET}},
    {"GULF OF EILAT",    REG_DESERT,       ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_CLEAR,WX_NIGHT}},
    {"AMALFI COAST",     REG_MEDITERRANEAN,ISL_CLIFF,    0,                 {WX_CLEAR,WX_SUNSET,WX_CLEAR,WX_NIGHT}},
    {"SVALBARD FJORD",   REG_ARCTIC,       ISL_ICEBERG,  TF_ICE,            {WX_SNOW,WX_AURORA,WX_CLEAR,WX_MIST}},
    {"ICELAND MAGMA",    REG_VOLCANIC,     ISL_VOLCANO,  TF_VOLC,           {WX_MIST,WX_NIGHT,WX_AURORA,WX_STORM}}
};

static const char* WX_NAME[7] = {"CLEAR","SUNSET","MIST","STORM","NIGHT","SNOW","AURORA"};

static bool regionSupportsDolphins(BiomeRegion r) {
    return r == REG_TROPICAL || r == REG_MEDITERRANEAN || r == REG_DESERT || r == REG_ATLANTIC ||
           r == REG_CARIBBEAN || r == REG_BARRIER_REEF || r == REG_ATLANTIS || r == REG_JAPAN || r == REG_KELP;
}

static GfxId seabedForRegion(BiomeRegion r) {
    switch (r) {
        case REG_TROPICAL:      return GFX_SEABED_TROPICAL;
        case REG_MEDITERRANEAN: return GFX_SEABED_MEDITERRANEAN;
        case REG_DESERT:        return GFX_SEABED_DESERT;
        case REG_ARCTIC:
        case REG_ANTARCTIC:     return GFX_SEABED_ARCTIC;
        case REG_FJORD:         return GFX_SEABED_FJORD;
        case REG_ATLANTIC:      return GFX_SEABED_ATLANTIC;
        case REG_BIOLUM:        return GFX_SEABED_BIOLUM;
        case REG_VOLCANIC:      return GFX_SEABED_VOLCANIC;
        case REG_KELP:          return GFX_SEABED_KELP;
        case REG_MANGROVE:      return GFX_SEABED_MANGROVE;
        case REG_JAPAN:         return GFX_SEABED_JAPAN;
        case REG_CARIBBEAN:
        case REG_BARRIER_REEF:  return GFX_SEABED_BARRIER_REEF;
        case REG_ATLANTIS:      return GFX_SEABED_ATLANTIS;
        case REG_NORTH_SEA:     return GFX_SEABED_NORTH_SEA;
        case REG_MARIANA:       return GFX_SEABED_MARIANA;
    }
    return GFX_SEABED_TROPICAL;
}

static GfxId landmarkForTheater(const TheaterDef& th, int corner) {
    if (corner == 0) {
        switch (th.region) {
            case REG_MANGROVE:    return GFX_ENV_MANGROVE_ISLAND;
            case REG_JAPAN:       return GFX_ENV_JAPAN_SAKURA_ISLAND;
            case REG_CARIBBEAN:   return GFX_ENV_CARIBBEAN_FORT_ISLAND;
            case REG_NORTH_SEA:   return GFX_OBJ_WIND_TURBINE_RIG;
            case REG_ANTARCTIC:   return GFX_ENV_ICE_FLOE_PENGUINS;
            case REG_ARCTIC:      return GFX_ENV_ICE_FLOE_BEAR;
            case REG_TROPICAL:
            case REG_BARRIER_REEF:return GFX_ENV_TROPICAL_LAGOON;
            case REG_DESERT:      return GFX_ENV_DESERT_CLIFF;
            case REG_FJORD:       return GFX_ENV_FJORD_PINE_ROCK;
            default: break;
        }
    } else if (corner == 1) {
        if (th.region == REG_NORTH_SEA || th.region == REG_ATLANTIC) return GFX_OBJ_RADAR_RIG;
        if (th.region == REG_MEDITERRANEAN || th.region == REG_FJORD) return GFX_OBJ_LIGHTHOUSE_ROCK;
        if (th.region == REG_BARRIER_REEF || th.region == REG_CARIBBEAN) return GFX_OBJ_REEF_SHOAL;
    }
    switch (th.isl) {
        case ISL_ATOLL:   return GFX_OBJ_ISLAND_ATOLL;
        case ISL_ICEBERG: return GFX_OBJ_ICEBERG;
        case ISL_VOLCANO: return GFX_OBJ_ISLAND_VOLCANO;
        case ISL_CLIFF:   return GFX_OBJ_ISLAND_CLIFF;
        default:          return GFX_OBJ_ISLAND;
    }
}

static GfxId seabedPropGfx(int kind) {
    static const GfxId P[11] = {
        GFX_SEABED_PROP_SEAGRASS, GFX_SEABED_PROP_CORAL, GFX_SEABED_PROP_RUINS,
        GFX_SEABED_PROP_STARFISH, GFX_SEABED_PROP_VENT, GFX_SEABED_PROP_BIOLUM,
        GFX_SEABED_PROP_ARCTIC_ROCK, GFX_SEABED_PROP_ANCHOR, GFX_SEABED_PROP_GALLEON,
        GFX_SEABED_PROP_ATLANTIS_TEMPLE, GFX_SEABED_PROP_KELP_CANOPY
    };
    return (kind >= 0 && kind < 11) ? P[kind] : GFX_SEABED_PROP_ANCHOR;
}

static GfxId shipGfxFor(ShipClass cls, bool enemy, int state) {
    static const GfxId P_SHIPS[6][3] = {
        {GFX_SHIP_CARRIER,    GFX_SHIP_CARRIER_SUNK,    GFX_SHIP_CARRIER_SEABED},
        {GFX_SHIP_BATTLESHIP, GFX_SHIP_BATTLESHIP_SUNK, GFX_SHIP_BATTLESHIP_SEABED},
        {GFX_SHIP_DESTROYER,  GFX_SHIP_DESTROYER_SUNK,  GFX_SHIP_DESTROYER_SEABED},
        {GFX_SHIP_SUBMARINE,  GFX_SHIP_SUBMARINE_SUNK,  GFX_SHIP_SUBMARINE_SEABED},
        {GFX_SHIP_CORVETTE,   GFX_SHIP_CORVETTE_SUNK,   GFX_SHIP_CORVETTE_SEABED},
        {GFX_SHIP_GUNBOAT,    GFX_SHIP_GUNBOAT_SUNK,    GFX_SHIP_GUNBOAT_SEABED}
    };
    static const GfxId E_SHIPS[6][3] = {
        {GFX_ENEMY_SHIP_CARRIER,    GFX_ENEMY_SHIP_CARRIER_SUNK,    GFX_ENEMY_SHIP_CARRIER_SEABED},
        {GFX_ENEMY_SHIP_BATTLESHIP, GFX_ENEMY_SHIP_BATTLESHIP_SUNK, GFX_ENEMY_SHIP_BATTLESHIP_SEABED},
        {GFX_ENEMY_SHIP_DESTROYER,  GFX_ENEMY_SHIP_DESTROYER_SUNK,  GFX_ENEMY_SHIP_DESTROYER_SEABED},
        {GFX_ENEMY_SHIP_SUBMARINE,  GFX_ENEMY_SHIP_SUBMARINE_SUNK,  GFX_ENEMY_SHIP_SUBMARINE_SEABED},
        {GFX_ENEMY_SHIP_CORVETTE,   GFX_ENEMY_SHIP_CORVETTE_SUNK,   GFX_ENEMY_SHIP_CORVETTE_SEABED},
        {GFX_ENEMY_SHIP_GUNBOAT,    GFX_ENEMY_SHIP_GUNBOAT_SUNK,    GFX_ENEMY_SHIP_GUNBOAT_SEABED}
    };
    int s = (state < 0) ? 0 : (state > 2 ? 2 : state);
    return enemy ? E_SHIPS[(int)cls][s] : P_SHIPS[(int)cls][s];
}

static GfxId wildlifeGfxFor(int sp, int f4) {
    int f = f4 & 3;
    static const GfxId TBL[22][4] = {
        {GFX_WILDLIFE_WHALE_0,      GFX_WILDLIFE_WHALE_1,      GFX_WILDLIFE_WHALE_2,      GFX_WILDLIFE_WHALE_3},
        {GFX_WILDLIFE_MANTA_0,      GFX_WILDLIFE_MANTA_1,      GFX_WILDLIFE_MANTA_2,      GFX_WILDLIFE_MANTA_3},
        {GFX_WILDLIFE_SHARK_0,      GFX_WILDLIFE_SHARK_1,      GFX_WILDLIFE_SHARK_2,      GFX_WILDLIFE_SHARK_3},
        {GFX_WILDLIFE_TURTLE_0,     GFX_WILDLIFE_TURTLE_1,     GFX_WILDLIFE_TURTLE_2,     GFX_WILDLIFE_TURTLE_3},
        {GFX_WILDLIFE_ORCA_0,       GFX_WILDLIFE_ORCA_1,       GFX_WILDLIFE_ORCA_2,       GFX_WILDLIFE_ORCA_3},
        {GFX_WILDLIFE_JELLY_0,      GFX_WILDLIFE_JELLY_1,      GFX_WILDLIFE_JELLY_2,      GFX_WILDLIFE_JELLY_3},
        {GFX_WILDLIFE_PENGUIN_0,    GFX_WILDLIFE_PENGUIN_1,    GFX_WILDLIFE_PENGUIN_2,    GFX_WILDLIFE_PENGUIN_3},
        {GFX_WILDLIFE_SWORDFISH_0,  GFX_WILDLIFE_SWORDFISH_1,  GFX_WILDLIFE_SWORDFISH_2,  GFX_WILDLIFE_SWORDFISH_3},
        {GFX_WILDLIFE_OCTOPUS_0,    GFX_WILDLIFE_OCTOPUS_1,    GFX_WILDLIFE_OCTOPUS_2,    GFX_WILDLIFE_OCTOPUS_3},
        {GFX_WILDLIFE_RAY_0,        GFX_WILDLIFE_RAY_1,        GFX_WILDLIFE_RAY_2,        GFX_WILDLIFE_RAY_1},
        {GFX_WILDLIFE_HAMMERHEAD_0, GFX_WILDLIFE_HAMMERHEAD_1, GFX_WILDLIFE_HAMMERHEAD_2, GFX_WILDLIFE_HAMMERHEAD_3},
        {GFX_WILDLIFE_SEAL_0,       GFX_WILDLIFE_SEAL_1,       GFX_WILDLIFE_SEAL_2,       GFX_WILDLIFE_SEAL_3},
        {GFX_WILDLIFE_SQUID_0,      GFX_WILDLIFE_SQUID_1,      GFX_WILDLIFE_SQUID_2,      GFX_WILDLIFE_SQUID_3},
        {GFX_WILDLIFE_BELUGA_0,     GFX_WILDLIFE_BELUGA_1,     GFX_WILDLIFE_BELUGA_2,     GFX_WILDLIFE_BELUGA_3},
        {GFX_WILDLIFE_NARWHAL_0,    GFX_WILDLIFE_NARWHAL_1,    GFX_WILDLIFE_NARWHAL_2,    GFX_WILDLIFE_NARWHAL_3},
        {GFX_WILDLIFE_WALRUS_0,     GFX_WILDLIFE_WALRUS_1,     GFX_WILDLIFE_WALRUS_2,     GFX_WILDLIFE_WALRUS_3},
        {GFX_WILDLIFE_WHALESHARK_0, GFX_WILDLIFE_WHALESHARK_1, GFX_WILDLIFE_WHALESHARK_2, GFX_WILDLIFE_WHALESHARK_3},
        {GFX_WILDLIFE_LIONFISH_0,   GFX_WILDLIFE_LIONFISH_1,   GFX_WILDLIFE_LIONFISH_2,   GFX_WILDLIFE_LIONFISH_3},
        {GFX_WILDLIFE_MORAY_0,      GFX_WILDLIFE_MORAY_1,      GFX_WILDLIFE_MORAY_2,      GFX_WILDLIFE_MORAY_3},
        {GFX_WILDLIFE_DUGONG_0,     GFX_WILDLIFE_DUGONG_1,     GFX_WILDLIFE_DUGONG_2,     GFX_WILDLIFE_DUGONG_3},
        {GFX_WILDLIFE_ANGLERFISH_0, GFX_WILDLIFE_ANGLERFISH_1, GFX_WILDLIFE_ANGLERFISH_2, GFX_WILDLIFE_ANGLERFISH_3},
        {GFX_WILDLIFE_OARFISH_0,    GFX_WILDLIFE_OARFISH_1,    GFX_WILDLIFE_OARFISH_2,    GFX_WILDLIFE_OARFISH_3}
    };
    return (sp >= 0 && sp < 22) ? TBL[sp][f] : GFX_WILDLIFE_WHALE_0;
}

static GfxId fishGfxFor(int schoolKind, int pose) {
    int p = pose & 3;
    static const GfxId FTBL[7][4] = {
        {GFX_FISH_TUNA_STRAIGHT,        GFX_FISH_TUNA_SWIM_LEFT,        GFX_FISH_TUNA_SWIM_RIGHT,        GFX_FISH_TUNA_FLASH},
        {GFX_FISH_BARRACUDA_STRAIGHT,   GFX_FISH_BARRACUDA_SWIM_LEFT,   GFX_FISH_BARRACUDA_SWIM_RIGHT,   GFX_FISH_BARRACUDA_FLASH},
        {GFX_FISH_BLUETANG_STRAIGHT,    GFX_FISH_BLUETANG_SWIM_LEFT,    GFX_FISH_BLUETANG_SWIM_RIGHT,    GFX_FISH_BLUETANG_FLASH},
        {GFX_FISH_ANTHIAS_STRAIGHT,     GFX_FISH_ANTHIAS_SWIM_LEFT,     GFX_FISH_ANTHIAS_SWIM_RIGHT,     GFX_FISH_ANTHIAS_FLASH},
        {GFX_FISH_SINGLE_STRAIGHT,      GFX_FISH_SINGLE_SWIM_LEFT,      GFX_FISH_SINGLE_SWIM_RIGHT,      GFX_FISH_SINGLE_FLASH_RIGHT},
        {GFX_FISH_CLOWNFISH_STRAIGHT,   GFX_FISH_CLOWNFISH_SWIM_LEFT,   GFX_FISH_CLOWNFISH_SWIM_RIGHT,   GFX_FISH_CLOWNFISH_FLASH},
        {GFX_FISH_LANTERNFISH_STRAIGHT, GFX_FISH_LANTERNFISH_SWIM_LEFT, GFX_FISH_LANTERNFISH_SWIM_RIGHT, GFX_FISH_LANTERNFISH_FLASH}
    };
    int k = (schoolKind == 7) ? 4 : (schoolKind % 7);
    return FTBL[k][p];
}

struct Ship { int id; ShipClass cls; const char* name; int len; int c0, r0; bool horiz; float sinkAnim; };
struct SeaFeature { int c, r; int kind; bool triggered; bool revealed; int turnsLeft; };
struct Missile { bool active, enemy, salvo; float sx, sy, tx, ty; int tc, tr; float prog, dur; };
struct Torpedo { bool active, enemy; int col; float gy; int stopRow; bool hitTarget; };
struct JetFlight { bool active, enemy; int row; int pendingCols[4]; int pendingCount; float prog; };
struct SatSweep { bool active, enemy, doneReveal; float prog; };
struct VisualFx { bool active, onPlayer; int kind; float gx, gy, prog, scale; bool enemyTint; };
struct SeabedProp { float x, y; int kind; };
struct MarineCritter { float x, y, ang, spd; int species; float phase; };
struct FishSchool { float x, y, ang, spd; int kind; float phase; };
struct SeabedCrab { float x, y, ang, spd; int kind; };
struct SkyBird { float x, y, ang, spd, wing; int kind; };
struct Dolphin { float x, y, ang, spd, jumpT, cd; };
struct PatrolVessel { float x, y, ang; int wp, kind; };
struct Heli { float x, y, ang; int wp; };
struct WeatherDrop { float x, y, spd; };

struct NavalGame {
    int stage = 1;
    int theaterOrder[MAX_THEATERS];
    int theaterIdx = 0;
    int gridN = 7;

    Ship enemyShips[MAX_SHIPS]; int enemyShipCount = 0;
    Ship playerShips[MAX_SHIPS]; int playerShipCount = 0;
    SeaFeature features[MAX_FEATURES]; int featureCount = 0;

    uint8_t enemyFog[MAX_GRID][MAX_GRID];
    uint8_t playerHits[MAX_GRID][MAX_GRID];

    int charges[6];
    int enemyCharges[6];
    int enemySpecialCd = 1;
    WeaponType activeWeapon = W_CANNON;

    bool showPlayerOnBot = false;
    bool autoReturnEnemy = false;
    bool playerTurn = true;
    int status = 0;
    int statusLockFrames = 0;
    int enemyDelayFrames = 0;
    int returnDelayFrames = 0;

    int cursorC = 3, cursorR = 3;
    int hitStreak = 0, turnHits = 0, enemyTurnNum = 0;
    int shotsFired = 0, totalHits = 0, score = 0;

    float timeSec = 0.0f, wxPhase = 0.0f, radarDeg = 0.0f;
    float shakeMag = 0.0f, alertFlash = 0.0f, lightningFlash = 0.0f;
    float nextLightning = 5.0f, nextChatter = 14.0f, nextWildlifeSfx = 7.5f, nextAtmoSfx = 6.5f, nextFireSfx = 5.5f;

    char ticker[56];

    Missile missiles[MAX_MISSILES];
    Torpedo torps[MAX_TORPS];
    JetFlight jets[MAX_JETS];
    SatSweep sat;
    VisualFx fx[MAX_FX];
    SeabedProp props[MAX_PROPS]; int propCount = 0;
    MarineCritter marine[MAX_MARINE];
    FishSchool schools[MAX_SCHOOLS];
    SeabedCrab crabs[MAX_CRABS];
    SkyBird birds[MAX_BIRDS];
    Dolphin dolphins[MAX_DOLPHINS];
    PatrolVessel vessel;
    Heli heli;
    WeatherDrop drops[MAX_DROPS];

    bool hasSonarUnlocked()     const { return stage >= 50; }
    bool hasTorpedoUnlocked()   const { return stage >= 54; }
    bool hasSalvoUnlocked()     const { return stage >= 58; }
    bool hasJetsUnlocked()      const { return stage >= 62; }
    bool hasSatelliteUnlocked() const { return stage >= 66; }

    bool weaponUnlocked(int w) const {
        if (w == W_CANNON)  return true;
        if (w == W_SONAR)   return hasSonarUnlocked();
        if (w == W_TORPEDO) return hasTorpedoUnlocked();
        if (w == W_SALVO)   return hasSalvoUnlocked();
        if (w == W_JETS)    return hasJetsUnlocked();
        if (w == W_SAT)     return hasSatelliteUnlocked();
        return false;
    }

    int gridForStage(int st) const {
        if (st <= 4) return 7;
        if (st <= 14) return 8;
        return 9;
    }

    void shuffleSessionTheaters() {
        for (int i = 0; i < MAX_THEATERS; ++i) theaterOrder[i] = i;
        for (int i = MAX_THEATERS - 1; i > 0; --i) {
            int j = rndInt(i + 1);
            int tmp = theaterOrder[i]; theaterOrder[i] = theaterOrder[j]; theaterOrder[j] = tmp;
        }
    }

    const TheaterDef& curTheater() const { return THEATERS[theaterIdx]; }

    bool shipContains(const Ship& s, int c, int r) const {
        for (int k = 0; k < s.len; ++k) {
            int sc = s.horiz ? (s.c0 + k) : s.c0;
            int sr = s.horiz ? s.r0 : (s.r0 + k);
            if (sc == c && sr == r) return true;
        }
        return false;
    }

    bool isShipSunk(const Ship& s, const uint8_t board[MAX_GRID][MAX_GRID]) const {
        for (int k = 0; k < s.len; ++k) {
            int sc = s.horiz ? (s.c0 + k) : s.c0;
            int sr = s.horiz ? s.r0 : (s.r0 + k);
            if (board[sr][sc] != 2) return false;
        }
        return true;
    }

    void setTicker(const char* msg) {
        std::strncpy(ticker, msg, sizeof(ticker) - 1);
        ticker[sizeof(ticker) - 1] = '\0';
    }

    void placeFleet(Ship* outArr, int& outCnt) {
        struct Spec { ShipClass cls; const char* nm; int len; };
        Spec specs[7];
        int nSpec = 0;
        if (stage <= 4) {
            specs[nSpec++] = {SH_DESTROYER, "DESTROYER",  4};
            specs[nSpec++] = {SH_SUBMARINE, "SUBMARINE",  3};
            specs[nSpec++] = {SH_CORVETTE,  "CORVETTE",   2};
            specs[nSpec++] = {SH_CORVETTE,  "PATROL",     2};
        } else if (stage <= 9) {
            specs[nSpec++] = {SH_CARRIER,   "CARRIER",    4};
            specs[nSpec++] = {SH_DESTROYER, "DESTROYER",  3};
            specs[nSpec++] = {SH_SUBMARINE, "SUBMARINE",  3};
            specs[nSpec++] = {SH_CORVETTE,  "CORVETTE",   2};
            specs[nSpec++] = {SH_CORVETTE,  "PATROL",     2};
        } else if (stage <= 14) {
            specs[nSpec++] = {SH_CARRIER,   "CARRIER",    4};
            specs[nSpec++] = {SH_DESTROYER, "DESTROYER",  3};
            specs[nSpec++] = {SH_SUBMARINE, "SUBMARINE",  3};
            specs[nSpec++] = {SH_CORVETTE,  "CORVETTE",   2};
            specs[nSpec++] = {SH_GUNBOAT,   "GUNBOAT",    1};
            specs[nSpec++] = {SH_GUNBOAT,   "INTERCEPT",  1};
        } else {
            specs[nSpec++] = {SH_CARRIER,    "CARRIER",   5};
            specs[nSpec++] = {SH_BATTLESHIP, "BATTLESHIP",4};
            specs[nSpec++] = {SH_DESTROYER,  "DESTROYER", 3};
            specs[nSpec++] = {SH_SUBMARINE,  "SUBMARINE", 3};
            specs[nSpec++] = {SH_CORVETTE,   "CORVETTE",  2};
            specs[nSpec++] = {SH_GUNBOAT,    "GUNBOAT",   1};
            specs[nSpec++] = {SH_GUNBOAT,    "INTERCEPT", 1};
        }

        for (int retry = 0; retry < 80; ++retry) {
            bool occ[MAX_GRID][MAX_GRID] = {};
            outCnt = 0;
            bool okAll = true;
            for (int i = 0; i < nSpec; ++i) {
                bool placed = false;
                for (int att = 0; att < 160; ++att) {
                    bool h = (rndInt(2) == 0);
                    int maxC = h ? (gridN - specs[i].len + 1) : gridN;
                    int maxR = h ? gridN : (gridN - specs[i].len + 1);
                    int c0 = rndInt(maxC), r0 = rndInt(maxR);
                    bool ok = true;
                    for (int k = 0; k < specs[i].len && ok; ++k) {
                        int cc = h ? (c0 + k) : c0, rr = h ? r0 : (r0 + k);
                        for (int dr = -1; dr <= 1 && ok; ++dr)
                            for (int dc = -1; dc <= 1; ++dc) {
                                int nc = cc + dc, nr = rr + dr;
                                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && occ[nr][nc]) { ok = false; break; }
                            }
                    }
                    if (ok) {
                        for (int k = 0; k < specs[i].len; ++k) {
                            int cc = h ? (c0 + k) : c0, rr = h ? r0 : (r0 + k);
                            occ[rr][cc] = true;
                        }
                        outArr[outCnt++] = {i, specs[i].cls, specs[i].nm, specs[i].len, c0, r0, h, 0.0f};
                        placed = true; break;
                    }
                }
                if (!placed) { okAll = false; break; }
            }
            if (okAll) return;
        }
        outCnt = 0;
        bool fbOcc[MAX_GRID][MAX_GRID] = {};
        for (int i = 0; i < nSpec; ++i) {
            bool placed = false;
            for (int r = 0; r < gridN && !placed; ++r) {
                for (int c0 = 0; c0 <= gridN - specs[i].len && !placed; ++c0) {
                    bool ok = true;
                    for (int k = 0; k < specs[i].len; ++k) if (fbOcc[r][c0 + k]) { ok = false; break; }
                    if (ok) {
                        for (int k = 0; k < specs[i].len; ++k) fbOcc[r][c0 + k] = true;
                        outArr[outCnt++] = {i, specs[i].cls, specs[i].nm, specs[i].len, c0, r, true, 0.0f};
                        placed = true;
                    }
                }
            }
        }
    }

    void configureBiomeEcosystem() {
        const TheaterDef& th = curTheater();
        BiomeRegion reg = th.region;

        propCount = MAX_PROPS;
        for (int i = 0; i < propCount; ++i) {
            int k = 7;
            switch (reg) {
                case REG_TROPICAL:
                case REG_BARRIER_REEF: k = (i % 3 == 0) ? 1 : ((i % 3 == 1) ? 0 : 3); break;
                case REG_MEDITERRANEAN:k = (i % 3 == 0) ? 2 : ((i % 3 == 1) ? 0 : 3); break;
                case REG_ARCTIC:
                case REG_ANTARCTIC:    k = (i == 0) ? 7 : 6; break;
                case REG_VOLCANIC:     k = (i % 2 == 0) ? 4 : 6; break;
                case REG_BIOLUM:       k = (i % 3 == 0) ? 4 : 5; break;
                case REG_KELP:
                case REG_MANGROVE:     k = (i % 2 == 0) ? 10 : 0; break;
                case REG_CARIBBEAN:    k = (i == 0) ? 8 : ((i % 2 == 0) ? 1 : 3); break;
                case REG_ATLANTIS:     k = (i == 0) ? 9 : ((i % 2 == 0) ? 2 : 5); break;
                case REG_MARIANA:      k = (i % 2 == 0) ? 4 : 5; break;
                default:               k = (i % 3 == 0) ? 6 : ((i % 3 == 1) ? 0 : 7); break;
            }
            props[i] = {0.08f + rndF() * 0.84f, 0.08f + rndF() * 0.84f, k};
        }

        static const int POOLS[17][6] = {
            {14,15,13,11, 4, 0}, { 6, 6, 4,11, 0, 6}, {16,17,18, 3, 1, 9},
            { 8, 3, 7,18, 9, 2}, { 4,11,14, 0, 2,11}, {19,17,16,18, 9, 3},
            {20,21,12,18,10, 5}, {20,12,21, 5, 1, 0}, { 7, 0,21, 2,10, 9},
            {11, 4, 2, 9, 8, 0}, {19, 3, 9,18, 8, 1}, { 7,21, 8, 0, 1,10},
            {10, 3,16, 9, 1, 2}, {16,17, 3, 1,19, 9}, { 8, 7, 3, 0,12,18},
            { 4,11, 0, 2, 7, 8}, {20,12,21, 5,20,12}
        };
        for (int i = 0; i < MAX_MARINE; ++i) {
            int sp = POOLS[(int)reg][i % 6];
            marine[i] = {0.08f + rndF() * 0.84f, 0.08f + rndF() * 0.84f, rndF() * 6.28f, 0.014f + rndF() * 0.018f, sp, rndF() * 6.28f};
        }

        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            int fk = 4;
            if (reg == REG_TROPICAL || reg == REG_BARRIER_REEF || reg == REG_CARIBBEAN) fk = (i % 4 == 0) ? 5 : ((i % 4 == 1) ? 2 : ((i % 4 == 2) ? 3 : 1));
            else if (reg == REG_BIOLUM || reg == REG_MARIANA) fk = 6;
            else if (reg == REG_ARCTIC || reg == REG_ANTARCTIC || reg == REG_FJORD || reg == REG_NORTH_SEA) fk = (i % 2 == 0) ? 7 : 4;
            else fk = (i % 3 == 0) ? 0 : ((i % 3 == 1) ? 4 : 1);
            schools[i] = {0.14f + rndF() * 0.72f, 0.14f + rndF() * 0.72f, rndF() * 6.28f, 0.024f + rndF() * 0.010f, fk, rndF() * 6.28f};
        }

        for (int i = 0; i < MAX_CRABS; ++i) {
            int ck = 0;
            if (reg == REG_ARCTIC || reg == REG_ANTARCTIC) ck = -1;
            else if (reg == REG_BIOLUM || reg == REG_MARIANA || reg == REG_ATLANTIS) ck = 2;
            else if (reg == REG_FJORD || reg == REG_KELP || reg == REG_NORTH_SEA) ck = 1;
            else ck = i & 1;
            crabs[i] = {0.14f + rndF() * 0.72f, 0.14f + rndF() * 0.72f, rndF() * 6.28f, 0.009f, ck};
        }

        for (int i = 0; i < MAX_BIRDS; ++i) {
            int bk = 0;
            if (reg == REG_TROPICAL || reg == REG_MANGROVE || reg == REG_CARIBBEAN || reg == REG_BARRIER_REEF) bk = (i & 1) ? 2 : 1;
            else if (reg == REG_ANTARCTIC || reg == REG_VOLCANIC || reg == REG_BIOLUM || reg == REG_MARIANA) bk = 3;
            else if (reg == REG_ARCTIC || reg == REG_FJORD || reg == REG_ATLANTIC || reg == REG_NORTH_SEA) bk = (i & 1) ? 0 : 3;
            birds[i] = {rndF(), rndF(), rndF() * 6.28f, 0.044f + rndF() * 0.020f, rndF() * 6.28f, bk};
        }

        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            dolphins[i] = {0.20f + i * 0.45f, 0.25f + i * 0.45f, rndF() * 6.28f, 0.036f, -1.0f, 2.5f + i * 3.5f};
        }

        int vk = 0;
        if (reg == REG_ARCTIC || reg == REG_ANTARCTIC) vk = 1;
        else if (reg == REG_CARIBBEAN || reg == REG_ATLANTIS) vk = 4;
        else if (reg == REG_TROPICAL || reg == REG_BARRIER_REEF || reg == REG_MANGROVE) vk = 2;
        else if (reg == REG_NORTH_SEA || reg == REG_ATLANTIC || reg == REG_FJORD) vk = 3;
        vessel = {0.15f, 0.88f, 0.0f, 0, vk};
        heli = {0.82f, 0.18f, 2.2f, 0};
    }

    void tryRotatePlayerShip(int c, int r) {
        if (shotsFired > 0 || status != 0) return;
        int idx = -1;
        for (int i = 0; i < playerShipCount; ++i) if (shipContains(playerShips[i], c, r)) { idx = i; break; }
        if (idx < 0) return;
        Ship& s = playerShips[idx];
        if (s.len <= 1) { s.horiz = !s.horiz; playSynth(fbCrate, sizeof(fbCrate), 11025, 70); return; }

        bool occ[MAX_GRID][MAX_GRID] = {};
        for (int i = 0; i < playerShipCount; ++i) {
            if (i == idx) continue;
            for (int k = 0; k < playerShips[i].len; ++k) {
                int sc = playerShips[i].horiz ? (playerShips[i].c0 + k) : playerShips[i].c0;
                int sr = playerShips[i].horiz ? playerShips[i].r0 : (playerShips[i].r0 + k);
                occ[sr][sc] = true;
            }
        }
        bool nh = !s.horiz;
        int nc0 = s.c0, nr0 = s.r0;
        if (nh && nc0 + s.len > gridN) nc0 = gridN - s.len;
        if (!nh && nr0 + s.len > gridN) nr0 = gridN - s.len;
        bool ok = true;
        for (int k = 0; k < s.len && ok; ++k) {
            int cc = nh ? (nc0 + k) : nc0, rr = nh ? nr0 : (nr0 + k);
            for (int dr = -1; dr <= 1 && ok; ++dr)
                for (int dc = -1; dc <= 1; ++dc) {
                    int tc = cc + dc, tr = rr + dr;
                    if (tc >= 0 && tc < gridN && tr >= 0 && tr < gridN && occ[tr][tc]) { ok = false; break; }
                }
        }
        if (ok) { s.c0 = nc0; s.r0 = nr0; s.horiz = nh; playSynth(fbCrate, sizeof(fbCrate), 11025, 75); setTicker("SHIP ROTATED!"); }
    }

    void spawnFx(bool onPlayer, int kind, float gx, float gy, float scale = 1.0f, bool enemyTint = false) {
        for (int i = 0; i < MAX_FX; ++i) {
            if (!fx[i].active) { fx[i] = {true, onPlayer, kind, gx, gy, 0.0f, scale, enemyTint}; return; }
        }
    }

    void initStage(int newStage, bool persistSave = true) {
        stage = (newStage < 1) ? 1 : (newStage > 100 ? 100 : newStage);
        theaterIdx = theaterOrder[(stage - 1) % MAX_THEATERS];
        gridN = gridForStage(stage);
        std::memset(enemyFog, 0, sizeof(enemyFog));
        std::memset(playerHits, 0, sizeof(playerHits));
        std::memset(missiles, 0, sizeof(missiles));
        std::memset(torps, 0, sizeof(torps));
        std::memset(jets, 0, sizeof(jets));
        std::memset(fx, 0, sizeof(fx));
        sat = {false, false, false, 0.0f};

        placeFleet(enemyShips, enemyShipCount);
        placeFleet(playerShips, playerShipCount);
        configureBiomeEcosystem();

        featureCount = 0;
        int minesToPlace = (stage >= 30) ? (2 + (stage % 2)) : 0;
        int cratesToPlace = (stage >= 55) ? 1 : 0;
        for (int tries = 0; tries < 100 && (minesToPlace > 0 || cratesToPlace > 0) && featureCount < MAX_FEATURES; ++tries) {
            int c = rndInt(gridN), r = rndInt(gridN);
            bool busy = false;
            for (int i = 0; i < enemyShipCount; ++i) if (shipContains(enemyShips[i], c, r)) busy = true;
            for (int i = 0; i < featureCount; ++i) if (features[i].c == c && features[i].r == r) busy = true;
            if (busy) continue;
            if (minesToPlace > 0) { features[featureCount++] = {c, r, 0, false, false, 99}; minesToPlace--; }
            else if (cratesToPlace > 0) { features[featureCount++] = {c, r, 1, false, true, 7}; cratesToPlace--; }
        }

        charges[W_CANNON]  = 99;
        charges[W_SONAR]   = hasSonarUnlocked()     ? 1 : 0;
        charges[W_TORPEDO] = hasTorpedoUnlocked()   ? 1 : 0;
        charges[W_SALVO]   = hasSalvoUnlocked()     ? 1 : 0;
        charges[W_JETS]    = hasJetsUnlocked()      ? 1 : 0;
        charges[W_SAT]     = hasSatelliteUnlocked() ? 1 : 0;
        activeWeapon = W_CANNON;

        enemyCharges[W_CANNON]  = 99;
        enemyCharges[W_SONAR]   = (stage >= 76) ? 2 : ((stage >= 60) ? 1 : 0);
        enemyCharges[W_TORPEDO] = (stage >= 80) ? 2 : ((stage >= 64) ? 1 : 0);
        enemyCharges[W_SALVO]   = (stage >= 84) ? 2 : ((stage >= 68) ? 1 : 0);
        enemyCharges[W_JETS]    = (stage >= 88) ? 2 : ((stage >= 72) ? 1 : 0);
        enemyCharges[W_SAT]     = (stage >= 76) ? 1 : 0;
        enemySpecialCd = 1;

        showPlayerOnBot = false; autoReturnEnemy = false; playerTurn = true;
        status = 0; statusLockFrames = 0; enemyDelayFrames = 0; returnDelayFrames = 0;
        cursorC = gridN / 2; cursorR = gridN / 2;
        hitStreak = 0; turnHits = 0; enemyTurnNum = 0;
        shotsFired = 0; totalHits = 0; score = 0;
        alertFlash = 0.0f; shakeMag = 0.0f;

        for (int i = 0; i < MAX_DROPS; ++i) drops[i] = {rndF(), rndF(), 0.28f + rndF() * 0.35f};

        if (!gNitroOk) {
            setTicker("NITROFS NOT LOADED - RUNNING FALLBACK MODE");
        } else {
            switch (stage) {
                case 10: setTicker("NEW CLASS: 1-CELL ATTACK GUNBOATS DEPLOYED!"); break;
                case 30: setTicker("CAUTION: HIDDEN SEA MINES ACTIVE NOW!"); break;
                case 50: setTicker("UNLOCKED: TACTICAL SONAR 3X3 ONLINE!"); break;
                case 54: setTicker("UNLOCKED: UNDERWATER TORPEDO ONLINE!"); break;
                case 55: setTicker("SUPPLY CRATES ACTIVE: HIT FOR REPAIR/GEAR!"); break;
                case 58: setTicker("UNLOCKED: 5-MISSILE CROSS SALVO ONLINE!"); break;
                case 60: setTicker("WARNING: ENEMY ARMADA UNLOCKED SMART WEAPONS!"); break;
                case 62: setTicker("UNLOCKED: TWIN FIGHTER JETS ONLINE!"); break;
                case 66: setTicker("UNLOCKED: ORBITAL SPY SATELLITE ONLINE!"); break;
                default: setTicker("CRIMSON ARMADA DEPLOYED - STRIKE SMART!"); break;
            }
        }
        if (persistSave) saveProgress(stage, gBestScore, gAudioOn);
        playRadioCat(RC_START, 2, 118);
    }

    bool hasActiveProjectiles() const {
        for (int i = 0; i < MAX_MISSILES; ++i) if (missiles[i].active) return true;
        for (int i = 0; i < MAX_TORPS; ++i) if (torps[i].active) return true;
        for (int i = 0; i < MAX_JETS; ++i) if (jets[i].active) return true;
        if (sat.active) return true;
        return false;
    }

    void spawnMissile(float sx, float sy, int tc, int tr, bool enemy, bool salvo) {
        for (int i = 0; i < MAX_MISSILES; ++i) {
            if (!missiles[i].active) {
                missiles[i] = {true, enemy, salvo, sx, sy, tc + 0.5f, tr + 0.5f, tc, tr, 0.0f, salvo ? 0.62f : 0.52f};
                spawnFx(enemy, 3, sx, sy, 1.0f, enemy);
                return;
            }
        }
    }

    void resolvePlayerImpacts(const int* cols, const int* rows, int count, bool fromSpecial, bool suppressMissSplashes = false, bool suppressTurnEnd = false) {
        int qC[MAX_GRID * MAX_GRID], qR[MAX_GRID * MAX_GRID];
        bool vis[MAX_GRID][MAX_GRID] = {};
        int qHead = 0, qTail = 0;
        for (int i = 0; i < count; ++i)
            if (cols[i] >= 0 && cols[i] < gridN && rows[i] >= 0 && rows[i] < gridN) { qC[qTail] = cols[i]; qR[qTail] = rows[i]; qTail++; }

        for (int i = 0; i < featureCount; ++i)
            if (!features[i].triggered && features[i].kind == 1 && --features[i].turnsLeft <= 0) features[i].triggered = true;

        bool anyHit = false, anyMine = false, anyCrate = false, repairedHull = false;
        const Ship* sunkShip = nullptr;

        while (qHead < qTail) {
            int tc = qC[qHead], tr = qR[qHead]; qHead++;
            if (vis[tr][tc]) continue;
            vis[tr][tc] = true;

            for (int f = 0; f < featureCount; ++f) {
                if (!features[f].triggered && features[f].c == tc && features[f].r == tr) {
                    features[f].triggered = true;
                    if (features[f].kind == 0) {
                        anyMine = true;
                        spawnFx(false, 0, tc + 0.5f, tr + 0.5f, 1.5f);
                        for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                            int nc = tc + dc, nr = tr + dr;
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && !vis[nr][nc]) { qC[qTail] = nc; qR[qTail] = nr; qTail++; }
                        }
                    } else {
                        anyCrate = true;
                        score += 300; if (score > gBestScore) gBestScore = score;
                        playSynth(fbCrate, sizeof(fbCrate), 11025, 110);
                        bool repaired = false;
                        if (rndInt(2) == 0) {
                            for (int s = 0; s < playerShipCount && !repaired; ++s) {
                                if (isShipSunk(playerShips[s], playerHits)) continue;
                                for (int k = 0; k < playerShips[s].len; ++k) {
                                    int pc = playerShips[s].horiz ? (playerShips[s].c0 + k) : playerShips[s].c0;
                                    int pr = playerShips[s].horiz ? playerShips[s].r0 : (playerShips[s].r0 + k);
                                    if (playerHits[pr][pc] == 2) { playerHits[pr][pc] = 0; repaired = true; repairedHull = true; break; }
                                }
                            }
                        }
                        if (!repaired) {
                            int unlocked[5], uCnt = 0;
                            for (int w = 1; w <= 5; ++w) if (weaponUnlocked(w)) unlocked[uCnt++] = w;
                            if (uCnt > 0) {
                                int wp = unlocked[rndInt(uCnt)];
                                if (charges[wp] < 2) charges[wp]++;
                            }
                        }
                    }
                }
            }

            int hitIdx = -1;
            for (int s = 0; s < enemyShipCount; ++s) if (shipContains(enemyShips[s], tc, tr)) { hitIdx = s; break; }
            if (hitIdx >= 0) {
                if (enemyFog[tr][tc] != 2) totalHits++;
                enemyFog[tr][tc] = 2;
                anyHit = true;
                bool sunk = isShipSunk(enemyShips[hitIdx], enemyFog);
                if (sunk) {
                    sunkShip = &enemyShips[hitIdx];
                    if (enemyShips[hitIdx].sinkAnim == 0.0f) enemyShips[hitIdx].sinkAnim = 0.01f;
                }
                score += (sunk ? 250 : 100) * (1 + (hitStreak < 3 ? hitStreak : 3)); if (score > gBestScore) gBestScore = score;
                spawnFx(false, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.5f : 1.05f);
                shakeMag = sunk ? 5.5f : 3.0f;
            } else {
                if (enemyFog[tr][tc] != 2) enemyFog[tr][tc] = 1;
                if (!suppressMissSplashes) spawnFx(false, 1, tc + 0.5f, tr + 0.5f, 1.0f);
            }
        }

        bool allDead = true;
        for (int s = 0; s < enemyShipCount; ++s) if (!isShipSunk(enemyShips[s], enemyFog)) { allDead = false; break; }
        if (allDead) {
            status = 1;
            statusLockFrames = 75; // 1.25s grace period so rapid tapping never accidentally skips a stage!
            enemyDelayFrames = 0;
            returnDelayFrames = 0;
            score = ((score > 300) ? score : 300) + stage * 30;
            if (score > gBestScore) gBestScore = score;
            int nextSt = (stage < 100) ? (stage + 1) : 100;
            saveProgress(nextSt, gBestScore, gAudioOn);
            playSfxId(SFX_ENV_VICTORY_FANFARE, 118);
            playRadioCat(RC_SUNK, 4, 124);
            setTicker(gFatOk ? "VICTORY! PROGRESS AUTO-SAVED!" : "VICTORY! SECTOR CLEARED!");
            return;
        }

        if (anyHit || anyMine || anyCrate) {
            if (anyHit) {
                hitStreak++; turnHits++;
                if (hitStreak == 4 && hasSalvoUnlocked() && charges[W_SALVO] < 2) charges[W_SALVO]++;
                else if ((hitStreak == 5 || (sunkShip && sunkShip->len >= 4)) && hasJetsUnlocked() && charges[W_JETS] < 2) charges[W_JETS]++;
                else if (hitStreak >= 6 && (hitStreak % 2 == 0) && hasSatelliteUnlocked() && charges[W_SAT] < 2) charges[W_SAT]++;
                else if (sunkShip && hasTorpedoUnlocked() && charges[W_TORPEDO] < 2) charges[W_TORPEDO]++;
                else if ((hitStreak % 3 == 0) && hasSonarUnlocked() && charges[W_SONAR] < 2) charges[W_SONAR]++;
            }
            if (sunkShip || anyMine) {
                playSynth(fbHit, sizeof(fbHit), 9500, 118);
                playSfxId(SFX_ENV_SINKING_HULL_GROAN, 112);
                if (anyMine) playRadioCat(RC_MINE, 3, 124);
                else {
                    SfxId pref = SFX_NONE;
                    if (sunkShip->cls == SH_SUBMARINE) pref = SFX_RADIO_SUNK_03;
                    else if (sunkShip->cls == SH_CARRIER || sunkShip->cls == SH_BATTLESHIP) pref = SFX_RADIO_SUNK_04;
                    playRadioCat(RC_SUNK, 3, 124, pref);
                }
            } else if (anyHit) {
                playSynth(fbHit, sizeof(fbHit), 11025, 114);
                playRadioCat(hitStreak >= 2 ? RC_STREAK : RC_HIT, 2, 120);
            } else if (anyCrate) {
                playRadioCat(RC_CRATE, 2, 118);
            }

            if (suppressTurnEnd) {
                if (sunkShip) { char buf[56]; std::snprintf(buf, sizeof(buf), "AIRSTRIKE SUNK %s!", sunkShip->name); setTicker(buf); }
            } else if (anyMine) {
                setTicker("MINE DETONATED 3X3! ENEMY RETURNS FIRE!");
                startEnemyTurn();
            } else if (fromSpecial) {
                setTicker(repairedHull ? "CRATE REPAIRED HULL! ENEMY TURN..." : "STRIKE COMPLETE! ENEMY TURN...");
                startEnemyTurn();
            } else if (anyHit && turnHits < 2) {
                char buf[56];
                if (sunkShip) std::snprintf(buf, sizeof(buf), "SUNK %s! +1 BONUS SHOT", sunkShip->name);
                else std::snprintf(buf, sizeof(buf), "DIRECT HIT! STREAK X%d - 1 BONUS SHOT", hitStreak);
                setTicker(buf);
            } else {
                setTicker(anyCrate && !anyHit ? (repairedHull ? "HULL REPAIRED! ENEMY TURN..." : "CRATE LOOT! ENEMY TURN...") : "DOUBLE HIT! ENEMY RETURNING FIRE...");
                startEnemyTurn();
            }
        } else {
            if (!suppressTurnEnd) {
                hitStreak = 0; turnHits = 0;
                playSfxId(SFX_ENV_PREDATION_SPLASH, 102);
                if (rndInt(100) < 44) playRadioCat(RC_MISS, 2, 108);
                setTicker("SPLASH! ENEMY RETURNING FIRE...");
                startEnemyTurn();
            } else {
                playSfxId(SFX_ENV_PREDATION_SPLASH, 92);
            }
        }
    }

    void resolveEnemyImpacts(const int* cols, const int* rows, int count, bool finishTurn, bool suppressMiss = false) {
        alertFlash = 1.0f;
        bool anyHit = false;
        const Ship* hitShip = nullptr;
        const Ship* sunkShip = nullptr;
        for (int i = 0; i < count; ++i) {
            int tc = cols[i], tr = rows[i];
            if (tc < 0 || tc >= gridN || tr < 0 || tr >= gridN) continue;
            int hitIdx = -1;
            for (int s = 0; s < playerShipCount; ++s) if (shipContains(playerShips[s], tc, tr)) { hitIdx = s; break; }
            if (hitIdx >= 0) {
                playerHits[tr][tc] = 2;
                anyHit = true;
                hitShip = &playerShips[hitIdx];
                bool sunk = isShipSunk(playerShips[hitIdx], playerHits);
                if (sunk) {
                    sunkShip = &playerShips[hitIdx];
                    if (playerShips[hitIdx].sinkAnim == 0.0f) playerShips[hitIdx].sinkAnim = 0.01f;
                }
                spawnFx(true, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.5f : 1.05f);
                shakeMag = sunk ? 5.5f : 3.2f;
            } else {
                if (playerHits[tr][tc] == 0 || playerHits[tr][tc] == 3) playerHits[tr][tc] = 1;
                if (!suppressMiss) spawnFx(true, 1, tc + 0.5f, tr + 0.5f, 1.0f);
            }
        }
        if (anyHit) {
            playSynth(fbHit, sizeof(fbHit), sunkShip ? 9000 : 10800, 118);
            if (sunkShip) {
                playSfxId(SFX_ENV_SINKING_HULL_GROAN, 114);
                SfxId pref = SFX_NONE;
                if (sunkShip->cls == SH_SUBMARINE) pref = SFX_RADIO_PANIC_SUNK_03;
                else if (sunkShip->cls == SH_CARRIER || sunkShip->cls == SH_BATTLESHIP) pref = SFX_RADIO_PANIC_SUNK_04;
                playRadioCat(RC_PANIC_SUNK, 4, 126, pref);
            } else {
                SfxId pref = SFX_NONE;
                if (hitShip && hitShip->cls == SH_CARRIER && rndInt(100) < 45) pref = SFX_RADIO_PANIC_HIT_05;
                else if (hitShip && hitShip->cls == SH_SUBMARINE && rndInt(100) < 45) pref = SFX_RADIO_PANIC_HIT_06;
                playRadioCat(RC_PANIC_HIT, 3, 124, pref);
            }
            setTicker(sunkShip ? "MAYDAY! ENEMY SUNK YOUR WARSHIP!" : "WARNING! YOUR FLEET TOOK A HIT!");
            bool allLost = true;
            for (int s = 0; s < playerShipCount; ++s) if (!isShipSunk(playerShips[s], playerHits)) { allLost = false; break; }
            if (allLost) {
                status = 2;
                statusLockFrames = 75;
                enemyDelayFrames = 0;
                returnDelayFrames = 0;
                if (score > gBestScore) gBestScore = score;
                saveProgress(stage, gBestScore, gAudioOn);
                playSfxId(SFX_ENV_DEFEAT_HORN, 118);
                setTicker("DEFEAT! FLEET DESTROYED!");
                return;
            }
        } else {
            playSfxId(SFX_ENV_PREDATION_SPLASH, 92);
            setTicker("ENEMY MISSED! YOUR TURN TO FIRE");
        }
        if (finishTurn) {
            turnHits = 0;
            if (autoReturnEnemy) returnDelayFrames = 38;
            else playerTurn = true;
        }
    }

    void startEnemyTurn() { playerTurn = false; enemyDelayFrames = 26; }

    void executeEnemyTurn() {
        if (status != 0) return;
        enemyTurnNum++;
        if (enemySpecialCd > 0) enemySpecialCd--;

        int shotCnt = 1;
        if (stage >= 10 && (enemyTurnNum % 5 == 0)) shotCnt = 3;
        else if (stage >= 7 && (enemyTurnNum % 2 == 0)) shotCnt = 2;
        else if (stage >= 3 && (enemyTurnNum % 3 == 0)) shotCnt = 2;

        bool forbidden[MAX_GRID][MAX_GRID] = {};
        bool sunkCell[MAX_GRID][MAX_GRID] = {};
        int remLens[MAX_SHIPS], remCnt = 0, minRemLen = 9;

        for (int s = 0; s < playerShipCount; ++s) {
            if (isShipSunk(playerShips[s], playerHits)) {
                for (int k = 0; k < playerShips[s].len; ++k) {
                    int sc = playerShips[s].horiz ? (playerShips[s].c0 + k) : playerShips[s].c0;
                    int sr = playerShips[s].horiz ? playerShips[s].r0 : (playerShips[s].r0 + k);
                    sunkCell[sr][sc] = true;
                    for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                        int nc = sc + dc, nr = sr + dr;
                        if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN) forbidden[nr][nc] = true;
                    }
                }
            } else {
                remLens[remCnt++] = playerShips[s].len;
                if (playerShips[s].len < minRemLen) minRemLen = playerShips[s].len;
            }
        }
        if (minRemLen > 5) minRemLen = 1;
        for (int r = 0; r < gridN; ++r)
            for (int c = 0; c < gridN; ++c)
                if (playerHits[r][c] == 1) forbidden[r][c] = true;

        int heat[MAX_GRID][MAX_GRID] = {};
        int activeHits = 0, lockedCnt = 0;
        for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
            if (playerHits[r][c] == 2 && !sunkCell[r][c]) activeHits++;
            else if (playerHits[r][c] == 3) lockedCnt++;
        }

        for (int li = 0; li < remCnt; ++li) {
            int len = remLens[li];
            for (int r = 0; r < gridN; ++r) for (int c0 = 0; c0 <= gridN - len; ++c0) {
                bool ok = true; int ho = 0, lo = 0;
                for (int k = 0; k < len; ++k) {
                    if (forbidden[r][c0 + k]) { ok = false; break; }
                    if (playerHits[r][c0 + k] == 2) ho++;
                    else if (playerHits[r][c0 + k] == 3) lo++;
                }
                if (ok) {
                    int w = 1 + ho * 18 + lo * 24;
                    for (int k = 0; k < len; ++k)
                        if (playerHits[r][c0 + k] == 0 || playerHits[r][c0 + k] == 3) heat[r][c0 + k] += w;
                }
            }
            if (len <= 1) continue;
            for (int c = 0; c < gridN; ++c) for (int r0 = 0; r0 <= gridN - len; ++r0) {
                bool ok = true; int ho = 0, lo = 0;
                for (int k = 0; k < len; ++k) {
                    if (forbidden[r0 + k][c]) { ok = false; break; }
                    if (playerHits[r0 + k][c] == 2) ho++;
                    else if (playerHits[r0 + k][c] == 3) lo++;
                }
                if (ok) {
                    int w = 1 + ho * 18 + lo * 24;
                    for (int k = 0; k < len; ++k)
                        if (playerHits[r0 + k][c] == 0 || playerHits[r0 + k][c] == 3) heat[r0 + k][c] += w;
                }
            }
        }
        for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
            if (forbidden[r][c]) heat[r][c] = 0;
            else {
                if (playerHits[r][c] == 3) heat[r][c] += 220;
                if (activeHits == 0 && minRemLen >= 2 && ((c + r) % minRemLen) == 0) heat[r][c] += 4;
            }
        }

        if (enemySpecialCd <= 0 && stage >= 60 && enemyTurnNum >= 2) {
            float wChance = 0.36f + fminf(0.32f, (stage - 60) * 0.025f);
            if (rndF() < wChance) {
                auto showFleetForEnemySpecial = [&]() {
                    enemySpecialCd = 2;
                    playRadioCat(RC_ALERT, 3, 122);
                    if (!showPlayerOnBot) { autoReturnEnemy = true; showPlayerOnBot = true; }
                    alertFlash = 1.0f;
                };
                if (enemyCharges[W_SAT] > 0 && activeHits == 0 && lockedCnt == 0 && enemyTurnNum >= 3) {
                    enemyCharges[W_SAT]--; showFleetForEnemySpecial();
                    sat = {true, true, false, 0.0f};
                    playSfxId(SFX_ENV_UNDERWATER_SONAR_ECHO, 114);
                    setTicker("WARNING! ENEMY SATELLITE SCANNING FLEET!");
                    return;
                }
                if (enemyCharges[W_SONAR] > 0 && activeHits == 0 && lockedCnt == 0) {
                    int bc = gridN / 2, br = gridN / 2, bsum = -1;
                    for (int r = 1; r < gridN - 1; ++r) for (int c = 1; c < gridN - 1; ++c) {
                        int sm = 0, unk = 0;
                        for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                            if (playerHits[r + dr][c + dc] == 0 && !forbidden[r + dr][c + dc]) { sm += heat[r + dr][c + dc] + 1; unk++; }
                        }
                        if (unk >= 4 && sm > bsum) { bsum = sm; bc = c; br = r; }
                    }
                    if (bsum > 0) {
                        enemyCharges[W_SONAR]--; showFleetForEnemySpecial();
                        spawnFx(true, 2, bc + 0.5f, br + 0.5f, 1.3f, true);
                        playSfxId(SFX_ENV_UNDERWATER_SONAR_ECHO, 110);
                        for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                            int nc = bc + dc, nr = br + dr;
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && playerHits[nr][nc] == 0) {
                                bool hasS = false;
                                for (int s = 0; s < playerShipCount; ++s) if (shipContains(playerShips[s], nc, nr)) hasS = true;
                                playerHits[nr][nc] = hasS ? 3 : 1;
                            }
                        }
                        setTicker("ALERT! ENEMY SONAR SCANNED YOUR FLEET!");
                        turnHits = 0; returnDelayFrames = 45;
                        return;
                    }
                }
                if (enemyCharges[W_JETS] > 0) {
                    int br = -1, bsc = 0;
                    for (int r = 0; r < gridN; ++r) {
                        int sm = 0, cnt = 0;
                        for (int c = 0; c < gridN; ++c) if ((playerHits[r][c] == 0 || playerHits[r][c] == 3) && !forbidden[r][c]) { sm += heat[r][c]; cnt++; }
                        if (cnt >= 2 && sm > bsc) { bsc = sm; br = r; }
                    }
                    if (br >= 0) {
                        enemyCharges[W_JETS]--; showFleetForEnemySpecial();
                        JetFlight jf = {true, true, br, {}, 0, 0.0f};
                        for (int c = gridN - 1; c >= 0 && jf.pendingCount < 4; --c)
                            if ((playerHits[br][c] == 0 || playerHits[br][c] == 3) && !forbidden[br][c]) jf.pendingCols[jf.pendingCount++] = c;
                        jets[0] = jf;
                        playSfxId(SFX_ENV_DISTANT_JET_FLYOVER, 116);
                        setTicker("AIR RAID! ENEMY STEALTH JETS INBOUND!");
                        return;
                    }
                }
                if (enemyCharges[W_SALVO] > 0) {
                    int bc = -1, br = -1, bsc = 0;
                    const int dcs[5] = {0, -1, 1, 0, 0}, drs[5] = {0, 0, 0, -1, 1};
                    for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
                        int sm = 0, cnt = 0;
                        for (int k = 0; k < 5; ++k) {
                            int nc = c + dcs[k], nr = r + drs[k];
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (playerHits[nr][nc] == 0 || playerHits[nr][nc] == 3) && !forbidden[nr][nc]) {
                                sm += heat[nr][nc]; cnt++;
                            }
                        }
                        if (cnt >= 3 && sm > bsc) { bsc = sm; bc = c; br = r; }
                    }
                    if (bc >= 0) {
                        enemyCharges[W_SALVO]--; showFleetForEnemySpecial();
                        int launched = 0;
                        for (int k = 0; k < 5; ++k) {
                            int nc = bc + dcs[k], nr = br + drs[k];
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (playerHits[nr][nc] == 0 || playerHits[nr][nc] == 3) && !forbidden[nr][nc]) {
                                spawnMissile(gridN * (0.18f + launched * 0.16f), -0.58f, nc, nr, true, true);
                                launched++;
                            }
                        }
                        playSynth(fbCannon, sizeof(fbCannon), 9800, 112);
                        setTicker("INCOMING! ENEMY 5-ROCKET CROSS SALVO!");
                        return;
                    }
                }
                if (enemyCharges[W_TORPEDO] > 0) {
                    int bc = -1, bsc = 0;
                    for (int c = 0; c < gridN; ++c) {
                        int sm = 0, cnt = 0;
                        for (int r = 0; r < gridN; ++r) if ((playerHits[r][c] == 0 || playerHits[r][c] == 3) && !forbidden[r][c]) { sm += heat[r][c]; cnt++; }
                        if (cnt >= 2 && sm > bsc) { bsc = sm; bc = c; }
                    }
                    if (bc >= 0) {
                        enemyCharges[W_TORPEDO]--; showFleetForEnemySpecial();
                        int hitRow = -1;
                        for (int r = 0; r < gridN; ++r) {
                            if (playerHits[r][bc] != 2)
                                for (int s = 0; s < playerShipCount; ++s) if (shipContains(playerShips[s], bc, r)) { hitRow = r; break; }
                            if (hitRow >= 0) break;
                        }
                        torps[0] = {true, true, bc, -0.25f, (hitRow >= 0) ? hitRow : (gridN - 1), (hitRow >= 0)};
                        playSynth(fbTorp, sizeof(fbTorp), 9600, 112);
                        setTicker("ALERT! ENEMY TORPEDO INBOUND!");
                        return;
                    }
                }
            }
        }

        float optimalProb = 0.72f + fminf(0.26f, (stage - 1) * 0.032f);
        bool picked[MAX_GRID][MAX_GRID] = {};
        int launched = 0;
        for (int sh = 0; sh < shotCnt; ++sh) {
            int maxV = -1;
            for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
                if (!picked[r][c] && (playerHits[r][c] == 0 || playerHits[r][c] == 3) && heat[r][c] > maxV) maxV = heat[r][c];
            }
            bool useSmart = (rndF() < optimalProb) && (maxV > 0);
            int thresh = (stage >= 6) ? (maxV * 94) / 100 : (maxV * 85) / 100;
            int bc = -1, br = -1, ties = 0;
            for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
                if (picked[r][c] || (playerHits[r][c] != 0 && playerHits[r][c] != 3)) continue;
                bool okBand = useSmart ? (heat[r][c] >= thresh) : (!forbidden[r][c]);
                if (okBand && rndInt(++ties) == 0) { bc = c; br = r; }
            }
            if (bc < 0) {
                for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
                    if (!picked[r][c] && (playerHits[r][c] == 0 || playerHits[r][c] == 3) && rndInt(++ties) == 0) { bc = c; br = r; }
                }
            }
            if (bc >= 0) {
                picked[br][bc] = true;
                spawnMissile(gridN * (0.30f + sh * 0.22f), -0.55f, bc, br, true, shotCnt > 1);
                launched++;
            }
        }
        if (launched > 0) {
            playSynth(fbCannon, sizeof(fbCannon), 10200, 96);
            if (shotCnt > 1) {
                playRadioCat(RC_ALERT, 2, 118);
                char buf[56]; std::snprintf(buf, sizeof(buf), "WARNING! ENEMY %d-MISSILE BARRAGE!", shotCnt);
                setTicker(buf);
            }
            alertFlash = 0.85f;
        } else {
            playerTurn = true;
        }
    }

    void fireAtCell(int c, int r) {
        if (status != 0) { if (statusLockFrames <= 0) initStage(status == 1 ? stage + 1 : stage); return; }
        if (showPlayerOnBot) { tryRotatePlayerShip(c, r); return; }
        if (!playerTurn || hasActiveProjectiles()) return;
        if (c < 0 || c >= gridN || r < 0 || r >= gridN) return;

        if (activeWeapon == W_SONAR && charges[W_SONAR] > 0) {
            charges[W_SONAR]--; activeWeapon = W_CANNON;
            spawnFx(false, 2, c + 0.5f, r + 0.5f, 1.35f);
            playSynth(fbSonar, sizeof(fbSonar), 11025, 110);
            playSfxId(SFX_ENV_UNDERWATER_SONAR_ECHO, 108);
            playRadioCat(RC_RECON, 2, 118, SFX_RADIO_RECON_01);
            int found = 0;
            for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                int nc = c + dc, nr = r + dr;
                if (nc < 0 || nc >= gridN || nr < 0 || nr >= gridN) continue;
                for (int f = 0; f < featureCount; ++f)
                    if (!features[f].triggered && features[f].c == nc && features[f].r == nr) features[f].revealed = true;
                if (enemyFog[nr][nc] == 0) {
                    bool hasS = false;
                    for (int s = 0; s < enemyShipCount; ++s) if (shipContains(enemyShips[s], nc, nr)) hasS = true;
                    enemyFog[nr][nc] = hasS ? 3 : 1;
                    if (hasS) found++;
                }
            }
            char buf[56]; std::snprintf(buf, sizeof(buf), "SONAR: %d CONTACTS & MINES REVEALED!", found);
            setTicker(buf);
            return;
        }
        if (activeWeapon == W_TORPEDO && charges[W_TORPEDO] > 0) {
            charges[W_TORPEDO]--; activeWeapon = W_CANNON; shotsFired++;
            int hitRow = -1;
            for (int rr = gridN - 1; rr >= 0; --rr) {
                if (enemyFog[rr][c] != 2)
                    for (int s = 0; s < enemyShipCount; ++s) if (shipContains(enemyShips[s], c, rr)) { hitRow = rr; break; }
                if (hitRow >= 0) break;
            }
            torps[0] = {true, false, c, (float)gridN, (hitRow >= 0) ? hitRow : 0, (hitRow >= 0)};
            playSynth(fbTorp, sizeof(fbTorp), 11025, 114);
            playRadioCat(RC_TORP, 2, 118);
            char buf[56]; std::snprintf(buf, sizeof(buf), "TORPEDO AWAY IN COLUMN %c!", 'A' + c);
            setTicker(buf);
            return;
        }
        if (activeWeapon == W_SALVO && charges[W_SALVO] > 0) {
            const int dcs[5] = {0, -1, 1, 0, 0}, drs[5] = {0, 0, 0, -1, 1};
            int cnt = 0;
            for (int k = 0; k < 5; ++k) {
                int nc = c + dcs[k], nr = r + drs[k];
                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (enemyFog[nr][nc] == 0 || enemyFog[nr][nc] == 3)) {
                    spawnMissile(gridN * (0.22f + cnt * 0.14f), gridN + 0.58f, nc, nr, false, true);
                    cnt++;
                }
            }
            if (cnt > 0) {
                charges[W_SALVO]--; activeWeapon = W_CANNON; shotsFired++;
                playSynth(fbCannon, sizeof(fbCannon), 11800, 115);
                playRadioCat(RC_SALVO, 2, 120);
                setTicker("5-ROCKET CROSS SALVO LAUNCHED!");
            }
            return;
        }
        if (activeWeapon == W_JETS && charges[W_JETS] > 0) {
            JetFlight jf = {true, false, r, {}, 0, 0.0f};
            for (int cc = 0; cc < gridN && jf.pendingCount < 4; ++cc)
                if (enemyFog[r][cc] == 0 || enemyFog[r][cc] == 3) jf.pendingCols[jf.pendingCount++] = cc;
            if (jf.pendingCount > 0) {
                charges[W_JETS]--; activeWeapon = W_CANNON; shotsFired++;
                jets[0] = jf;
                playSfxId(SFX_ENV_DISTANT_JET_FLYOVER, 118);
                playRadioCat(RC_JETS, 2, 120);
                char buf[56]; std::snprintf(buf, sizeof(buf), "FIGHTER JETS INBOUND ON ROW %d!", r + 1);
                setTicker(buf);
            }
            return;
        }

        if (enemyFog[r][c] == 1 || enemyFog[r][c] == 2) return;
        shotsFired++;
        playSynth(fbCannon, sizeof(fbCannon), 11025, 105);
        if (rndInt(100) < 38) playRadioCat(RC_LAUNCH, 1, 108);
        spawnMissile(gridN * 0.5f, gridN + 0.56f, c, r, false, false);
    }

    void triggerSatellite() {
        if (status != 0 || !playerTurn || charges[W_SAT] <= 0 || sat.active) return;
        charges[W_SAT]--; activeWeapon = W_CANNON; showPlayerOnBot = false;
        sat = {true, false, false, 0.0f};
        playSynth(fbSonar, sizeof(fbSonar), 13000, 112);
        playRadioCat(RC_RECON, 2, 118, SFX_RADIO_RECON_02);
        setTicker("ORBITAL SATELLITE SCANNING OCEAN...");
    }

    void stepSim(float dt) {
        const TheaterDef& th = curTheater();
        timeSec += dt;
        wxPhase += dt * 0.034f;
        radarDeg += dt * 65.0f; if (radarDeg >= 360.0f) radarDeg -= 360.0f;
        if (shakeMag > 0.05f) shakeMag *= 0.86f; else shakeMag = 0.0f;
        if (alertFlash > 0.0f) alertFlash = fmaxf(0.0f, alertFlash - dt * 1.8f);
        if (lightningFlash > 0.0f) lightningFlash = fmaxf(0.0f, lightningFlash - dt * 3.5f);
        if (gRadioFramesLeft > 0 && --gRadioFramesLeft == 0) gRadioCurPrio = 0;

        WeatherType curWx = th.wx[((int)wxPhase) & 3];
        SfxId wantAmb = SFX_AMB_NIGHT_SEA;
        if (curWx == WX_STORM) wantAmb = SFX_AMB_STORM_RAIN;
        else if ((th.flags & TF_ICE) || curWx == WX_SNOW) wantAmb = SFX_AMB_ARCTIC_WIND;
        else if (th.flags & TF_VOLC) wantAmb = SFX_AMB_VOLCANIC_RUMBLE;
        else if ((th.flags & TF_BIOLUM) || th.region == REG_MARIANA) wantAmb = SFX_AMB_ABYSS_DEEP;
        else if (curWx == WX_NIGHT || curWx == WX_AURORA) wantAmb = SFX_AMB_NIGHT_SEA;
        else if (th.region == REG_TROPICAL || th.region == REG_BARRIER_REEF || th.region == REG_CARIBBEAN ||
                 th.region == REG_MANGROVE || th.region == REG_MEDITERRANEAN || th.region == REG_DESERT)
            wantAmb = SFX_AMB_TROPICAL_BREEZE;
        updateAudioAmbience(wantAmb);

        if (curWx == WX_STORM) {
            nextLightning -= dt;
            if (nextLightning <= 0.0f) {
                lightningFlash = 1.0f;
                playSfxId(SFX_ENV_THUNDER_DISTANT_ROLL, 92);
                nextLightning = 4.5f + rndF() * 6.5f;
            }
        }

        if (status == 0) {
            nextChatter -= dt;
            if (nextChatter <= 0.0f) {
                nextChatter = 18.0f + rndF() * 14.0f;
                if (rndInt(100) < 22) playSfxId(SFX_COMMS_MORSE_BRIDGE, 48);
                else playRadioCat(shotsFired == 0 ? RC_START : RC_CHATTER, 1, 92);
            }
            nextWildlifeSfx -= dt;
            if (nextWildlifeSfx <= 0.0f) {
                nextWildlifeSfx = 7.5f + rndF() * 6.5f;
                SfxId pool[10]; int pCnt = 0;
                if (regionSupportsDolphins(th.region)) { pool[pCnt++] = SFX_ENV_DOLPHIN_CLICKS; pool[pCnt++] = SFX_ENV_DOLPHIN_BREACH_SPLASH; }
                if (birds[0].kind == 0) { pool[pCnt++] = SFX_ENV_SEAGULL_CALL; pool[pCnt++] = SFX_ENV_SEAGULL_FLOCK; }
                else if (birds[0].kind == 3) pool[pCnt++] = SFX_ENV_ALBATROSS_WIND_SWOOP;
                else pool[pCnt++] = SFX_ENV_PARROT_TROPICAL_CALL;
                if (th.flags & TF_ICE) { pool[pCnt++] = SFX_ENV_ORCA_CALL; pool[pCnt++] = SFX_ENV_SEAL_BARK_DISTANT; }
                else { pool[pCnt++] = SFX_ENV_WHALE_SONG; pool[pCnt++] = SFX_ENV_WHALE_DEEP_MOAN; }
                if (th.flags & TF_BIOLUM) pool[pCnt++] = SFX_ENV_ABYSS_HYDROTHERMAL_PULSE;
                pool[pCnt++] = SFX_ENV_UNDERWATER_BUBBLES_RISE;
                playSfxId(pool[rndInt(pCnt)], 54);
            }
            nextAtmoSfx -= dt;
            if (nextAtmoSfx <= 0.0f) {
                nextAtmoSfx = 7.0f + rndF() * 7.5f;
                static const SfxId DECK_SFX[12] = {
                    SFX_ENV_WAVE_CRASH_HEAVY, SFX_ENV_WAVE_LAP_GENTLE, SFX_ENV_HULL_CREAK_GROAN,
                    SFX_ENV_SHIP_BELL_DOUBLE, SFX_ENV_RADAR_CONSOLE_HUM, SFX_ENV_ENGINE_TURBINE_PASS,
                    SFX_ENV_ANCHOR_CHAIN_RATTLE, SFX_ENV_BOSUN_WHISTLE, SFX_ENV_DECK_RADIO_STATIC_BURST,
                    SFX_ENV_DISTANT_ARTILLERY_RUMBLE, SFX_ENV_BUOY_BELL_DISTANT, SFX_ENV_HELI_BLADES
                };
                SfxId pick = DECK_SFX[rndInt(12)];
                if ((th.flags & TF_ICE) && rndInt(3) == 0) pick = SFX_ENV_ICE_GLACIER_CRACK;
                else if ((th.flags & TF_VOLC) && rndInt(3) == 0) pick = SFX_ENV_VOLCANO_LAVA_HISS;
                else if ((curWx == WX_MIST || curWx == WX_NIGHT) && rndInt(3) == 0) pick = SFX_ENV_SHIP_FOGHORN;
                else if (curWx == WX_STORM && rndInt(2) == 0) pick = (rndInt(2) == 0) ? SFX_ENV_RAIN_SQUALL_SWELL : SFX_ENV_WIND_GUST_HOWL;
                playSfxId(pick, 52);
            }
            nextFireSfx -= dt;
            if (nextFireSfx <= 0.0f) {
                nextFireSfx = 5.2f + rndF() * 4.5f;
                int burning = 0;
                const uint8_t (*ag)[MAX_GRID] = showPlayerOnBot ? playerHits : enemyFog;
                for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) if (ag[r][c] == 2) burning++;
                if (burning > 0) playSfxId(SFX_ENV_FIRE_CRACKLE_HULL, (u8)(42 + (burning < 5 ? burning : 5) * 8));
            }
        }

        if (statusLockFrames > 0) {
            --statusLockFrames;
            if (statusLockFrames == 0 && status != 0) {
                setTicker(status == 1 ? "VICTORY! TAP OR PRESS A FOR NEXT STAGE" : "DEFEAT! TAP OR PRESS A TO RETRY");
            }
        }
        if (status == 0 && enemyDelayFrames > 0 && --enemyDelayFrames == 0) executeEnemyTurn();
        if (status == 0 && returnDelayFrames > 0 && --returnDelayFrames == 0) {
            showPlayerOnBot = false; autoReturnEnemy = false; playerTurn = true;
        }

        for (int i = 0; i < enemyShipCount; ++i)
            if (enemyShips[i].sinkAnim > 0.0f && enemyShips[i].sinkAnim < 1.0f)
                enemyShips[i].sinkAnim = fminf(1.0f, enemyShips[i].sinkAnim + dt * 0.32f);
        for (int i = 0; i < playerShipCount; ++i)
            if (playerShips[i].sinkAnim > 0.0f && playerShips[i].sinkAnim < 1.0f)
                playerShips[i].sinkAnim = fminf(1.0f, playerShips[i].sinkAnim + dt * 0.32f);

        int pCols[MAX_MISSILES], pRows[MAX_MISSILES], pCnt = 0; bool pSalvo = false;
        int eCols[MAX_MISSILES], eRows[MAX_MISSILES], eCnt = 0;
        for (int i = 0; i < MAX_MISSILES; ++i) {
            if (!missiles[i].active) continue;
            missiles[i].prog += dt / missiles[i].dur;
            if (missiles[i].prog >= 1.0f) {
                missiles[i].active = false;
                if (missiles[i].enemy) { eCols[eCnt] = missiles[i].tc; eRows[eCnt] = missiles[i].tr; eCnt++; }
                else { pCols[pCnt] = missiles[i].tc; pRows[pCnt] = missiles[i].tr; pCnt++; if (missiles[i].salvo) pSalvo = true; }
            }
        }
        if (pCnt > 0) {
            bool moreP = false;
            for (int i = 0; i < MAX_MISSILES; ++i) if (missiles[i].active && !missiles[i].enemy) moreP = true;
            resolvePlayerImpacts(pCols, pRows, pCnt, !moreP && pSalvo);
        }
        if (eCnt > 0) {
            bool moreE = false;
            for (int i = 0; i < MAX_MISSILES; ++i) if (missiles[i].active && missiles[i].enemy) moreE = true;
            resolveEnemyImpacts(eCols, eRows, eCnt, !moreE);
        }

        for (int i = 0; i < MAX_TORPS; ++i) {
            if (!torps[i].active) continue;
            if (!torps[i].enemy) {
                torps[i].gy -= dt * 7.8f;
                if (torps[i].gy <= torps[i].stopRow + 0.5f) {
                    torps[i].active = false;
                    if (torps[i].hitTarget) {
                        int tc = torps[i].col, tr = torps[i].stopRow;
                        resolvePlayerImpacts(&tc, &tr, 1, true);
                    } else {
                        int mc[MAX_GRID], mr[MAX_GRID], mCnt = 0;
                        for (int r = 0; r < gridN; ++r) if (enemyFog[r][torps[i].col] == 0) { mc[mCnt] = torps[i].col; mr[mCnt] = r; mCnt++; }
                        spawnFx(false, 1, torps[i].col + 0.5f, 0.5f, 1.1f);
                        if (mCnt > 0) resolvePlayerImpacts(mc, mr, mCnt, true, true);
                        else startEnemyTurn();
                    }
                }
            } else {
                torps[i].gy += dt * 7.6f;
                if (torps[i].gy >= torps[i].stopRow + 0.5f) {
                    torps[i].active = false;
                    if (torps[i].hitTarget) {
                        int tc = torps[i].col, tr = torps[i].stopRow;
                        resolveEnemyImpacts(&tc, &tr, 1, true);
                    } else {
                        int mc[MAX_GRID], mr[MAX_GRID], mCnt = 0;
                        for (int r = 0; r < gridN; ++r) if (playerHits[r][torps[i].col] == 0) { mc[mCnt] = torps[i].col; mr[mCnt] = r; mCnt++; }
                        spawnFx(true, 1, torps[i].col + 0.5f, gridN - 0.5f, 1.1f);
                        if (mCnt > 0) resolveEnemyImpacts(mc, mr, mCnt, true, true);
                        else { turnHits = 0; returnDelayFrames = 32; }
                    }
                }
            }
        }

        for (int i = 0; i < MAX_JETS; ++i) {
            if (!jets[i].active) continue;
            jets[i].prog += dt * 1.15f;
            float jetX = jets[i].enemy ? ((gridN + 1.5f) - jets[i].prog * (gridN + 3.0f)) : (-1.5f + jets[i].prog * (gridN + 3.0f));
            for (int k = 0; k < jets[i].pendingCount; ++k) {
                int col = jets[i].pendingCols[k];
                if (col < 0) continue;
                bool pass = jets[i].enemy ? (jetX <= col + 0.5f) : (jetX >= col + 0.5f);
                if (pass) {
                    jets[i].pendingCols[k] = -1;
                    int rem = 0;
                    for (int m = 0; m < jets[i].pendingCount; ++m) if (jets[i].pendingCols[m] >= 0) rem++;
                    int tr = jets[i].row;
                    if (status != 0) { jets[i].active = false; break; }
                    if (jets[i].enemy) resolveEnemyImpacts(&col, &tr, 1, rem == 0);
                    else resolvePlayerImpacts(&col, &tr, 1, rem == 0, false, rem > 0);
                }
            }
            if (jets[i].prog >= 1.15f) jets[i].active = false;
        }

        if (sat.active) {
            sat.prog += dt * 0.95f;
            if (!sat.doneReveal && sat.prog >= 0.55f) {
                sat.doneReveal = true;
                if (sat.enemy) {
                    int want = (stage >= 10) ? 2 : 1, got = 0;
                    for (int s = 0; s < playerShipCount && got < want; ++s) {
                        for (int k = 0; k < playerShips[s].len && got < want; ++k) {
                            int sc = playerShips[s].horiz ? (playerShips[s].c0 + k) : playerShips[s].c0;
                            int sr = playerShips[s].horiz ? playerShips[s].r0 : (playerShips[s].r0 + k);
                            if (playerHits[sr][sc] == 0) { playerHits[sr][sc] = 3; spawnFx(true, 2, sc + 0.5f, sr + 0.5f, 0.9f, true); got++; }
                        }
                    }
                    setTicker("ALERT! ENEMY SATELLITE LOCKED ONTO FLEET!");
                } else {
                    int got = 0;
                    for (int s = 0; s < enemyShipCount && got < 2; ++s) {
                        for (int k = 0; k < enemyShips[s].len && got < 2; ++k) {
                            int sc = enemyShips[s].horiz ? (enemyShips[s].c0 + k) : enemyShips[s].c0;
                            int sr = enemyShips[s].horiz ? enemyShips[s].r0 : (enemyShips[s].r0 + k);
                            if (enemyFog[sr][sc] == 0) { enemyFog[sr][sc] = 3; spawnFx(false, 2, sc + 0.5f, sr + 0.5f, 0.9f); got++; }
                        }
                    }
                    setTicker("SATELLITE LOCKED ONTO 2 ENEMY TARGETS!");
                }
            }
            if (sat.prog >= 1.15f) {
                bool wasE = sat.enemy; sat.active = false;
                if (wasE) { turnHits = 0; returnDelayFrames = 32; }
            }
        }

        for (int i = 0; i < MAX_FX; ++i) {
            if (!fx[i].active) continue;
            fx[i].prog += dt * (fx[i].kind == 2 ? 0.95f : (fx[i].kind == 3 ? 2.1f : 1.48f));
            if (fx[i].prog >= 1.0f) fx[i].active = false;
        }

        for (int i = 0; i < MAX_MARINE; ++i) {
            marine[i].ang += fastSin(timeSec * 0.65f + marine[i].phase) * 0.30f * dt;
            marine[i].x += fastCos(marine[i].ang) * marine[i].spd * dt;
            marine[i].y += fastSin(marine[i].ang) * marine[i].spd * dt;
            if (marine[i].x < 0.05f || marine[i].x > 0.95f) marine[i].ang = 3.14159f - marine[i].ang;
            if (marine[i].y < 0.05f || marine[i].y > 0.95f) marine[i].ang = -marine[i].ang;
        }
        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            schools[i].ang += fastSin(timeSec * 0.85f + schools[i].phase) * 0.45f * dt;
            schools[i].x += fastCos(schools[i].ang) * schools[i].spd * dt;
            schools[i].y += fastSin(schools[i].ang) * schools[i].spd * dt;
            if (schools[i].x < 0.08f || schools[i].x > 0.92f) schools[i].ang = 3.14159f - schools[i].ang;
            if (schools[i].y < 0.08f || schools[i].y > 0.92f) schools[i].ang = -schools[i].ang;
        }
        for (int i = 0; i < MAX_CRABS; ++i) {
            if (crabs[i].kind < 0) continue;
            crabs[i].x += fastCos(crabs[i].ang) * crabs[i].spd * dt;
            crabs[i].y += fastSin(crabs[i].ang) * crabs[i].spd * dt;
            if (crabs[i].x < 0.10f || crabs[i].x > 0.90f || crabs[i].y < 0.10f || crabs[i].y > 0.90f) crabs[i].ang += 2.4f;
        }
        for (int i = 0; i < MAX_BIRDS; ++i) {
            birds[i].wing += dt * 11.0f;
            birds[i].ang += fastSin(timeSec * 0.5f + (float)i) * 0.35f * dt;
            birds[i].x = wrap01(birds[i].x + fastCos(birds[i].ang) * birds[i].spd * dt);
            birds[i].y = wrap01(birds[i].y + fastSin(birds[i].ang) * birds[i].spd * dt);
        }
        if (regionSupportsDolphins(th.region)) {
            for (int i = 0; i < MAX_DOLPHINS; ++i) {
                if (dolphins[i].jumpT < 0.0f) {
                    dolphins[i].x += fastCos(dolphins[i].ang) * dolphins[i].spd * dt;
                    dolphins[i].y += fastSin(dolphins[i].ang) * dolphins[i].spd * dt;
                    if (dolphins[i].x < 0.12f || dolphins[i].x > 0.88f) dolphins[i].ang = 3.14159f - dolphins[i].ang;
                    if (dolphins[i].y < 0.12f || dolphins[i].y > 0.88f) dolphins[i].ang = -dolphins[i].ang;
                    dolphins[i].cd -= dt;
                    if (dolphins[i].cd <= 0.0f) dolphins[i].jumpT = 0.01f;
                } else {
                    dolphins[i].jumpT += dt * 0.72f;
                    dolphins[i].x += fastCos(dolphins[i].ang) * dolphins[i].spd * 1.4f * dt;
                    dolphins[i].y += fastSin(dolphins[i].ang) * dolphins[i].spd * 1.4f * dt;
                    if (dolphins[i].jumpT >= 1.0f) { dolphins[i].jumpT = -1.0f; dolphins[i].cd = 4.5f + rndF() * 5.0f; }
                }
            }
        }
        static const float VWX[4] = {0.14f, 0.86f, 0.86f, 0.14f}, VWY[4] = {0.88f, 0.88f, 0.12f, 0.12f};
        static const float VANG[4] = {0.0f, -1.5708f, 3.14159f, 1.5708f};
        float vdx = VWX[vessel.wp] - vessel.x, vdy = VWY[vessel.wp] - vessel.y;
        if (vdx * vdx + vdy * vdy < 0.002f) vessel.wp = (vessel.wp + 1) & 3;
        vessel.ang = VANG[vessel.wp];
        vessel.x += fastCos(vessel.ang) * 0.022f * dt; vessel.y += fastSin(vessel.ang) * 0.022f * dt;

        static const float HWX[4] = {0.82f, 0.18f, 0.18f, 0.82f}, HWY[4] = {0.18f, 0.18f, 0.82f, 0.82f};
        static const float HANG[4] = {3.14159f, 1.5708f, 0.0f, -1.5708f};
        float hdx = HWX[heli.wp] - heli.x, hdy = HWY[heli.wp] - heli.y;
        if (hdx * hdx + hdy * hdy < 0.004f) heli.wp = (heli.wp + 1) & 3;
        heli.ang = HANG[heli.wp];
        heli.x += fastCos(heli.ang) * 0.075f * dt; heli.y += fastSin(heli.ang) * 0.075f * dt;

        if (curWx == WX_STORM || curWx == WX_SNOW) {
            for (int i = 0; i < MAX_DROPS; ++i) {
                drops[i].y = wrap01(drops[i].y + drops[i].spd * dt);
                drops[i].x = wrap01(drops[i].x + drops[i].spd * 0.22f * dt);
            }
        }
    }
};

static NavalGame G;

// Cached 64x64 composite water+seabed+caustics+weather tile (4,096 px once every ~4 frames instead of 70,564 px every frame!)
static u16 gWaterTile[64 * 64];
static uint32_t gWaterTileKey = 0xFFFFFFFFu;
static bool gWaterTileValid = false;

static void updateWaterTile(BiomeRegion reg, WeatherType wx, int ox, int oy, int cxOff, int cyOff) {
    uint32_t key = ((uint32_t)reg << 24) | ((uint32_t)wx << 20) |
                   (((uint32_t)ox & 63u) << 14) | (((uint32_t)oy & 63u) << 8) |
                   (((uint32_t)cxOff & 31u) << 3) | ((uint32_t)cyOff & 7u);
    if (gWaterTileValid && key == gWaterTileKey) return;

    int sbW = 0, sbH = 0, ocW = 0, ocH = 0, caW = 0, caH = 0;
    const u16* sbData = getGfxPixels(seabedForRegion(reg), sbW, sbH);
    const u16* ocData = getGfxPixels(GFX_TEX_OCEAN_DEEP, ocW, ocH);
    const u16* caData = getGfxPixels(GFX_VFX_SEABED_CAUSTICS, caW, caH);
    if (!sbData || !ocData) { gWaterTileValid = false; return; }

    bool showCaustics = (caData && (wx == WX_CLEAR || wx == WX_SUNSET));
    u16 tintCol = 0;
    int tintMode = 0;
    if (wx == WX_NIGHT)       { tintCol = rgb8(4, 12, 30);    tintMode = 2; }
    else if (wx == WX_SUNSET) { tintCol = rgb8(140, 62, 54);  tintMode = 1; }
    else if (wx == WX_MIST)   { tintCol = rgb8(150, 175, 190);tintMode = 1; }
    else if (wx == WX_AURORA) { tintCol = rgb8(30, 145, 125); tintMode = 1; }

    for (int y = 0; y < 64; ++y) {
        u16* dst = gWaterTile + (y << 6);
        const u16* sbRow = sbData + (y << 6);
        const u16* ocRow = ocData + (((y + oy) & 63) << 6);
        const u16* caRow = showCaustics ? (caData + (((y + cyOff) & 63) << 6)) : nullptr;
        for (int x = 0; x < 64; ++x) {
            u16 w = fastBlend50(sbRow[x], ocRow[(x + ox) & 63]);
            if (caRow) w = fastAddCaustic(w, caRow[(x + cxOff) & 63]);
            if (tintMode == 1) w = fastBlend25(w, tintCol);
            else if (tintMode == 2) w = fastBlend50(w, tintCol);
            dst[x] = w;
        }
    }
    gWaterTileKey = key;
    gWaterTileValid = true;
}

static void drawOceanBoard(u16* fb, int bx, int by, int bw, int bh, bool isPlayerBoard, bool interactive) {
    const TheaterDef& th = G.curTheater();
    WeatherType wx = th.wx[((int)G.wxPhase) & 3];
    int n = G.gridN;
    int cell = (bw < bh ? bw : bh) / n;
    int span = cell * n;
    int gx0 = bx + (bw - span) / 2;
    int gy0 = by + (bh - span) / 2;
    if (G.shakeMag > 0.2f) {
        gx0 += (int)(fastSin(G.timeSec * 55.0f) * G.shakeMag);
        gy0 += (int)(fastCos(G.timeSec * 47.0f) * G.shakeMag);
    }

    int ox = (int)(G.timeSec * 12.0f), oy = (int)(G.timeSec * 8.0f);
    int cxOff = (int)(G.timeSec * 16.0f), cyOff = (int)(G.timeSec * 11.0f);
    updateWaterTile(th.region, wx, ox, oy, cxOff, cyOff);

    if (gWaterTileValid) {
        for (int y = by; y < by + bh; ++y) {
            u16* dst = fb + y * SCR_W + bx;
            const u16* tileRow = gWaterTile + ((y & 63) << 6);
            int rem = bw;
            int tx = bx & 63;
            while (rem > 0) {
                int chunk = 64 - tx;
                if (chunk > rem) chunk = rem;
                std::memcpy(dst, tileRow + tx, (size_t)chunk * 2u);
                dst += chunk;
                rem -= chunk;
                tx = 0;
            }
        }
    } else {
        fillRect(fb, bx, by, bw, bh, rgb8(8, 68, 108));
    }

    for (int i = 0; i < G.propCount; ++i) {
        int px = bx + (int)(G.props[i].x * bw), py = by + (int)(G.props[i].y * bh);
        blitGfx(fb, seabedPropGfx(G.props[i].kind), px - 8, py - 8, 16, 16, false, (i & 1) != 0, 20, bx, by, bx + bw, by + bh);
    }
    for (int i = 0; i < MAX_CRABS; ++i) {
        if (G.crabs[i].kind < 0) continue;
        int px = bx + (int)(G.crabs[i].x * bw), py = by + (int)(G.crabs[i].y * bh);
        GfxId cid = (G.crabs[i].kind == 2) ? GFX_WILDLIFE_NAUTILUS : ((G.crabs[i].kind == 1) ? GFX_WILDLIFE_LOBSTER : GFX_WILDLIFE_CRAB);
        blitGfx(fb, cid, px - 5, py - 5, 10, 10, false, fastCos(G.crabs[i].ang) < 0.0f, 22, bx, by, bx + bw, by + bh);
    }

    int f4 = ((int)(G.timeSec * 5.0f)) & 3;
    for (int i = 0; i < MAX_SCHOOLS; ++i) {
        bool flip = (fastCos(G.schools[i].ang) < 0.0f);
        for (int m = 0; m < MAX_FISH_PER_SCHOOL; ++m) {
            int fx = bx + (int)(G.schools[i].x * bw) + ((m - 2) * 5) + (int)(fastSin(G.timeSec * 3.0f + m) * 2.0f);
            int fy = by + (int)(G.schools[i].y * bh) + (((m & 1) ? 4 : -4));
            blitGfx(fb, fishGfxFor(G.schools[i].kind, (f4 + m) & 3), fx - 4, fy - 3, 8, 6, false, flip, 22, bx, by, bx + bw, by + bh);
        }
    }
    for (int i = 0; i < MAX_MARINE; ++i) {
        int mx = bx + (int)(G.marine[i].x * bw), my = by + (int)(G.marine[i].y * bh);
        bool flip = (fastCos(G.marine[i].ang) < 0.0f);
        int szW = (G.marine[i].species == 0) ? 24 : 16;
        int szH = (G.marine[i].species == 0) ? 14 : 11;
        blitGfx(fb, wildlifeGfxFor(G.marine[i].species, (f4 + i) & 3), mx - szW / 2, my - szH / 2, szW, szH, false, flip, 22, bx, by, bx + bw, by + bh);
    }
    if (regionSupportsDolphins(th.region)) {
        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            int dx = bx + (int)(G.dolphins[i].x * bw), dy = by + (int)(G.dolphins[i].y * bh);
            bool flip = (fastCos(G.dolphins[i].ang) < 0.0f);
            if (G.dolphins[i].jumpT < 0.0f) {
                static const GfxId DSWIM[4] = {GFX_WILDLIFE_DOLPHIN_SWIM_0, GFX_WILDLIFE_DOLPHIN_SWIM_1, GFX_WILDLIFE_DOLPHIN_SWIM_2, GFX_WILDLIFE_DOLPHIN_SWIM_3};
                blitGfx(fb, DSWIM[f4], dx - 9, dy - 6, 18, 12, false, flip, 22, bx, by, bx + bw, by + bh);
            } else {
                static const GfxId DJUMP[8] = {GFX_ANIM_DOLPHIN_0,GFX_ANIM_DOLPHIN_1,GFX_ANIM_DOLPHIN_2,GFX_ANIM_DOLPHIN_3,GFX_ANIM_DOLPHIN_4,GFX_ANIM_DOLPHIN_5,GFX_ANIM_DOLPHIN_6,GFX_ANIM_DOLPHIN_7};
                int jf = (int)(G.dolphins[i].jumpT * 7.99f) & 7;
                int lift = (int)(fastSin(G.dolphins[i].jumpT * 3.14159f) * 8.0f);
                blitGfx(fb, DJUMP[jf], dx - 10, dy - 7 - lift, 20, 14, false, flip, 31, bx, by, bx + bw, by + bh);
            }
        }
    }

    blitGfx(fb, landmarkForTheater(th, 0), bx - 4, by - 4, 30, 30, false, false, 31, bx, by, bx + bw, by + bh);
    blitGfx(fb, landmarkForTheater(th, 1), bx + bw - 26, by + bh - 26, 28, 28, false, true, 31, bx, by, bx + bw, by + bh);
    static const GfxId VESSELS[5] = {GFX_OBJ_RHIB_PATROL, GFX_OBJ_ARCTIC_ICEBREAKER, GFX_OBJ_TROPICAL_CATAMARAN, GFX_OBJ_CARGO_TANKER, GFX_OBJ_SAILING_SCHOONER};
    int vx = bx + (int)(G.vessel.x * bw), vy = by + (int)(G.vessel.y * bh);
    blitGfx(fb, VESSELS[G.vessel.kind % 5], vx - 11, vy - 6, 22, 12, false, fastCos(G.vessel.ang) < 0.0f, 30, bx, by, bx + bw, by + bh);

    u16 gridCol = isPlayerBoard ? rgb8(85, 195, 235) : rgb8(110, 215, 250);
    for (int i = 0; i <= n; ++i) {
        fillRectA(fb, gx0 + i * cell, gy0, 1, span, gridCol, 9);
        fillRectA(fb, gx0, gy0 + i * cell, span, 1, gridCol, 9);
    }

    const Ship* ships = isPlayerBoard ? G.playerShips : G.enemyShips;
    int sCnt = isPlayerBoard ? G.playerShipCount : G.enemyShipCount;
    const uint8_t (*board)[MAX_GRID] = isPlayerBoard ? G.playerHits : G.enemyFog;

    for (int i = 0; i < sCnt; ++i) {
        bool sunk = G.isShipSunk(ships[i], board);
        if (isPlayerBoard || sunk || G.status != 0) {
            int sx = gx0 + ships[i].c0 * cell, sy = gy0 + ships[i].r0 * cell;
            int sw = ships[i].horiz ? (ships[i].len * cell) : cell;
            int sh = ships[i].horiz ? cell : (ships[i].len * cell);
            int shipState = !sunk ? 0 : (ships[i].sinkAnim > 0.72f ? 2 : 1);
            int alpha = !sunk ? 31 : (shipState == 2 ? 19 : 29);
            if (sunk) blitGfx(fb, GFX_VFX_OIL_SLICK, sx - 2, sy - 2, sw + 4, sh + 4, false, false, 16, bx, by, bx + bw, by + bh);
            if (gGfxCount > 0) {
                blitGfx(fb, shipGfxFor(ships[i].cls, !isPlayerBoard, shipState), sx + 1, sy + 1, sw - 2, sh - 2, !ships[i].horiz, false, alpha, bx, by, bx + bw, by + bh);
            } else {
                fillRectA(fb, sx + 2, sy + 2, sw - 4, sh - 4, isPlayerBoard ? rgb8(120, 155, 185) : rgb8(180, 70, 75), alpha);
            }
            if (sunk && ships[i].sinkAnim > 0.55f) {
                blitGfx(fb, GFX_OBJ_LIFEBOAT, sx + sw / 2 - 4, sy + sh - 3, 9, 7, false, false, 28, bx, by, bx + bw, by + bh);
            }
        }
    }

    if (!isPlayerBoard) {
        for (int i = 0; i < G.featureCount; ++i) {
            if (G.features[i].triggered) continue;
            if (!G.features[i].revealed && G.status == 0) continue;
            int fx = gx0 + G.features[i].c * cell + 1, fy = gy0 + G.features[i].r * cell + 1;
            blitGfx(fb, G.features[i].kind == 0 ? GFX_OBJ_SEA_MINE : GFX_OBJ_SUPPLY_CRATE, fx, fy, cell - 2, cell - 2, false, false, 31, bx, by, bx + bw, by + bh);
        }
    }

    static const GfxId FIRE8[8] = {GFX_VFX_FIRE_0,GFX_VFX_FIRE_1,GFX_VFX_FIRE_2,GFX_VFX_FIRE_3,GFX_VFX_FIRE_4,GFX_VFX_FIRE_5,GFX_VFX_FIRE_6,GFX_VFX_FIRE_7};
    int fireIdx = ((int)(G.timeSec * 12.0f)) & 7;
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            uint8_t st = board[r][c];
            int cx = gx0 + c * cell, cy = gy0 + r * cell;
            if (st == 1) {
                if (gGfxCount > 0) blitGfx(fb, GFX_VFX_MISS_RING, cx + 2, cy + 2, cell - 4, cell - 4, false, false, 26, bx, by, bx + bw, by + bh);
                else drawCircleA(fb, cx + cell / 2, cy + cell / 2, cell / 4, rgb8(190, 238, 255), 22);
            } else if (st == 2) {
                bool submerged = false;
                for (int s = 0; s < sCnt; ++s)
                    if (G.shipContains(ships[s], c, r) && G.isShipSunk(ships[s], board) && ships[s].sinkAnim > 0.78f) submerged = true;
                if (!submerged) {
                    if (gGfxCount > 0) blitGfx(fb, FIRE8[(fireIdx + c + r) & 7], cx + 1, cy + 1, cell - 2, cell - 2, false, false, 29, bx, by, bx + bw, by + bh);
                    else fillCircleA(fb, cx + cell / 2, cy + cell / 2, cell / 3, rgb8(255, 110, 24), 28);
                } else blitGfx(fb, GFX_VFX_BUBBLE_CLUSTER, cx + 3, cy + 3, cell - 6, cell - 6, false, false, 16, bx, by, bx + bw, by + bh);
            } else if (st == 3) {
                u16 lc = isPlayerBoard ? rgb8(255, 70, 90) : rgb8(46, 240, 170);
                drawRect(fb, cx + 2, cy + 2, cell - 4, cell - 4, lc);
                blitGfx(fb, isPlayerBoard ? GFX_ENEMY_SONAR_BUOY : GFX_OBJ_SONAR_BUOY, cx + 3, cy + 3, cell - 6, cell - 6, false, false, 26, bx, by, bx + bw, by + bh);
            }
        }
    }

    static const GfxId PM4[4]  = {GFX_PROJ_CRUISE_MISSILE_0,GFX_PROJ_CRUISE_MISSILE_1,GFX_PROJ_CRUISE_MISSILE_2,GFX_PROJ_CRUISE_MISSILE_3};
    static const GfxId PMD4[4] = {GFX_PROJ_CRUISE_MISSILE_DIVE_0,GFX_PROJ_CRUISE_MISSILE_DIVE_1,GFX_PROJ_CRUISE_MISSILE_DIVE_2,GFX_PROJ_CRUISE_MISSILE_DIVE_3};
    static const GfxId PS4[4]  = {GFX_PROJ_SALVO_ROCKET_0,GFX_PROJ_SALVO_ROCKET_1,GFX_PROJ_SALVO_ROCKET_2,GFX_PROJ_SALVO_ROCKET_3};
    static const GfxId PSD4[4] = {GFX_PROJ_SALVO_ROCKET_DIVE_0,GFX_PROJ_SALVO_ROCKET_DIVE_1,GFX_PROJ_SALVO_ROCKET_DIVE_2,GFX_PROJ_SALVO_ROCKET_DIVE_3};
    static const GfxId EM4[4]  = {GFX_ENEMY_CRUISE_MISSILE_0,GFX_ENEMY_CRUISE_MISSILE_1,GFX_ENEMY_CRUISE_MISSILE_2,GFX_ENEMY_CRUISE_MISSILE_3};
    static const GfxId EMD4[4] = {GFX_ENEMY_CRUISE_MISSILE_DIVE_0,GFX_ENEMY_CRUISE_MISSILE_DIVE_1,GFX_ENEMY_CRUISE_MISSILE_DIVE_2,GFX_ENEMY_CRUISE_MISSILE_DIVE_3};
    static const GfxId ES4[4]  = {GFX_ENEMY_SALVO_ROCKET_0,GFX_ENEMY_SALVO_ROCKET_1,GFX_ENEMY_SALVO_ROCKET_2,GFX_ENEMY_SALVO_ROCKET_3};
    static const GfxId ESD4[4] = {GFX_ENEMY_SALVO_ROCKET_DIVE_0,GFX_ENEMY_SALVO_ROCKET_DIVE_1,GFX_ENEMY_SALVO_ROCKET_DIVE_2,GFX_ENEMY_SALVO_ROCKET_DIVE_3};
    static const GfxId FLM4[4] = {GFX_VFX_MISSILE_FLAME_0,GFX_VFX_MISSILE_FLAME_1,GFX_VFX_MISSILE_FLAME_2,GFX_VFX_MISSILE_FLAME_3};

    for (int i = 0; i < MAX_MISSILES; ++i) {
        if (!G.missiles[i].active || G.missiles[i].enemy != isPlayerBoard) continue;
        float p = G.missiles[i].prog;
        float mgx = G.missiles[i].sx + (G.missiles[i].tx - G.missiles[i].sx) * p;
        float mgy = G.missiles[i].sy + (G.missiles[i].ty - G.missiles[i].sy) * p;
        float arc = fastSin(p * 3.14159f) * 22.0f;
        int sx = gx0 + (int)(mgx * cell), sy = gy0 + (int)(mgy * cell - arc);
        fillCircleA(fb, sx, sy + (int)arc, 3, rgb8(4, 14, 24), 14);
        bool diving = (p > 0.56f);
        int mf = diving ? ((int)(((p - 0.56f) / 0.44f) * 3.99f) & 3) : (((int)(G.timeSec * 18.0f) + i) & 3);
        GfxId mid = G.missiles[i].enemy
            ? (G.missiles[i].salvo ? (diving ? ESD4[mf] : ES4[mf]) : (diving ? EMD4[mf] : EM4[mf]))
            : (G.missiles[i].salvo ? (diving ? PSD4[mf] : PS4[mf]) : (diving ? PMD4[mf] : PM4[mf]));
        if (gGfxCount > 0) {
            blitGfx(fb, FLM4[mf], sx - 4, sy + (G.missiles[i].enemy ? -12 : 4), 8, 10, true, G.missiles[i].enemy, 28, bx, by, bx + bw, by + bh);
            blitGfx(fb, mid, sx - 4, sy - 8, 8, 16, true, G.missiles[i].enemy, 31, bx, by, bx + bw, by + bh);
        } else {
            fillCircleA(fb, sx, sy, 3, rgb8(255, 220, 80), 31);
        }
    }
    for (int i = 0; i < MAX_TORPS; ++i) {
        if (!G.torps[i].active || G.torps[i].enemy != isPlayerBoard) continue;
        int tx = gx0 + (int)((G.torps[i].col + 0.5f) * cell), ty = gy0 + (int)(G.torps[i].gy * cell);
        blitGfx(fb, GFX_VFX_TORPEDO_WAKE, tx - 4, ty + (G.torps[i].enemy ? -14 : 4), 8, 14, false, false, 20, bx, by, bx + bw, by + bh);
        blitGfx(fb, G.torps[i].enemy ? GFX_ENEMY_TORPEDO : GFX_PROJ_TORPEDO, tx - 3, ty - 8, 6, 16, true, G.torps[i].enemy, 31, bx, by, bx + bw, by + bh);
    }
    for (int i = 0; i < MAX_JETS; ++i) {
        if (!G.jets[i].active || G.jets[i].enemy != isPlayerBoard) continue;
        float jx = G.jets[i].enemy ? ((n + 1.5f) - G.jets[i].prog * (n + 3.0f)) : (-1.5f + G.jets[i].prog * (n + 3.0f));
        int px = gx0 + (int)(jx * cell), py = gy0 + (int)((G.jets[i].row + 0.5f) * cell);
        blitGfx(fb, GFX_VFX_JET_CONTRAIL, px + (G.jets[i].enemy ? 10 : -26), py - 4, 18, 8, false, G.jets[i].enemy, 18, bx, by, bx + bw, by + bh);
        blitGfx(fb, G.jets[i].enemy ? GFX_ENEMY_JET : GFX_VFX_FIGHTER_JET, px - 13, py - 9, 26, 18, false, G.jets[i].enemy, 31, bx, by, bx + bw, by + bh);
    }
    if (G.sat.active && G.sat.enemy == isPlayerBoard) {
        int beamY = gy0 + (int)(G.sat.prog * span);
        u16 bc = G.sat.enemy ? rgb8(255, 70, 96) : rgb8(180, 120, 255);
        fillRectA(fb, gx0, beamY - 3, span, 6, bc, 16);
        fillRect(fb, gx0, beamY, span, 1, rgb8(240, 225, 255));
        blitGfx(fb, G.sat.enemy ? GFX_ENEMY_SATELLITE : GFX_OBJ_SATELLITE, gx0 + span / 2 - 10, beamY - 6, 20, 12, false, false, 31, bx, by, bx + bw, by + bh);
    }

    static const GfxId EXP8[8] = {GFX_VFX_EXP_0,GFX_VFX_EXP_1,GFX_VFX_EXP_2,GFX_VFX_EXP_3,GFX_VFX_EXP_4,GFX_VFX_EXP_5,GFX_VFX_EXP_6,GFX_VFX_EXP_7};
    static const GfxId SPL8[8] = {GFX_VFX_SPLASH_0,GFX_VFX_SPLASH_1,GFX_VFX_SPLASH_2,GFX_VFX_SPLASH_3,GFX_VFX_SPLASH_4,GFX_VFX_SPLASH_5,GFX_VFX_SPLASH_6,GFX_VFX_SPLASH_7};
    static const GfxId LNC4[4] = {GFX_VFX_MISSILE_LAUNCH_0,GFX_VFX_MISSILE_LAUNCH_1,GFX_VFX_MISSILE_LAUNCH_2,GFX_VFX_MISSILE_LAUNCH_3};
    for (int i = 0; i < MAX_FX; ++i) {
        if (!G.fx[i].active || G.fx[i].onPlayer != isPlayerBoard) continue;
        int px = gx0 + (int)(G.fx[i].gx * cell), py = gy0 + (int)(G.fx[i].gy * cell);
        float p = G.fx[i].prog;
        int a = (int)((1.0f - p * 0.55f) * 31.0f);
        if (G.fx[i].kind == 0) {
            int fIdx = (int)(p * 7.99f) & 7;
            int sz = (int)((float)cell * 1.55f * G.fx[i].scale);
            if (gGfxCount > 0) blitGfx(fb, EXP8[fIdx], px - sz / 2, py - sz / 2, sz, sz, false, false, a, bx, by, bx + bw, by + bh);
            else fillCircleA(fb, px, py, sz / 2, rgb8(255, 130, 30), a);
        } else if (G.fx[i].kind == 1) {
            int fIdx = (int)(p * 7.99f) & 7;
            int sz = (int)((float)cell * 1.30f);
            if (gGfxCount > 0) blitGfx(fb, SPL8[fIdx], px - sz / 2, py - sz / 2, sz, sz, false, false, a, bx, by, bx + bw, by + bh);
            else drawCircleA(fb, px, py, sz / 2, rgb8(220, 248, 255), a);
        } else if (G.fx[i].kind == 2) {
            int rad = (int)(5.0f + p * cell * 2.2f);
            drawCircleA(fb, px, py, rad, G.fx[i].enemyTint ? rgb8(255, 75, 95) : rgb8(46, 240, 175), (int)((1.0f - p) * 31.0f));
        } else if (G.fx[i].kind == 3) {
            int fIdx = (int)(p * 3.99f) & 3;
            blitGfx(fb, LNC4[fIdx], px - 10, py - 10, 20, 20, false, false, a, bx, by, bx + bw, by + bh);
        }
    }

    int hx = bx + (int)(G.heli.x * bw), hy = by + (int)(G.heli.y * bh);
    blitGfx(fb, GFX_OBJ_HELI_BODY, hx - 8, hy - 6, 16, 12, false, fastCos(G.heli.ang) < 0.0f, 30, bx, by, bx + bw, by + bh);
    blitGfx(fb, GFX_OBJ_HELI_ROTOR, hx - 8, hy - 8, 16, 16, (((int)(G.timeSec * 30.0f)) & 1) != 0, false, 22, bx, by, bx + bw, by + bh);

    static const GfxId GULL8[8]   = {GFX_ANIM_SEAGULL_0,GFX_ANIM_SEAGULL_1,GFX_ANIM_SEAGULL_2,GFX_ANIM_SEAGULL_3,GFX_ANIM_SEAGULL_4,GFX_ANIM_SEAGULL_5,GFX_ANIM_SEAGULL_6,GFX_ANIM_SEAGULL_7};
    static const GfxId PARROT8[8] = {GFX_ANIM_PARROT_0,GFX_ANIM_PARROT_1,GFX_ANIM_PARROT_2,GFX_ANIM_PARROT_3,GFX_ANIM_PARROT_4,GFX_ANIM_PARROT_5,GFX_ANIM_PARROT_6,GFX_ANIM_PARROT_7};
    static const GfxId TOUCAN8[8] = {GFX_ANIM_TOUCAN_0,GFX_ANIM_TOUCAN_1,GFX_ANIM_TOUCAN_2,GFX_ANIM_TOUCAN_3,GFX_ANIM_TOUCAN_4,GFX_ANIM_TOUCAN_5,GFX_ANIM_TOUCAN_6,GFX_ANIM_TOUCAN_7};
    static const GfxId ALBAT4[4]  = {GFX_ANIM_ALBATROSS_0,GFX_ANIM_ALBATROSS_1,GFX_ANIM_ALBATROSS_2,GFX_ANIM_ALBATROSS_3};
    for (int i = 0; i < MAX_BIRDS; ++i) {
        int px = bx + (int)(G.birds[i].x * bw), py = by + (int)(G.birds[i].y * bh);
        int wf = ((int)G.birds[i].wing) & 7;
        GfxId bid = (G.birds[i].kind == 1) ? PARROT8[wf] : ((G.birds[i].kind == 2) ? TOUCAN8[wf] : ((G.birds[i].kind == 3) ? ALBAT4[wf & 3] : GULL8[wf]));
        blitGfx(fb, bid, px - 7, py - 6, 14, 12, false, fastCos(G.birds[i].ang) < 0.0f, 30, bx, by, bx + bw, by + bh);
    }

    // Weather atmosphere tint is pre-baked into gWaterTile for 60 FPS!

    if (wx == WX_STORM || wx == WX_SNOW) {
        static const GfxId SN3[3] = {GFX_VFX_SNOWFLAKE_0, GFX_VFX_SNOWFLAKE_1, GFX_VFX_SNOWFLAKE_2};
        for (int i = 0; i < MAX_DROPS; ++i) {
            int dx = bx + (int)(G.drops[i].x * bw), dy = by + (int)(G.drops[i].y * bh);
            if (wx == WX_STORM) drawLine(fb, dx, dy, dx - 2, dy + 5, rgb8(180, 210, 235), 16);
            else blitGfx(fb, SN3[i % 3], dx - 3, dy - 3, 6, 6, false, false, 24, bx, by, bx + bw, by + bh);
        }
    }
    if (G.lightningFlash > 0.05f) {
        blitGfx(fb, GFX_VFX_LIGHTNING_BOLT, bx + bw / 2 - 12, by, 24, 52, false, false, (int)(G.lightningFlash * 30.0f), bx, by, bx + bw, by + bh);
        fillRectA(fb, bx, by, bw, bh, rgb8(230, 244, 255), (int)(G.lightningFlash * 14.0f));
    }

    if (interactive && G.status == 0) {
        int rx = gx0 + G.cursorC * cell, ry = gy0 + G.cursorR * cell;
        u16 rc = rgb8(255, 230, 80);
        if (G.activeWeapon == W_SONAR) {
            rc = rgb8(46, 240, 170);
            drawRect(fb, gx0 + (G.cursorC - 1) * cell, gy0 + (G.cursorR - 1) * cell, cell * 3, cell * 3, rc);
        } else if (G.activeWeapon == W_TORPEDO) {
            rc = rgb8(56, 200, 255); fillRectA(fb, rx, gy0, cell, span, rc, 6);
        } else if (G.activeWeapon == W_JETS) {
            rc = rgb8(255, 175, 64); fillRectA(fb, gx0, ry, span, cell, rc, 6);
        } else if (G.activeWeapon == W_SALVO) {
            rc = rgb8(255, 86, 134);
            fillRectA(fb, rx - cell, ry, cell * 3, cell, rc, 6);
            fillRectA(fb, rx, ry - cell, cell, cell * 3, rc, 6);
        }
        drawRect(fb, rx, ry, cell, cell, rc);
    }
}

static void renderTopScreen() {
    const TheaterDef& th = G.curTheater();
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, rgb8(6, 16, 28));
    drawOceanBoard(fbTop, 4, 14, 166, 166, !G.showPlayerOnBot, false);
    drawRect(fbTop, 4, 14, 166, 166, (!G.showPlayerOnBot && G.alertFlash > 0.1f) ? rgb8(255, 65, 85) : rgb8(42, 92, 132));

    fillRect(fbTop, 0, 0, SCR_W, 12, rgb8(10, 28, 48));
    drawText(fbTop, 6, 3, G.showPlayerOnBot ? "ENEMY WATERS (LIVE)" : "YOUR FLEET (LIVE)", rgb8(120, 224, 255));
    char stBuf[24];
    std::snprintf(stBuf, sizeof(stBuf), "STG %d  %s", G.stage, WX_NAME[th.wx[((int)G.wxPhase) & 3]]);
    drawText(fbTop, 164, 3, stBuf, rgb8(255, 220, 110));

    fillRect(fbTop, 174, 14, 78, 166, rgb8(10, 24, 40));
    drawRect(fbTop, 174, 14, 78, 166, rgb8(36, 78, 114));
    drawText(fbTop, 177, 19, th.name, rgb8(140, 232, 255));

    int rcx = 213, rcy = 44, rr = 16;
    fillCircleA(fbTop, rcx, rcy, rr, rgb8(6, 36, 32), 31);
    drawCircleA(fbTop, rcx, rcy, rr, rgb8(46, 230, 166), 24);
    drawCircleA(fbTop, rcx, rcy, rr / 2, rgb8(30, 130, 100), 18);
    float rad = G.radarDeg * 0.017453f;
    drawLine(fbTop, rcx, rcy, rcx + (int)(fastCos(rad) * rr), rcy + (int)(fastSin(rad) * rr), rgb8(80, 255, 190));

    int eAlive = 0, pAlive = 0;
    for (int i = 0; i < G.enemyShipCount; ++i) if (!G.isShipSunk(G.enemyShips[i], G.enemyFog)) eAlive++;
    for (int i = 0; i < G.playerShipCount; ++i) if (!G.isShipSunk(G.playerShips[i], G.playerHits)) pAlive++;

    char line[24];
    std::snprintf(line, sizeof(line), "SCORE:%d", G.score);
    drawText(fbTop, 178, 65, line, rgb8(255, 224, 96));
    std::snprintf(line, sizeof(line), "BEST:%d", gBestScore);
    drawText(fbTop, 178, 74, line, rgb8(120, 240, 255));
    std::snprintf(line, sizeof(line), "STREAK:X%d", G.hitStreak);
    drawText(fbTop, 178, 83, line, rgb8(255, 148, 64));
    int acc = (G.shotsFired > 0) ? ((G.totalHits * 100) / G.shotsFired) : 100;
    std::snprintf(line, sizeof(line), "ACC:%d%%", acc);
    drawText(fbTop, 178, 92, line, rgb8(180, 225, 255));

    fillRect(fbTop, 178, 101, 70, 1, rgb8(36, 78, 114));
    std::snprintf(line, sizeof(line), "YOU:%d/%d", pAlive, G.playerShipCount);
    drawText(fbTop, 178, 106, line, rgb8(80, 235, 175));
    std::snprintf(line, sizeof(line), "FOE:%d/%d", eAlive, G.enemyShipCount);
    drawText(fbTop, 178, 115, line, rgb8(255, 102, 118));

    fillRect(fbTop, 178, 124, 70, 1, rgb8(36, 78, 114));
    drawText(fbTop, 178, 129, "X:SWAP BOARD", rgb8(150, 180, 205));
    drawText(fbTop, 178, 138, "L/R:WEAPONS", rgb8(150, 180, 205));
    drawText(fbTop, 178, 147, gAudioOn ? "Y:SFX ON" : "Y:SFX OFF", gAudioOn ? rgb8(90, 235, 170) : rgb8(220, 90, 90));
    drawText(fbTop, 178, 156, "START:RETRY", rgb8(150, 180, 205));
    drawText(fbTop, 178, 165, gFatOk ? "AUTO-SAVE ON" : "SAVE:NO SD", gFatOk ? rgb8(80, 235, 175) : rgb8(190, 160, 95));

    fillRect(fbTop, 0, 181, SCR_W, 11, G.alertFlash > 0.1f ? rgb8(120, 24, 34) : rgb8(12, 30, 50));
    drawText(fbTop, 5, 184, G.ticker, rgb8(245, 248, 255));
}

static void renderBottomScreen() {
    fillRect(fbBot, 0, 0, SCR_W, SCR_H, rgb8(5, 14, 24));
    drawOceanBoard(fbBot, 0, 0, SCR_W, 168, G.showPlayerOnBot, true);

    if (G.showPlayerOnBot) drawText(fbBot, 4, 4, "MY FLEET", rgb8(80, 240, 180));
    else if (!G.playerTurn || G.hasActiveProjectiles()) drawText(fbBot, 4, 4, "WAIT...", rgb8(255, 95, 110));
    else drawText(fbBot, 4, 4, "ATTACK!", rgb8(255, 215, 90));
    if (G.showPlayerOnBot && G.shotsFired == 0) drawText(fbBot, 4, 13, "TAP:ROT", rgb8(255, 225, 110));

    fillRect(fbBot, 0, 168, SCR_W, 24, rgb8(8, 20, 34));
    fillRect(fbBot, 0, 168, SCR_W, 1, rgb8(50, 115, 160));

    const char* labels[7] = {"CAN", "SNR", "TRP", "SLV", "JET", "SAT", "FLT"};
    const char* lockTag[6] = {"", "S50", "S54", "S58", "S62", "S66"};
    const u16 cols[7] = {
        rgb8(90, 195, 255), rgb8(46, 230, 166), rgb8(56, 189, 248),
        rgb8(255, 92, 138), rgb8(255, 196, 64), rgb8(192, 132, 252), rgb8(148, 196, 230)
    };
    for (int i = 0; i < 7; ++i) {
        int bx = 3 + i * 36;
        bool unlocked = (i == 0 || i == 6) || G.weaponUnlocked(i);
        bool sel = (i < 6 && G.activeWeapon == i) || (i == 6 && G.showPlayerOnBot);
        bool avail = (i == 0 || i == 6) || (unlocked && G.charges[i] > 0);
        u16 bg = sel ? rgb8(24, 72, 108) : (avail ? rgb8(14, 34, 54) : rgb8(10, 15, 22));
        u16 bd = sel ? cols[i] : (avail ? rgb8(44, 88, 122) : rgb8(26, 34, 44));
        fillRect(fbBot, bx, 170, 35, 20, bg);
        drawRect(fbBot, bx, 170, 35, 20, bd);
        drawText(fbBot, bx + 4, 173, labels[i], avail ? cols[i] : rgb8(78, 88, 98));
        if (i >= 1 && i <= 5) {
            if (!unlocked) drawText(fbBot, bx + 7, 181, lockTag[i], rgb8(95, 105, 118));
            else {
                char q[8]; std::snprintf(q, sizeof(q), "X%d", G.charges[i]);
                drawText(fbBot, bx + 11, 181, q, avail ? rgb8(245, 250, 255) : rgb8(75, 85, 95));
            }
        } else if (i == 0) {
            drawText(fbBot, bx + 9, 181, "INF", rgb8(210, 240, 255));
        } else {
            drawText(fbBot, bx + 5, 181, G.showPlayerOnBot ? "FOE" : "YOU", rgb8(210, 240, 255));
        }
    }

    if (G.status != 0) {
        fillRectA(fbBot, 28, 60, 200, 48, rgb8(8, 22, 38), 28);
        drawRect(fbBot, 28, 60, 200, 48, G.status == 1 ? rgb8(255, 220, 80) : rgb8(255, 80, 95));
        drawText(fbBot, 54, 70, G.status == 1 ? "SECTOR CLEARED!" : "FLEET DESTROYED!", G.status == 1 ? rgb8(255, 230, 90) : rgb8(255, 100, 110), 2);
        const char* hint = (G.statusLockFrames > 0) ? "STAND BY..." : (G.status == 1 ? "TAP OR PRESS A: NEXT STAGE" : "TAP OR PRESS A: RETRY");
        drawText(fbBot, (G.statusLockFrames > 0) ? 104 : 48, 92, hint, rgb8(220, 242, 255));
    }
}

static void handleTouch(int tx, int ty) {
    if (G.status != 0) {
        if (G.statusLockFrames <= 0) G.initStage(G.status == 1 ? G.stage + 1 : G.stage);
        return;
    }
    if (ty >= 168) {
        if (tx < 3) return;
        int idx = (tx - 3) / 36;
        if (idx < 0 || idx > 6) return;
        if (idx == 6) {
            G.showPlayerOnBot = !G.showPlayerOnBot;
            playSynth(fbCrate, sizeof(fbCrate), 13000, 60);
        } else if (idx == 5) {
            if (G.hasSatelliteUnlocked()) G.triggerSatellite();
            else G.setTicker("SATELLITE UNLOCKS AT STAGE 66!");
        } else if (idx == 0) {
            G.activeWeapon = W_CANNON; G.showPlayerOnBot = false;
        } else if (!G.weaponUnlocked(idx)) {
            static const int UNL[6] = {1, 50, 54, 58, 62, 66};
            char buf[48]; std::snprintf(buf, sizeof(buf), "LOCKED - UNLOCKS AT STAGE %d!", UNL[idx]);
            G.setTicker(buf);
        } else if (G.charges[idx] > 0) {
            G.activeWeapon = (G.activeWeapon == idx) ? W_CANNON : (WeaponType)idx;
            G.showPlayerOnBot = false;
            playSynth(fbCrate, sizeof(fbCrate), 12000, 65);
        }
        return;
    }
    int cell = 168 / G.gridN;
    int span = cell * G.gridN;
    int gx0 = (SCR_W - span) / 2, gy0 = (168 - span) / 2;
    if (tx < gx0 || tx >= gx0 + span || ty < gy0 || ty >= gy0 + span) return;
    int c = (tx - gx0) / cell, r = (ty - gy0) / cell;
    if (c >= 0 && c < G.gridN && r >= 0 && r < G.gridN) {
        G.cursorC = c; G.cursorR = r;
        G.fireAtCell(c, r);
    }
}

int main() {
    videoSetMode(MODE_5_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);

    int bgTop = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    int bgBot = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    u16* vramTop = bgGetGfxPtr(bgTop);
    u16* vramBot = bgGetGfxPtr(bgBot);

    // Paint an immediate dark-ocean splash frame BEFORE NitroFS I/O so screens never stay white
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, rgb8(6, 22, 42));
    drawText(fbTop, 42, 86, "NAVAL BATTLESHIP HD", rgb8(120, 228, 255), 2);
    drawText(fbTop, 64, 108, "LOADING NITROFS ASSETS...", rgb8(230, 245, 255), 1);
    fillRect(fbBot, 0, 0, SCR_W, SCR_H, rgb8(5, 16, 30));
    DC_FlushRange(fbTop, sizeof(fbTop));
    DC_FlushRange(fbBot, sizeof(fbBot));
    swiWaitForVBlank();
    dmaCopy(fbTop, vramTop, sizeof(fbTop));
    dmaCopy(fbBot, vramBot, sizeof(fbBot));

    initTrigLut();
    soundEnable();
    swiWaitForVBlank();
    buildFallbackSfx();
    initSaveStorage();
    bool loadedSave = loadProgress(gAudioOn);
    initNitroPacks();
    G.shuffleSessionTheaters();
    G.initStage(gSavedStage, false);
    if (loadedSave && (gSavedStage > 1 || gBestScore > 0)) {
        char buf[56];
        std::snprintf(buf, sizeof(buf), "RESUMED STAGE %d | BEST SCORE: %d", gSavedStage, gBestScore);
        G.setTicker(buf);
    }

    touchPosition touch;
    bool prevTouch = false;
    uint32_t frameNum = 0;

    while (1) {
        scanKeys();
        u32 kd = keysDown();
        u32 kh = keysHeld();
        bool forceTop = (kd != 0);

        if (kd & KEY_UP)    { if (--G.cursorR < 0) G.cursorR = G.gridN - 1; }
        if (kd & KEY_DOWN)  { if (++G.cursorR >= G.gridN) G.cursorR = 0; }
        if (kd & KEY_LEFT)  { if (--G.cursorC < 0) G.cursorC = G.gridN - 1; }
        if (kd & KEY_RIGHT) { if (++G.cursorC >= G.gridN) G.cursorC = 0; }
        if (kd & KEY_A)     { G.fireAtCell(G.cursorC, G.cursorR); }
        if (kd & KEY_X)     { G.showPlayerOnBot = !G.showPlayerOnBot; }
        if (kd & KEY_Y)     { gAudioOn = !gAudioOn; updateAudioAmbience(SFX_NONE); saveProgress(G.stage, gBestScore, gAudioOn); }
        if (kd & KEY_START) {
            if ((kh & KEY_L) && (kh & KEY_R)) {
                resetProgress(gAudioOn);
                G.initStage(1, false);
                G.setTicker("SAVED PROGRESS RESET TO STAGE 1!");
            } else {
                G.initStage(G.stage, false);
            }
        }
        if ((kd & KEY_SELECT) && (kh & KEY_L) && (kh & KEY_R)) { G.initStage(G.stage + 1); }
        if (kd & (KEY_L | KEY_R)) {
            if (!(kh & KEY_SELECT)) {
                int dir = (kd & KEY_R) ? 1 : -1;
                int w = (int)G.activeWeapon;
                for (int step = 0; step < 5; ++step) {
                    w = (w + dir + 5) % 5;
                    if (w == 0 || (G.weaponUnlocked(w) && G.charges[w] > 0)) { G.activeWeapon = (WeaponType)w; break; }
                }
            }
        }

        if (kh & KEY_TOUCH) {
            touchRead(&touch);
            if (touch.px != 0 || touch.py != 0) {
                if (!prevTouch) { handleTouch(touch.px, touch.py); forceTop = true; }
                prevTouch = true;
            }
        } else {
            prevTouch = false;
        }

        G.stepSim(1.0f / 60.0f);

        // Active touch screen at full 60 FPS; secondary top overview at 30 FPS (or instant on input/combat!)
        bool doTop = forceTop || ((frameNum & 1u) == 0u);
        if (doTop) renderTopScreen();
        renderBottomScreen();

        if (doTop) DC_FlushRange(fbTop, sizeof(fbTop));
        DC_FlushRange(fbBot, sizeof(fbBot));
        swiWaitForVBlank();
        if (doTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
        dmaCopy(fbBot, vramBot, sizeof(fbBot));
        frameNum++;
    }
    return 0;
}
