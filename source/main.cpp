#include <nds.h>
#include <filesystem.h>
#include <fat.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "asset_ids.h"
#include "splash_screens.h"
#include "intro_story.h"
#include "game_logo.h"

static constexpr int SCR_W = 256;
static constexpr int SCR_H = 192;
static constexpr int MAX_GRID = 9;
static constexpr int MAX_SHIPS = 7;
static constexpr int MAX_FEATURES = 8;
static constexpr int MAX_MISSILES = 12;
static constexpr int MAX_TORPS = 4;
static constexpr int MAX_JETS = 2;
static constexpr int MAX_BOMBS = 8;
static constexpr int MAX_FX = 48;
static constexpr int MAX_MARINE = 14;
static constexpr int MAX_SCHOOLS = 5;
static constexpr int MAX_FISH_PER_SCHOOL = 5;
static constexpr int MAX_CRABS = 4;
static constexpr int MAX_BIRDS = 4;
static constexpr int MAX_DOLPHINS = 2;
static constexpr int MAX_PROPS = 12;
static constexpr int MAX_DROPS = 32;
static constexpr int MAX_CLOUDS = 4;
static constexpr int MAX_SEA_OBJS = 6;
static constexpr int MAX_WHITECAPS = 10;
static constexpr int MAX_THEATERS = 65;

// World-space board spans [-3.0, +3.0] on X and Z (always safely inside DS v16 [-8.0, +7.99]!)
static constexpr float BOARD_SPAN = 6.0f;
static constexpr float BOARD_HALF = 3.0f;

// Top Screen (Sub 2D Engine on VRAM_C) framebuffer
static u16 fbTop[SCR_W * SCR_H];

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

static float gSinLut[256];
static void initTrigLut() {
    for (int i = 0; i < 256; ++i) gSinLut[i] = sinf((float)i * (6.2831853f / 256.0f));
}
static inline float fastSin(float rad) { return gSinLut[((int)(rad * 40.743665f)) & 255]; }
static inline float fastCos(float rad) { return gSinLut[(((int)(rad * 40.743665f)) + 64) & 255]; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float wrap01(float v) {
    v -= floorf(v);
    if (v >= 1.0f || v < 0.0f) v = 0.0f;
    return v;
}

static inline u16 fastBlend50(u16 a, u16 b) { return (u16)(BIT(15) | (((a & 0x7BDEu) + (b & 0x7BDEu)) >> 1)); }
static inline u16 fastBlend25(u16 dst, u16 src) { return fastBlend50(dst, fastBlend50(dst, src)); }
static inline u16 fastBlend75(u16 dst, u16 src) { return fastBlend50(src, fastBlend50(dst, src)); }
static inline u16 blend15(u16 dst, u16 src, int a) {
    if (a <= 0) return dst;
    if (a >= 28) return src;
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
    for (int j = y; j < y + h; ++j) {
        u16* row = fb + j * SCR_W + x;
        for (int i = 0; i < w; ++i) row[i] = blend15(row[i], c, a);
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
    {')',0x4492},{'#',0x5F5F},{'?',0x7382},{'*',0x0550},{'<',0x1511},{'>',0x4454},{' ',0x0000}
};
static constexpr int FONT_COUNT = (int)(sizeof(FONT_TABLE) / sizeof(FONT_TABLE[0]));
static int glyphIndexOf(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (int i = 0; i < FONT_COUNT; ++i)
        if (FONT_TABLE[i].ch == c) return i;
    return FONT_COUNT - 1;
}
static void drawText(u16* fb, int x, int y, const char* s, u16 c, int scale = 1) {
    int cx = x;
    while (*s) {
        uint16_t b = FONT_TABLE[glyphIndexOf(*s++)].bits;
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
// HARDWARE 3D NITROFS TEXTURE STREAMER (nitro:/gfx3d.pak -> 384KB VRAM!)
// =========================================================================
struct Gfx3DEntry {
    uint32_t texOff;
    uint32_t palOff;
    uint16_t w;
    uint16_t h;
    uint8_t  fmt;      // 0=RGB256 opaque, 1=RGB256 color0-trans, 2=GL_RGB32_A3 (smooth alpha!)
    uint8_t  szX;      // TEXTURE_SIZE_* enum (0..5)
    uint8_t  szY;      // TEXTURE_SIZE_* enum (0..5)
    uint8_t  aspect16; // original (w/h)*16
};
struct SfxPakEntry { uint32_t offset; uint32_t len; uint16_t rate; uint16_t flags; };

static FILE* gGfxFile = nullptr;
static Gfx3DEntry gGfxTable[GFX_COUNT + 8];
static uint32_t gGfxCount = 0;

static FILE* gSfxFile = nullptr;
static SfxPakEntry gSfxTable[SFX_COUNT + 8];
static uint32_t gSfxCount = 0;

struct LoadingPairEntry {
    int32_t  regionId;
    uint32_t topPalOff;
    uint32_t topRleOff;
    uint32_t topRleLen;
    uint32_t botPalOff;
    uint32_t botTileOff[4];
    uint32_t botTileLen[4];
};
static constexpr int MAX_LOADING_PAIRS = 48;
static FILE* gLoadFile = nullptr;
static LoadingPairEntry gLoadTable[MAX_LOADING_PAIRS];
static uint32_t gLoadCount = 0;
static int gLastLoadingPair = -1;
static u16* gVramTopPtr = nullptr;

static bool gNitroOk = false;

static int gTexHandle[GFX_COUNT + 8];
static uint32_t gUsedTexBytes = 0;
static uint32_t gUsedPalBytes = 0;
static int gFontTexId = -1;

// Tiny 16KB aligned staging buffers so gfx3d.pak streams directly into DS VRAM (zero Main RAM bloat!)
alignas(4) static uint8_t gTexStage[16384];
alignas(4) static u16     gPalStage[256];

static bool initNitroPacks() {
    for (int i = 0; i < GFX_COUNT + 8; ++i) gTexHandle[i] = -1;
    if (!nitroFSInit(NULL)) return false;

    gGfxFile = std::fopen("nitro:/gfx3d.pak", "rb");
    if (gGfxFile) {
        char magic[4]; uint32_t cnt = 0;
        if (std::fread(magic, 1, 4, gGfxFile) == 4 &&
            std::memcmp(magic, "N3DT", 4) == 0 &&
            std::fread(&cnt, 1, 4, gGfxFile) == 4) {
            if (cnt > GFX_COUNT) cnt = GFX_COUNT;
            if (std::fread(gGfxTable, sizeof(Gfx3DEntry), cnt, gGfxFile) == cnt) {
                gGfxCount = cnt;
            }
        }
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
    gLoadFile = std::fopen("nitro:/loading.pak", "rb");
    if (gLoadFile) {
        char magic[4]; uint32_t cnt = 0;
        if (std::fread(magic, 1, 4, gLoadFile) == 4 &&
            std::memcmp(magic, "NLDS", 4) == 0 &&
            std::fread(&cnt, 1, 4, gLoadFile) == 4) {
            if (cnt > (uint32_t)MAX_LOADING_PAIRS) cnt = (uint32_t)MAX_LOADING_PAIRS;
            if (std::fread(gLoadTable, sizeof(LoadingPairEntry), cnt, gLoadFile) == cnt) {
                gLoadCount = cnt;
            }
        }
    }

    gNitroOk = (gGfxCount > 0 || gSfxCount > 0);
    return gNitroOk;
}

static void uploadFontAtlas3D() {
    std::memset(gTexStage, 0, 64 * 64);
    std::memset(gPalStage, 0, 32 * 2);
    gPalStage[0] = 0;
    gPalStage[1] = rgb8(255, 255, 255);
    for (int gi = 0; gi < FONT_COUNT && gi < 64; ++gi) {
        int gx = (gi & 7) * 8;
        int gy = (gi >> 3) * 8;
        uint16_t bits = FONT_TABLE[gi].bits;
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 3; ++c) {
                if (bits & (1u << (14 - (r * 3 + c)))) {
                    gTexStage[(gy + 1 + r) * 64 + (gx + 2 + c)] = 0xE1u;
                }
            }
        }
    }
    DC_FlushRange(gTexStage, 4096);
    DC_FlushRange(gPalStage, 64);
    int tid = -1;
    glGenTextures(1, &tid);
    if (tid >= 0) {
        glBindTexture(0, tid);
        glTexImage2D(0, 0, GL_RGB32_A3, TEXTURE_SIZE_64, TEXTURE_SIZE_64, 0, TEXGEN_TEXCOORD, gTexStage);
        glColorTableEXT(0, 0, 32, 0, 0, gPalStage);
        gFontTexId = tid;
        gUsedTexBytes += 4096;
        gUsedPalBytes += 64;
    }
}

static void resetStageVRAM() {
    glResetTextures();
    for (int i = 0; i < GFX_COUNT + 8; ++i) gTexHandle[i] = -1;
    gUsedTexBytes = 0;
    gUsedPalBytes = 0;
    gFontTexId = -1;
    uploadFontAtlas3D();
}

static int ensureTex3D(GfxId id, bool repeatWrap = false) {
    if (id < 0 || (uint32_t)id >= gGfxCount || !gGfxFile) return -1;
    if (gTexHandle[id] >= 0) return gTexHandle[id];

    const Gfx3DEntry& e = gGfxTable[id];
    uint32_t texSz = (uint32_t)e.w * (uint32_t)e.h;
    uint32_t palCols = (e.fmt == 2) ? 32u : 256u;
    uint32_t palSz = palCols * 2u;
    if (texSz == 0 || texSz > sizeof(gTexStage)) return -1;
    if (gUsedTexBytes + texSz > 380u * 1024u) return -1;
    if (gUsedPalBytes + palSz > 62u * 1024u) return -1;

    std::fseek(gGfxFile, (long)e.texOff, SEEK_SET);
    if (std::fread(gTexStage, 1, texSz, gGfxFile) != texSz) return -1;
    std::fseek(gGfxFile, (long)e.palOff, SEEK_SET);
    if (std::fread(gPalStage, 1, palSz, gGfxFile) != palSz) return -1;

    DC_FlushRange(gTexStage, texSz);
    DC_FlushRange(gPalStage, palSz);

    int tid = -1;
    glGenTextures(1, &tid);
    if (tid < 0) return -1;

    GL_TEXTURE_TYPE_ENUM glFmt = (e.fmt == 2) ? GL_RGB32_A3 : GL_RGB256;
    int params = TEXGEN_TEXCOORD;
    if (repeatWrap) params |= GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T;
    if (e.fmt == 1) params |= GL_TEXTURE_COLOR0_TRANSPARENT;

    glBindTexture(0, tid);
    if (!glTexImage2D(0, 0, glFmt, e.szX, e.szY, 0, params, gTexStage)) return -1;
    glColorTableEXT(0, 0, (u16)palCols, 0, 0, gPalStage);

    gTexHandle[id] = tid;
    gUsedTexBytes += texSz;
    gUsedPalBytes += palSz;
    return tid;
}

// DIFFICULTY LEVELS + MULTI-SLOT AUTOMATIC SAVE SYSTEM (V3 + V1/V2 MIGRATION)
// Saves 3 independent campaign slots, difficulty, career stats & camera/audio prefs.
// =========================================================================
enum Difficulty : uint8_t {
    DIFF_EASY = 0,
    DIFF_NORMAL = 1,
    DIFF_HARD = 2,
    DIFF_EXTREME = 3
};
static const char* DIFF_NAME[4]  = { "EASY", "NORMAL", "HARD", "EXTREME" };
static const char* DIFF_SHORT[4] = { "EASY", "NORM", "HARD", "EXTR" };
static const char* DIFF_RANK[4]  = { "CADET", "CAPTAIN", "ADMIRAL", "LEGEND" };

static constexpr int SAVE_SLOTS = 3;
struct SaveSlot {
    bool    used;
    int     stage;
    int     maxStage;
    int     bestScore;
    int     totalWins;
    int     totalSunk;
    int     lastTheater;
    uint8_t difficulty;
};

static bool gFatOk = false;
static char gSavePath[256] = "fat:/NavalBattleshipDS.sav";
static SaveSlot gSlots[SAVE_SLOTS];
static int  gActiveSlot = 0;
static bool gPref25D = true;
static bool gPrefFollowCam = true;
static int  gSavedStage = 1;
static int  gMaxStage = 1;
static int  gBestScore = 0;
static int  gLastSavedTheater = 0;
static Difficulty gDifficulty = DIFF_NORMAL;

static inline void putLE32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static inline uint32_t getLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint32_t calcSaveCsumV1(uint32_t ver, int st, int maxSt, int best, uint32_t aud) {
    return (ver * 2654435761u) ^
           ((uint32_t)st * 0x9E3779B1u) ^
           ((uint32_t)maxSt * 0x85EBCA77u) ^
           ((uint32_t)best * 0xC2B2AE3Du) ^
           (aud * 0x27D4EB2Fu) ^
           0x5A17C3E9u;
}
static uint32_t calcSaveCsumV2(const uint8_t* data, size_t len) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h ^ 0x5A17C3E9u;
}

static void clearSlotData(int idx) {
    if (idx < 0 || idx >= SAVE_SLOTS) return;
    gSlots[idx] = {false, 1, 1, 0, 0, 0, 0, (uint8_t)DIFF_NORMAL};
}

static void syncActiveSlotGlobals() {
    if (gActiveSlot < 0 || gActiveSlot >= SAVE_SLOTS) gActiveSlot = 0;
    const SaveSlot& s = gSlots[gActiveSlot];
    gSavedStage = s.used ? s.stage : 1;
    gMaxStage   = s.used ? s.maxStage : 1;
    gBestScore  = s.used ? s.bestScore : 0;
    gDifficulty = s.used ? (Difficulty)(s.difficulty & 3u) : DIFF_NORMAL;
}

static int countUsedSlots() {
    int c = 0;
    for (int i = 0; i < SAVE_SLOTS; ++i) if (gSlots[i].used) c++;
    return c;
}

static void initSaveStorage() {
    for (int i = 0; i < SAVE_SLOTS; ++i) clearSlotData(i);
    gActiveSlot = 0;
    gPref25D = true;
    gPrefFollowCam = true;
    syncActiveSlotGlobals();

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

static bool writeAllSaveSlots(bool audioOn) {
    syncActiveSlotGlobals();
    if (!gFatOk) return false;

    uint8_t buf[124];
    std::memset(buf, 0, sizeof(buf));
    buf[0] = 'N'; buf[1] = 'B'; buf[2] = 'D'; buf[3] = 'S';
    putLE32(buf + 4, 3u);
    putLE32(buf + 8, (uint32_t)gActiveSlot);
    uint32_t flags = (audioOn ? 1u : 0u) | (gPref25D ? 2u : 0u) | (gPrefFollowCam ? 4u : 0u);
    putLE32(buf + 12, flags);
    putLE32(buf + 16, 0u);
    putLE32(buf + 20, 0u);

    for (int i = 0; i < SAVE_SLOTS; ++i) {
        uint8_t* p = buf + 28 + i * 32;
        putLE32(p + 0,  gSlots[i].used ? 1u : 0u);
        putLE32(p + 4,  (uint32_t)gSlots[i].stage);
        putLE32(p + 8,  (uint32_t)gSlots[i].maxStage);
        putLE32(p + 12, (uint32_t)gSlots[i].bestScore);
        putLE32(p + 16, (uint32_t)gSlots[i].totalWins);
        putLE32(p + 20, (uint32_t)gSlots[i].totalSunk);
        putLE32(p + 24, (uint32_t)gSlots[i].lastTheater);
        putLE32(p + 28, (uint32_t)(gSlots[i].difficulty & 3u));
    }
    putLE32(buf + 24, 0u);
    uint32_t csum = calcSaveCsumV2(buf, sizeof(buf));
    putLE32(buf + 24, csum);

    FILE* f = std::fopen(gSavePath, "wb");
    if (!f) return false;
    size_t wrote = std::fwrite(buf, 1, sizeof(buf), f);
    std::fclose(f);
    return wrote == sizeof(buf);
}

static bool loadProgress(bool& outAudioOn) {
    for (int i = 0; i < SAVE_SLOTS; ++i) clearSlotData(i);
    gActiveSlot = 0;
    gPref25D = true;
    gPrefFollowCam = true;
    syncActiveSlotGlobals();
    if (!gFatOk) return false;

    FILE* f = std::fopen(gSavePath, "rb");
    if (!f) return false;
    uint8_t buf[124];
    size_t got = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    if (got < 28) return false;
    if (buf[0] != 'N' || buf[1] != 'B' || buf[2] != 'D' || buf[3] != 'S') return false;

    uint32_t ver = getLE32(buf + 4);
    if (ver == 1u && got == 28) {
        int st        = (int)getLE32(buf + 8);
        int maxSt     = (int)getLE32(buf + 12);
        int best      = (int)getLE32(buf + 16);
        uint32_t aud  = getLE32(buf + 20);
        uint32_t csum = getLE32(buf + 24);
        if (csum != calcSaveCsumV1(ver, st, maxSt, best, aud)) return false;
        if (st < 1) st = 1; else if (st > 100) st = 100;
        if (maxSt < st) maxSt = st; else if (maxSt > 100) maxSt = 100;
        if (best < 0) best = 0;
        gSlots[0] = {true, st, maxSt, best, (st > 1 ? st - 1 : 0), 0, 0, (uint8_t)DIFF_NORMAL};
        gActiveSlot = 0;
        outAudioOn = (aud != 0u);
        syncActiveSlotGlobals();
        writeAllSaveSlots(outAudioOn);
        return true;
    }

    if (ver == 2u && got == 112) {
        uint32_t storedCsum = getLE32(buf + 24);
        putLE32(buf + 24, 0u);
        if (storedCsum != calcSaveCsumV2(buf, 112)) return false;
        int act = (int)getLE32(buf + 8);
        if (act < 0 || act >= SAVE_SLOTS) act = 0;
        gActiveSlot = act;
        uint32_t flags = getLE32(buf + 12);
        outAudioOn     = (flags & 1u) != 0u;
        gPref25D       = (flags & 2u) != 0u;
        gPrefFollowCam = (flags & 4u) != 0u;
        bool anyUsed = false;
        for (int i = 0; i < SAVE_SLOTS; ++i) {
            const uint8_t* p = buf + 28 + i * 28;
            bool used = (getLE32(p + 0) != 0u);
            int st    = (int)getLE32(p + 4);
            int mx    = (int)getLE32(p + 8);
            int best  = (int)getLE32(p + 12);
            int wins  = (int)getLE32(p + 16);
            int sunk  = (int)getLE32(p + 20);
            int lth   = (int)getLE32(p + 24);
            if (st < 1) st = 1; else if (st > 100) st = 100;
            if (mx < st) mx = st; else if (mx > 100) mx = 100;
            if (best < 0) best = 0;
            if (wins < 0) wins = 0;
            if (sunk < 0) sunk = 0;
            if (lth < 0 || lth >= MAX_THEATERS) lth = 0;
            gSlots[i] = {used, st, mx, best, wins, sunk, lth, (uint8_t)DIFF_NORMAL};
            if (used) anyUsed = true;
        }
        if (!gSlots[gActiveSlot].used && anyUsed) {
            for (int i = 0; i < SAVE_SLOTS; ++i) if (gSlots[i].used) { gActiveSlot = i; break; }
        }
        syncActiveSlotGlobals();
        writeAllSaveSlots(outAudioOn);
        return anyUsed;
    }

    if (ver != 3u || got != sizeof(buf)) return false;
    uint32_t storedCsum = getLE32(buf + 24);
    putLE32(buf + 24, 0u);
    if (storedCsum != calcSaveCsumV2(buf, sizeof(buf))) return false;

    int act = (int)getLE32(buf + 8);
    if (act < 0 || act >= SAVE_SLOTS) act = 0;
    gActiveSlot = act;
    uint32_t flags = getLE32(buf + 12);
    outAudioOn     = (flags & 1u) != 0u;
    gPref25D       = (flags & 2u) != 0u;
    gPrefFollowCam = (flags & 4u) != 0u;

    bool anyUsed = false;
    for (int i = 0; i < SAVE_SLOTS; ++i) {
        const uint8_t* p = buf + 28 + i * 32;
        bool used = (getLE32(p + 0) != 0u);
        int st    = (int)getLE32(p + 4);
        int mx    = (int)getLE32(p + 8);
        int best  = (int)getLE32(p + 12);
        int wins  = (int)getLE32(p + 16);
        int sunk  = (int)getLE32(p + 20);
        int lth   = (int)getLE32(p + 24);
        uint8_t df = (uint8_t)(getLE32(p + 28) & 3u);
        if (st < 1) st = 1; else if (st > 100) st = 100;
        if (mx < st) mx = st; else if (mx > 100) mx = 100;
        if (best < 0) best = 0;
        if (wins < 0) wins = 0;
        if (sunk < 0) sunk = 0;
        if (lth < 0 || lth >= MAX_THEATERS) lth = 0;
        gSlots[i] = {used, st, mx, best, wins, sunk, lth, df};
        if (used) anyUsed = true;
    }
    if (!gSlots[gActiveSlot].used && anyUsed) {
        for (int i = 0; i < SAVE_SLOTS; ++i) if (gSlots[i].used) { gActiveSlot = i; break; }
    }
    syncActiveSlotGlobals();
    return anyUsed;
}

static bool saveProgress(int curStage, int bestScore, bool audioOn, int theaterOverride = -1) {
    if (gActiveSlot < 0 || gActiveSlot >= SAVE_SLOTS) gActiveSlot = 0;
    if (curStage < 1) curStage = 1; else if (curStage > 100) curStage = 100;
    if (bestScore < 0) bestScore = 0;
    SaveSlot& s = gSlots[gActiveSlot];
    s.used = true;
    s.stage = curStage;
    if (curStage > s.maxStage) s.maxStage = curStage;
    if (bestScore > s.bestScore) s.bestScore = bestScore;
    if (theaterOverride >= 0 && theaterOverride < MAX_THEATERS) {
        s.lastTheater = theaterOverride;
        gLastSavedTheater = theaterOverride;
    } else if (gLastSavedTheater >= 0 && gLastSavedTheater < MAX_THEATERS) {
        s.lastTheater = gLastSavedTheater;
    }
    return writeAllSaveSlots(audioOn);
}

static void deleteSaveSlot(int idx, bool audioOn) {
    if (idx < 0 || idx >= SAVE_SLOTS) return;
    clearSlotData(idx);
    if (gActiveSlot == idx) {
        for (int i = 0; i < SAVE_SLOTS; ++i) {
            if (gSlots[i].used) { gActiveSlot = i; break; }
        }
    }
    writeAllSaveSlots(audioOn);
}

static void resetProgress(bool audioOn) {
    clearSlotData(gActiveSlot);
    saveProgress(1, 0, audioOn, 0);
}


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
static int8_t*  gMenuBgmBuf = nullptr;
static uint32_t gMenuBgmLen = 0;
static uint16_t gMenuBgmRate = 10000;
static int      gMenuBgmCh = -1;
static int      gMenuBgmFreeDelay = 0;
static bool gInMenuMode = true;
static bool gSkirmishRun = false;
static bool gWantReplayIntro = false;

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

static void tickMenuBgmMem() {
    if (gMenuBgmFreeDelay > 0 && --gMenuBgmFreeDelay == 0) {
        if (gMenuBgmCh < 0 && gMenuBgmBuf != nullptr) {
            std::free(gMenuBgmBuf);
            gMenuBgmBuf = nullptr;
            gMenuBgmLen = 0;
        }
    }
}

static void stopMenuBgm() {
    if (gMenuBgmCh >= 0) {
        soundKill(gMenuBgmCh);
        gMenuBgmCh = -1;
        // Wait 3 frames before freeing RAM so ARM7 FIFO finishes stopping DMA cleanly
        if (gMenuBgmBuf != nullptr) gMenuBgmFreeDelay = 3;
    } else if (gMenuBgmBuf != nullptr && gMenuBgmFreeDelay == 0) {
        gMenuBgmFreeDelay = 1;
    }
}

static void startMenuBgm() {
    if (!gAudioOn) return;
    if (gMenuBgmCh >= 0) return;

    // Reuse already-loaded buffer if still resident in RAM
    if (gMenuBgmBuf != nullptr && gMenuBgmLen >= 64) {
        gMenuBgmFreeDelay = 0;
        gMenuBgmCh = soundPlaySample(gMenuBgmBuf, SoundFormat_8Bit, gMenuBgmLen, gMenuBgmRate, 108, 64, true, 0);
        return;
    }

    if (!gSfxFile || (uint32_t)SFX_BGM_MAIN_MENU >= gSfxCount) return;
    const SfxPakEntry& e = gSfxTable[SFX_BGM_MAIN_MENU];
    if (e.flags == 0 || e.len < 64) return;

    // Stream full track into Main RAM only while in Main Menu (gracefully steps down if heap tight)
    uint32_t want = e.len & ~3u;
    if (want > 2050000u) want = 2050000u;
    int8_t* buf = nullptr;
    while (want >= 131072u && !buf) {
        buf = (int8_t*)std::malloc(want);
        if (!buf) want = (want * 3u / 4u) & ~3u;
    }
    if (!buf) return;

    std::fseek(gSfxFile, (long)e.offset, SEEK_SET);
    uint32_t got = (uint32_t)std::fread(buf, 1, want, gSfxFile);
    got &= ~3u;
    if (got < 64) {
        std::free(buf);
        return;
    }
    DC_FlushRange(buf, got);
    gMenuBgmBuf = buf;
    gMenuBgmLen = got;
    gMenuBgmRate = (e.rate > 0) ? e.rate : 10000;
    gMenuBgmFreeDelay = 0;
    gMenuBgmCh = soundPlaySample(gMenuBgmBuf, SoundFormat_8Bit, gMenuBgmLen, gMenuBgmRate, 108, 64, true, 0);
}

static void updateAudioAmbience(SfxId desiredWeather) {
    tickMenuBgmMem();
    if (!gAudioOn) {
        if (gAmbOceanCh >= 0)   { soundKill(gAmbOceanCh); gAmbOceanCh = -1; }
        if (gAmbWeatherCh >= 0) { soundKill(gAmbWeatherCh); gAmbWeatherCh = -1; }
        if (gRadioCh >= 0)      { soundKill(gRadioCh); gRadioCh = -1; gRadioFramesLeft = 0; }
        gActiveWeatherAmb = SFX_NONE;
        stopMenuBgm();
        return;
    }
    if (gInMenuMode) {
        // Silence battle ocean/storm ambience while in Main Menu so the orchestral theme plays cleanly!
        if (gAmbOceanCh >= 0)   { soundKill(gAmbOceanCh); gAmbOceanCh = -1; }
        if (gAmbWeatherCh >= 0) { soundKill(gAmbWeatherCh); gAmbWeatherCh = -1; }
        if (gRadioCh >= 0)      { soundKill(gRadioCh); gRadioCh = -1; gRadioFramesLeft = 0; }
        gActiveWeatherAmb = SFX_NONE;
        startMenuBgm();
        return;
    }
    stopMenuBgm();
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
    REG_NORTH_SEA, REG_MARIANA,
    REG_BERMUDA_GRAVEYARD, REG_CYBER_HARBOR, REG_CRYSTAL_CAVERN,
    REG_VENICE_LAGOON, REG_SOLAR_SALT_FLATS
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
    {"SVALBARD FJORD",   REG_ARCTIC,           ISL_ICEBERG,  TF_ICE,            {WX_SNOW,WX_AURORA,WX_CLEAR,WX_MIST}},
    {"ICELAND MAGMA",    REG_VOLCANIC,         ISL_VOLCANO,  TF_VOLC,           {WX_MIST,WX_NIGHT,WX_AURORA,WX_STORM}},
    {"PHANTOM SARGASSO", REG_BERMUDA_GRAVEYARD,ISL_CLIFF,    TF_BIOLUM,         {WX_MIST,WX_NIGHT,WX_STORM,WX_AURORA}},
    {"SHIPWRECK ATOLL",  REG_BERMUDA_GRAVEYARD,ISL_ATOLL,    TF_BIOLUM,         {WX_NIGHT,WX_MIST,WX_AURORA,WX_STORM}},
    {"NEON SEASTEAD",    REG_CYBER_HARBOR,     ISL_CLIFF,    TF_BIOLUM,         {WX_NIGHT,WX_STORM,WX_SUNSET,WX_AURORA}},
    {"CYBER HARBOR",     REG_CYBER_HARBOR,     ISL_CLIFF,    TF_BIOLUM,         {WX_SUNSET,WX_NIGHT,WX_MIST,WX_CLEAR}},
    {"AMETHYST SEA",     REG_CRYSTAL_CAVERN,   ISL_CLIFF,    TF_BIOLUM,         {WX_AURORA,WX_CLEAR,WX_NIGHT,WX_SUNSET}},
    {"PRISM GROTTO",     REG_CRYSTAL_CAVERN,   ISL_ATOLL,    TF_BIOLUM,         {WX_CLEAR,WX_AURORA,WX_SUNSET,WX_NIGHT}},
    {"VENICE LAGOON",    REG_VENICE_LAGOON,    ISL_TROPICAL, 0,                 {WX_CLEAR,WX_SUNSET,WX_MIST,WX_NIGHT}},
    {"ADRIATIC CANALS",  REG_VENICE_LAGOON,    ISL_TROPICAL, 0,                 {WX_SUNSET,WX_CLEAR,WX_NIGHT,WX_MIST}},
    {"PINK SALT FLATS",  REG_SOLAR_SALT_FLATS, ISL_ATOLL,    0,                 {WX_CLEAR,WX_SUNSET,WX_CLEAR,WX_NIGHT}},
    {"FLAMINGO SHOALS",  REG_SOLAR_SALT_FLATS, ISL_TROPICAL, 0,                 {WX_SUNSET,WX_CLEAR,WX_CLEAR,WX_MIST}}
};

static const char* WX_NAME[7] = {"CLEAR","SUNSET","MIST","STORM","NIGHT","SNOW","AURORA"};
static const char* REGION_NAME[22] = {
    "ARCTIC", "ANTARCTIC", "TROPICAL", "MEDITERRANEAN", "FJORD",
    "DESERT", "VOLCANIC", "BIOLUM ABYSS", "ATLANTIC", "KELP FOREST",
    "MANGROVE", "JAPAN SEA", "CARIBBEAN", "BARRIER REEF", "ATLANTIS",
    "NORTH SEA", "MARIANA", "BERMUDA WRECK", "CYBER HARBOR",
    "CRYSTAL SEA", "VENICE LAGOON", "PINK SALT FLATS"
};

static bool regionSupportsDolphins(BiomeRegion r) {
    return r == REG_TROPICAL || r == REG_MEDITERRANEAN || r == REG_DESERT || r == REG_ATLANTIC ||
           r == REG_CARIBBEAN || r == REG_BARRIER_REEF || r == REG_ATLANTIS || r == REG_JAPAN ||
           r == REG_KELP || r == REG_VENICE_LAGOON || r == REG_SOLAR_SALT_FLATS;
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
        case REG_NORTH_SEA:         return GFX_SEABED_NORTH_SEA;
        case REG_MARIANA:           return GFX_SEABED_MARIANA;
        case REG_BERMUDA_GRAVEYARD: return GFX_SEABED_BERMUDA;
        case REG_CYBER_HARBOR:      return GFX_SEABED_CYBER;
        case REG_CRYSTAL_CAVERN:    return GFX_SEABED_CRYSTAL;
        case REG_VENICE_LAGOON:     return GFX_SEABED_VENICE;
        case REG_SOLAR_SALT_FLATS:  return GFX_SEABED_SALT_PINK;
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
            case REG_DESERT:            return GFX_ENV_DESERT_CLIFF;
            case REG_FJORD:             return GFX_ENV_FJORD_PINE_ROCK;
            case REG_BERMUDA_GRAVEYARD: return GFX_ENV_BERMUDA_WRECK_ISLAND;
            case REG_CYBER_HARBOR:      return GFX_ENV_CYBER_SEASTEAD;
            case REG_CRYSTAL_CAVERN:    return GFX_ENV_CRYSTAL_SPIRE_ISLAND;
            case REG_VENICE_LAGOON:     return GFX_ENV_VENICE_PALAZZO_ISLAND;
            case REG_SOLAR_SALT_FLATS:  return GFX_ENV_SALT_MESA_ISLAND;
            default: break;
        }
    } else if (corner == 1) {
        if (th.region == REG_NORTH_SEA || th.region == REG_ATLANTIC) return GFX_OBJ_RADAR_RIG;
        if (th.region == REG_MEDITERRANEAN || th.region == REG_FJORD) return GFX_OBJ_LIGHTHOUSE_ROCK;
        if (th.region == REG_BARRIER_REEF || th.region == REG_CARIBBEAN) return GFX_OBJ_REEF_SHOAL;
        if (th.region == REG_BERMUDA_GRAVEYARD) return GFX_OBJ_BERMUDA_OBELISK;
        if (th.region == REG_CYBER_HARBOR)      return GFX_OBJ_CYBER_BEACON_TOWER;
        if (th.region == REG_CRYSTAL_CAVERN)    return GFX_OBJ_CRYSTAL_ARCH;
        if (th.region == REG_VENICE_LAGOON)     return GFX_OBJ_VENICE_FORTRESS;
        if (th.region == REG_SOLAR_SALT_FLATS)  return GFX_OBJ_SALT_PILLARS;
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
    static const GfxId P[16] = {
        GFX_SEABED_PROP_SEAGRASS, GFX_SEABED_PROP_CORAL, GFX_SEABED_PROP_RUINS,
        GFX_SEABED_PROP_STARFISH, GFX_SEABED_PROP_VENT, GFX_SEABED_PROP_BIOLUM,
        GFX_SEABED_PROP_ARCTIC_ROCK, GFX_SEABED_PROP_ANCHOR, GFX_SEABED_PROP_GALLEON,
        GFX_SEABED_PROP_ATLANTIS_TEMPLE, GFX_SEABED_PROP_KELP_CANOPY,
        GFX_SEABED_PROP_SKULL_REEF, GFX_SEABED_PROP_CABLE_NODE, GFX_SEABED_PROP_GEODE,
        GFX_SEABED_PROP_AMPHORA, GFX_SEABED_PROP_SALT_BLOOM
    };
    return (kind >= 0 && kind < 16) ? P[kind] : GFX_SEABED_PROP_ANCHOR;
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
    static const GfxId TBL[24][4] = {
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
        {GFX_WILDLIFE_OARFISH_0,    GFX_WILDLIFE_OARFISH_1,    GFX_WILDLIFE_OARFISH_2,    GFX_WILDLIFE_OARFISH_3},
        {GFX_WILDLIFE_KRAKEN_0,     GFX_WILDLIFE_KRAKEN_1,     GFX_WILDLIFE_KRAKEN_2,     GFX_WILDLIFE_KRAKEN_3},
        {GFX_WILDLIFE_SEADRAGON_0,  GFX_WILDLIFE_SEADRAGON_1,  GFX_WILDLIFE_SEADRAGON_2,  GFX_WILDLIFE_SEADRAGON_3}
    };
    return (sp >= 0 && sp < 24) ? TBL[sp][f] : GFX_WILDLIFE_WHALE_0;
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



// =========================================================================
// CINEMATIC 3D CAMERA + 16 MISSILE-ZOOM SITUATIONS + BULLET-TIME SLOW-MO
// =========================================================================
enum CamMode { CAM_TACTICAL = 0, CAM_MISSILE_FOLLOW, CAM_IMPACT_SLOWMO, CAM_RETURN };

enum MissileZoomSit : uint8_t {
    MZS_NONE = 0,
    MZS_VLS_BOOST,       // 01. VLS launch & booster ignition
    MZS_STAGE_SEP,       // 02. Booster stage separation & tumble
    MZS_MACH_CONE,       // 03. Supersonic cruise & Prandtl-Glauert Mach cone
    MZS_HIGH_G_BANK,     // 04. High-G evasive banking curve
    MZS_CLOUD_PIERCE,    // 05. Cloud/fog occlusion flash
    MZS_STORM_TURB,      // 06. Storm turbulence, rain & lightning jitter
    MZS_THERMAL_FLIR,    // 07. Thermal FLIR (IR) optical lock
    MZS_FLARE_COUNTER,   // 08. Enemy decoy flare countermeasures
    MZS_FLAK_DAMAGE,     // 09. AA flak graze, sparks & engine dark smoke
    MZS_TERMINAL_DIVE,   // 10. Steep terminal nose-dive & aero heat glow
    MZS_SEA_SKIM,        // 11. Low sea-skimming approach & hydro-spray wake
    MZS_DIRECT_HIT,      // 12. Direct armor hit (Bullet-Time)
    MZS_KILL_CAM,        // 13. Fatal ship-sinking Kill-Cam
    MZS_MINE_CHAIN,      // 14. Sea mine 3x3 chain detonation
    MZS_CRATE_HIT,       // 15. Supply crate hit & repair/reload
    MZS_SPLASH_MISS      // 16. Hydro-splash miss
};

enum ZoomCamAngle : uint8_t {
    ZCA_CHASE = 0,       // Over-the-shoulder dynamic tail chase
    ZCA_NOSE_DIVE,       // High dramatic plunge tracking
    ZCA_SIDE_TRACK,      // Long-range telephoto optical side track
    ZCA_FLIR_LOCK        // Tight Thermal FLIR (IR) target lock
};

static const char* MZS_LABEL[17] = {
    "MISSILE FOLLOW-CAM",
    "01:VLS BOOST IGNITION",
    "02:BOOSTER SEPARATION",
    "03:SUPERSONIC MACH CONE",
    "04:HIGH-G EVASIVE BANK",
    "05:CLOUD OCCLUSION!",
    "06:STORM TURBULENCE!",
    "07:THERMAL FLIR (IR)",
    "08:FLARE COUNTERMEASURES",
    "09:AA FLAK GRAZE!",
    "10:TERMINAL NOSE-DIVE",
    "11:SEA-SKIM HYDRO LOCK",
    "12:DIRECT ARMOR HIT!",
    "13:FATAL KILL-CAM!",
    "14:SEA MINE 3X3 CHAIN!",
    "15:SUPPLY CRATE HIT!",
    "16:HYDRO-SPLASH MISS!"
};

static const char* ZCA_LABEL[4] = { "CHASE", "DIVE", "OPTIC", "FLIR" };

struct Camera3D {
    CamMode mode = CAM_TACTICAL;
    bool mode25D = true;       // Default rich 2.5D perspective (toggleable to TOP)
    bool followEnabled = true; // Cinematic missile follow-cam ON by default

    float zoom = 1.0f;         // Current smooth zoom [1.0 .. 2.8]
    float targetZoom = 1.0f;
    float panX = 0.0f;
    float panZ = 0.0f;

    float eyeX = 0.0f, eyeY = 8.0f, eyeZ = 5.4f;
    float tgtX = 0.0f, tgtY = 0.0f, tgtZ = 0.35f;

    int   trackMissileIdx = -1;
    MissileZoomSit curSit = MZS_NONE;
    ZoomCamAngle   zoomAngle = ZCA_CHASE;
    bool  flirActive = false;
    float cloudWash = 0.0f;
    float zoomJitter = 0.0f;
    float telemAlt = 0.0f;
    float telemMach = 1.0f;
    float telemZoomX = 40.0f;

    float impactX = 0.0f, impactZ = 0.0f;
    float impactTimer = 0.0f;
    float impactDur = 1.0f;
    float returnTimer = 0.0f;
    float timeScale = 1.0f;    // Drops to 0.20-0.34f during bullet-time impact slow-mo!
    float letterbox = 0.0f;

    void computeTacticalPose(float& outEx, float& outEy, float& outEz,
                             float& outTx, float& outTy, float& outTz) const {
        float maxPan = (zoom > 1.02f) ? (BOARD_HALF * (1.0f - 1.0f / zoom) + 0.55f) : 0.0f;
        float px = clampf(panX, -maxPan, maxPan);
        float pz = clampf(panZ, -maxPan, maxPan);
        outTx = px;
        outTy = 0.0f;
        outTz = pz + 0.34f / zoom;
        if (mode25D) {
            float dist = 9.8f / zoom;
            outEx = outTx;
            outEy = dist * 0.79f;
            outEz = outTz + dist * 0.61f;
        } else {
            float dist = 9.4f / zoom;
            outEx = outTx;
            outEy = dist * 0.985f;
            outEz = outTz + dist * 0.14f;
        }
    }

    void snapToTactical() {
        mode = CAM_TACTICAL;
        trackMissileIdx = -1;
        curSit = MZS_NONE;
        flirActive = false;
        cloudWash = 0.0f;
        zoomJitter = 0.0f;
        impactTimer = 0.0f;
        returnTimer = 0.0f;
        timeScale = 1.0f;
        letterbox = 0.0f;
        computeTacticalPose(eyeX, eyeY, eyeZ, tgtX, tgtY, tgtZ);
    }

    void adjustZoom(float delta) {
        targetZoom = clampf(targetZoom + delta, 1.0f, 2.8f);
        if (targetZoom <= 1.05f) { panX *= 0.65f; panZ *= 0.65f; }
    }

    void cycleZoomAngle(int dir) {
        int a = ((int)zoomAngle + dir + 4) & 3;
        zoomAngle = (ZoomCamAngle)a;
        flirActive = (zoomAngle == ZCA_FLIR_LOCK);
    }

    void cancelCinematic() {
        if (mode != CAM_TACTICAL) {
            mode = CAM_RETURN;
            trackMissileIdx = -1;
            curSit = MZS_NONE;
            flirActive = false;
            cloudWash = 0.0f;
            zoomJitter = 0.0f;
            impactTimer = 0.0f;
            returnTimer = 0.25f;
            timeScale = 1.0f;
        }
    }
};

static Camera3D gCam;

struct Ship { int id; ShipClass cls; const char* name; int len; int c0, r0; bool horiz; float sinkAnim; };
struct SeaFeature { int c, r; int kind; bool triggered; bool revealed; int turnsLeft; };
struct Missile {
    bool active, enemy, salvo;
    float sx, sy, tx, ty;
    int tc, tr;
    float prog, dur, smokeAcc;
    float bankDir, arcPeak;
    bool hasBoosterSep, hasMachCone, hasHighGBank, hasCloudPierce;
    bool hasFlares, hasFlakGraze, hasSeaSkim;
    bool didBoosterSep, didFlares, didCloudFlash, didSkimFx;
};
struct Torpedo { bool active, enemy; int col; float gy; int stopRow; bool hitTarget; };
struct JetFlight { bool active, enemy; int row; int pendingCols[4]; int pendingCount; float prog; };
struct FallingBomb { bool active, enemy, isLast; int col, row; float yH, prog; };
struct SatSweep { bool active, enemy, doneReveal; float prog; };
struct VisualFx { bool active, onPlayer; int kind; float gx, gy, yH, prog, scale; bool enemyTint; };
struct SeabedProp { float x, y; int kind; };
struct MarineCritter { float x, y, ang, spd; int species; float phase; };
struct FishSchool { float x, y, ang, spd; int kind; float phase; };
struct SeabedCrab { float x, y, ang, spd; int kind; };
struct SkyBird { float x, y, ang, spd, wing; int kind; };
struct Dolphin { float x, y, ang, spd, jumpT, cd; bool breachSplash; };
struct PatrolVessel { float x, y, ang; int wp, kind; };
struct Heli { float x, y, ang; int wp; };
struct WeatherDrop { float x, y, spd; };
struct SkyCloud { float x, y, spd, sc; int kind; };
struct AmbientSeaObj { float wx, wz, phase, sc; GfxId gfx; };
struct Whitecap { float wx, wz, spd, phase; };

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
    float   enemyBurnDelay[MAX_GRID][MAX_GRID];
    float   playerBurnDelay[MAX_GRID][MAX_GRID];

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
    int followCamCooldown = 0;

    float timeSec = 0.0f, wxPhase = 0.0f, radarDeg = 0.0f;
    float shakeMag = 0.0f, alertFlash = 0.0f, lightningFlash = 0.0f;
    float nextLightning = 5.0f, nextChatter = 14.0f, nextWildlifeSfx = 7.5f, nextAtmoSfx = 6.5f, nextFireSfx = 5.5f;

    char ticker[56];

    Missile missiles[MAX_MISSILES];
    Torpedo torps[MAX_TORPS];
    JetFlight jets[MAX_JETS];
    FallingBomb bombs[MAX_BOMBS];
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
    SkyCloud clouds[MAX_CLOUDS];
    AmbientSeaObj seaObjs[MAX_SEA_OBJS]; int seaObjCount = 0;
    Whitecap whitecaps[MAX_WHITECAPS];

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

    float cellWorld() const { return BOARD_SPAN / (float)gridN; }
    float gridToWorldX(float gx) const { return -BOARD_HALF + gx * cellWorld(); }
    float gridToWorldZ(float gy) const { return -BOARD_HALF + gy * cellWorld(); }

    void missilePos3D(const Missile& m, float p, float& outX, float& outY, float& outZ) const {
        float bx = gridToWorldX(lerpf(m.sx, m.tx, p));
        float bz = gridToWorldZ(lerpf(m.sy, m.ty, p));
        float dx = gridToWorldX(m.tx) - gridToWorldX(m.sx);
        float dz = gridToWorldZ(m.ty) - gridToWorldZ(m.sy);
        float len = sqrtf(dx * dx + dz * dz);
        if (len < 0.01f) len = 1.0f;
        float sideX = -dz / len, sideZ = dx / len;

        float curve = m.hasHighGBank ? (fastSin(p * 3.14159f) * 0.56f * m.bankDir) : 0.0f;
        float baseY = fastSin(p * 3.14159f) * m.arcPeak + lerpf(0.20f, 0.04f, p);
        if (m.hasSeaSkim && p > 0.62f) {
            float sk = clampf((p - 0.62f) / 0.34f, 0.0f, 1.0f);
            baseY = lerpf(baseY, lerpf(0.22f, 0.04f, sk) + fastSin(p * 24.0f) * 0.025f, sk);
        }
        outX = bx + sideX * curve;
        outY = baseY;
        outZ = bz + sideZ * curve;
    }

    int scaleScoreByDiff(int pts) const {
        if (gDifficulty == DIFF_EASY)    return (pts * 3) / 4;
        if (gDifficulty == DIFF_HARD)    return (pts * 3) / 2;
        if (gDifficulty == DIFF_EXTREME) return (pts * 9) / 4;
        return pts;
    }

    int maxPlayerHitsPerTurn() const {
        if (gDifficulty == DIFF_EASY)    return 3; // Up to 2 bonus shots!
        if (gDifficulty == DIFF_EXTREME) return 1; // Strict 1 shot per turn!
        return 2;                                  // Standard 1 bonus shot
    }

    void avoidSunkenShips(float& nx, float& ny, float& ang, float padNorm) const {
        const Ship* ships = showPlayerOnBot ? playerShips : enemyShips;
        int sCnt = showPlayerOnBot ? playerShipCount : enemyShipCount;
        const uint8_t (*board)[MAX_GRID] = showPlayerOnBot ? playerHits : enemyFog;
        float invN = 1.0f / (float)gridN;

        for (int s = 0; s < sCnt; ++s) {
            if (ships[s].sinkAnim <= 0.0f && !isShipSunk(ships[s], board)) continue;
            float x0 = ships[s].c0 * invN - padNorm;
            float x1 = (ships[s].c0 + (ships[s].horiz ? ships[s].len : 1)) * invN + padNorm;
            float y0 = ships[s].r0 * invN - padNorm;
            float y1 = (ships[s].r0 + (ships[s].horiz ? 1 : ships[s].len)) * invN + padNorm;
            float scx = (x0 + x1) * 0.5f;
            float scy = (y0 + y1) * 0.5f;

            // 1. Hard exclusion: immediately push outside sunken ship footprint
            if (nx >= x0 && nx <= x1 && ny >= y0 && ny <= y1) {
                float dL = nx - x0, dR = x1 - nx, dT = ny - y0, dB = y1 - ny;
                float m = dL; int side = 0;
                if (dR < m) { m = dR; side = 1; }
                if (dT < m) { m = dT; side = 2; }
                if (dB < m) { m = dB; side = 3; }
                if (side == 0)      { nx = x0 - 0.008f; ang = 3.14159f + (ny < scy ? -0.35f : 0.35f); }
                else if (side == 1) { nx = x1 + 0.008f; ang = (ny < scy ? -0.35f : 0.35f); }
                else if (side == 2) { ny = y0 - 0.008f; ang = -1.5708f + (nx < scx ? -0.35f : 0.35f); }
                else                { ny = y1 + 0.008f; ang =  1.5708f + (nx < scx ?  0.35f : -0.35f); }
                nx = clampf(nx, 0.04f, 0.96f);
                ny = clampf(ny, 0.04f, 0.96f);
                continue;
            }
            // 2. Smooth lookahead steering so underwater animals curve around sunken ships
            float lx = nx + fastCos(ang) * 0.048f;
            float ly = ny + fastSin(ang) * 0.048f;
            if (lx >= x0 && lx <= x1 && ly >= y0 && ly <= y1) {
                float awayAng = atan2f(ny - scy, nx - scx);
                ang = awayAng + ((nx + ny > scx + scy) ? 0.55f : -0.55f);
            }
        }
    }

    void repelAllUnderwaterFromSunkenShips() {
        for (int i = 0; i < MAX_MARINE; ++i) {
            float pad = (marine[i].species == 0 || marine[i].species == 16) ? 0.105f : 0.080f;
            avoidSunkenShips(marine[i].x, marine[i].y, marine[i].ang, pad);
        }
        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            avoidSunkenShips(schools[i].x, schools[i].y, schools[i].ang, 0.090f);
        }
        for (int i = 0; i < MAX_CRABS; ++i) {
            if (crabs[i].kind >= 0) avoidSunkenShips(crabs[i].x, crabs[i].y, crabs[i].ang, 0.056f);
        }
        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            if (dolphins[i].jumpT < 0.0f) avoidSunkenShips(dolphins[i].x, dolphins[i].y, dolphins[i].ang, 0.082f);
        }
    }

    void shuffleSessionTheaters() {
        for (int i = 0; i < MAX_THEATERS; ++i) theaterOrder[i] = i;
        for (int i = MAX_THEATERS - 1; i > 0; --i) {
            int j = rndInt(i + 1);
            int tmp = theaterOrder[i]; theaterOrder[i] = theaterOrder[j]; theaterOrder[j] = tmp;
        }
        // Guarantee players experience at least 2 of the 5 brand-new biomes (indices 55..64) in their first 4 stages!
        int placedNew = 0;
        for (int slot = 0; slot < 4 && placedNew < 2; ++slot) {
            if (theaterOrder[slot] >= 55) { placedNew++; continue; }
            if (slot == 0 || slot == 2) {
                for (int k = 4; k < MAX_THEATERS; ++k) {
                    if (theaterOrder[k] >= 55) {
                        int tmp = theaterOrder[slot]; theaterOrder[slot] = theaterOrder[k]; theaterOrder[k] = tmp;
                        placedNew++;
                        break;
                    }
                }
            }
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
                case REG_ATLANTIS:          k = (i == 0) ? 9 : ((i % 2 == 0) ? 2 : 5); break;
                case REG_MARIANA:           k = (i % 2 == 0) ? 4 : 5; break;
                case REG_BERMUDA_GRAVEYARD: k = (i % 3 == 0) ? 11 : ((i % 3 == 1) ? 8 : 7); break;
                case REG_CYBER_HARBOR:      k = (i % 2 == 0) ? 12 : 5; break;
                case REG_CRYSTAL_CAVERN:    k = (i % 2 == 0) ? 13 : 5; break;
                case REG_VENICE_LAGOON:     k = (i % 3 == 0) ? 14 : ((i % 3 == 1) ? 2 : 0); break;
                case REG_SOLAR_SALT_FLATS:  k = (i % 2 == 0) ? 15 : 3; break;
                default:                    k = (i % 3 == 0) ? 6 : ((i % 3 == 1) ? 0 : 7); break;
            }
            props[i] = {0.08f + rndF() * 0.84f, 0.08f + rndF() * 0.84f, k};
        }

        static const int POOLS[22][4] = {
            {14,15,13, 4}, { 6, 4,11, 0}, {16, 3, 1, 2},
            { 8, 3, 7, 2}, { 4,11,14, 0}, {19,17, 3, 9},
            {20,21,12, 5}, {20,12,21, 5}, { 7, 0, 2,10},
            {11, 4, 2, 8}, {19, 3, 9, 8}, { 7,21, 8, 1},
            {10, 3,16, 1}, {16,17, 3, 1}, { 8, 7, 3,12},
            { 4,11, 0, 2}, {22,20,12, 5},
            {22,12, 8, 5}, {22, 1, 5, 7}, {23,22, 5, 1},
            {23, 3, 8, 7}, {23, 1, 3, 9}
        };
        for (int i = 0; i < MAX_MARINE; ++i) {
            int sp = POOLS[(int)reg][i & 3];
            marine[i] = {0.08f + rndF() * 0.84f, 0.08f + rndF() * 0.84f, rndF() * 6.28f, 0.015f + rndF() * 0.018f, sp, rndF() * 6.28f};
        }

        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            int fk = 4;
            if (reg == REG_TROPICAL || reg == REG_BARRIER_REEF || reg == REG_CARIBBEAN || reg == REG_SOLAR_SALT_FLATS) fk = (i & 1) ? 5 : 2;
            else if (reg == REG_BIOLUM || reg == REG_MARIANA || reg == REG_BERMUDA_GRAVEYARD || reg == REG_CYBER_HARBOR || reg == REG_CRYSTAL_CAVERN) fk = 6;
            else if (reg == REG_ARCTIC || reg == REG_ANTARCTIC || reg == REG_FJORD || reg == REG_NORTH_SEA) fk = 4;
            else fk = (i & 1) ? 0 : 1;
            schools[i] = {0.14f + rndF() * 0.72f, 0.14f + rndF() * 0.72f, rndF() * 6.28f, 0.025f + rndF() * 0.010f, fk, rndF() * 6.28f};
        }

        for (int i = 0; i < MAX_CRABS; ++i) {
            int ck = 0;
            if (reg == REG_ARCTIC || reg == REG_ANTARCTIC) ck = -1;
            else if (reg == REG_BIOLUM || reg == REG_MARIANA || reg == REG_ATLANTIS || reg == REG_BERMUDA_GRAVEYARD || reg == REG_CRYSTAL_CAVERN) ck = 2;
            else if (reg == REG_FJORD || reg == REG_KELP || reg == REG_NORTH_SEA || reg == REG_CYBER_HARBOR) ck = 1;
            else ck = 0;
            crabs[i] = {0.14f + rndF() * 0.72f, 0.14f + rndF() * 0.72f, rndF() * 6.28f, 0.009f, ck};
        }

        int bk = 0; // 0=Seagull, 1=Parrot, 2=Toucan, 3=Albatross, 4=Flamingo
        if (reg == REG_SOLAR_SALT_FLATS || (reg == REG_VENICE_LAGOON && (stage & 1))) bk = 4;
        else if (reg == REG_MANGROVE || (reg == REG_TROPICAL && (stage & 1))) bk = 2;
        else if (reg == REG_TROPICAL || reg == REG_CARIBBEAN || reg == REG_BARRIER_REEF) bk = 1;
        else if (reg == REG_ANTARCTIC || reg == REG_VOLCANIC || reg == REG_BIOLUM || reg == REG_MARIANA || reg == REG_BERMUDA_GRAVEYARD || reg == REG_CRYSTAL_CAVERN) bk = 3;
        for (int i = 0; i < MAX_BIRDS; ++i) {
            birds[i] = {rndF(), rndF(), rndF() * 6.28f, 0.044f + rndF() * 0.020f, rndF() * 6.28f, bk};
        }

        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            dolphins[i] = {0.22f + i * 0.45f, 0.28f + i * 0.42f, rndF() * 6.28f, 0.038f, -1.0f, 1.4f + i * 2.4f, false};
        }

        // 11 patrol vessel types (6 classic + 5 brand-new biome vessels!)
        int vk = 0;
        if (reg == REG_BERMUDA_GRAVEYARD) vk = 6;
        else if (reg == REG_CYBER_HARBOR) vk = 7;
        else if (reg == REG_CRYSTAL_CAVERN) vk = 8;
        else if (reg == REG_VENICE_LAGOON) vk = 9;
        else if (reg == REG_SOLAR_SALT_FLATS) vk = 10;
        else if (reg == REG_ARCTIC || reg == REG_ANTARCTIC) vk = 1;
        else if (reg == REG_CARIBBEAN || reg == REG_ATLANTIS) vk = 4;
        else if (reg == REG_TROPICAL || reg == REG_BARRIER_REEF || reg == REG_MANGROVE) vk = 2;
        else if (reg == REG_NORTH_SEA || reg == REG_ATLANTIC || reg == REG_FJORD) vk = (stage & 1) ? 5 : 3;
        else if (reg == REG_DESERT || reg == REG_MEDITERRANEAN || reg == REG_JAPAN) vk = (stage & 1) ? 0 : 5;
        vessel = {0.15f, 0.88f, 0.0f, 0, vk};
        heli = {0.82f, 0.18f, 2.2f, 0};

        for (int i = 0; i < MAX_CLOUDS; ++i) {
            clouds[i] = {rndF(), 0.10f + i * 0.24f, 0.014f + rndF() * 0.012f, 1.35f + rndF() * 0.70f, i & 3};
        }

        // Floating ambient sea models around the visible edges of the 3D arena
        static const float RING_X[MAX_SEA_OBJS] = { -3.55f,  3.55f, -3.70f,  3.65f, -1.80f,  2.05f };
        static const float RING_Z[MAX_SEA_OBJS] = {  1.65f, -1.55f, -0.45f,  0.55f, -3.55f, -3.50f };
        seaObjCount = MAX_SEA_OBJS;
        for (int i = 0; i < MAX_SEA_OBJS; ++i) {
            GfxId gid = (i & 1) ? GFX_OBJ_BUOY : GFX_OBJ_DEBRIS;
            if (reg == REG_BERMUDA_GRAVEYARD) {
                gid = (i % 3 == 0) ? GFX_OBJ_SARGASSO_RAFT : ((i % 3 == 1) ? GFX_OBJ_DEBRIS : GFX_OBJ_BUOY);
            } else if (reg == REG_CYBER_HARBOR) {
                gid = (i % 2 == 0) ? GFX_OBJ_CYBER_DRONE_BUOY : GFX_OBJ_BUOY;
            } else if (reg == REG_CRYSTAL_CAVERN) {
                gid = GFX_OBJ_CRYSTAL_SHARD_FLOAT;
            } else if (reg == REG_VENICE_LAGOON) {
                gid = (i % 3 == 2) ? GFX_OBJ_BUOY : GFX_OBJ_VENICE_PILING;
            } else if (reg == REG_SOLAR_SALT_FLATS) {
                gid = (i % 3 == 2) ? GFX_OBJ_BUOY : GFX_OBJ_SALT_CRUST_FLOE;
            } else if ((th.flags & TF_ICE) || reg == REG_FJORD) {
                gid = (i % 3 == 0) ? GFX_ENV_ICE_DRIFT_0 : ((i % 3 == 1) ? GFX_ENV_ICE_DRIFT_1 : GFX_OBJ_BUOY);
            } else if (reg == REG_KELP || reg == REG_MANGROVE) {
                gid = (i % 3 == 0) ? GFX_OBJ_KELP_FLOTSAM : ((i % 3 == 1) ? GFX_OBJ_BUOY : GFX_OBJ_DEBRIS);
            } else if (i == 0 || i == 3) {
                gid = GFX_OBJ_BUOY;
            }
            float sc = (gid == GFX_ENV_ICE_DRIFT_0 || gid == GFX_ENV_ICE_DRIFT_1 || gid == GFX_OBJ_SARGASSO_RAFT || gid == GFX_OBJ_SALT_CRUST_FLOE) ? 0.88f : 0.58f;
            seaObjs[i] = {RING_X[i] + (rndF() - 0.5f) * 0.45f, RING_Z[i] + (rndF() - 0.5f) * 0.45f,
                          rndF() * 6.28f, sc, gid};
        }
        for (int i = 0; i < MAX_WHITECAPS; ++i) {
            whitecaps[i] = { -6.5f + rndF() * 13.0f, -6.5f + rndF() * 13.0f, 0.25f + rndF() * 0.28f, rndF() * 6.28f };
        }
    }

    void preloadStageVRAM() {
        resetStageVRAM();
        if (!gNitroOk || gGfxCount == 0) return;

        const TheaterDef& th = curTheater();
        bool hasStorm = false, hasSnow = false, hasNight = false;
        for (int w = 0; w < 4; ++w) {
            if (th.wx[w] == WX_STORM) hasStorm = true;
            if (th.wx[w] == WX_SNOW)  hasSnow  = true;
            if (th.wx[w] == WX_NIGHT || th.wx[w] == WX_MIST || th.wx[w] == WX_STORM) hasNight = true;
        }

        // PRIORITY 1: Endless Ocean World (Seabed, Ocean, Sunlit Caustics)
        ensureTex3D(seabedForRegion(th.region), true);
        ensureTex3D(GFX_TEX_OCEAN_DEEP, true);
        ensureTex3D(GFX_VFX_SEABED_CAUSTICS, true);

        // PRIORITY 2: All Warships on Stage (Intact + Sunk)
        for (int i = 0; i < playerShipCount; ++i) {
            ensureTex3D(shipGfxFor(playerShips[i].cls, false, 0));
            ensureTex3D(shipGfxFor(playerShips[i].cls, false, 1));
        }
        for (int i = 0; i < enemyShipCount; ++i) {
            ensureTex3D(shipGfxFor(enemyShips[i].cls, true, 0));
            ensureTex3D(shipGfxFor(enemyShips[i].cls, true, 1));
        }

        // PRIORITY 3: Living Maritime Ecosystem & ALL Stage Models (Guaranteed VRAM before secondary VFX!)
        ensureTex3D(landmarkForTheater(th, 0));
        ensureTex3D(landmarkForTheater(th, 1));
        static const GfxId VESSELS[11] = {
            GFX_OBJ_RHIB_PATROL, GFX_OBJ_ARCTIC_ICEBREAKER, GFX_OBJ_TROPICAL_CATAMARAN,
            GFX_OBJ_CARGO_TANKER, GFX_OBJ_SAILING_SCHOONER, GFX_OBJ_FUEL_BARGE,
            GFX_OBJ_GHOST_FRIGATE, GFX_OBJ_CYBER_HYDROFOIL, GFX_OBJ_CRYSTAL_SKIFF,
            GFX_OBJ_VENICE_GONDOLA, GFX_OBJ_SALT_HARVESTER
        };
        ensureTex3D(VESSELS[vessel.kind % 11]);
        for (int i = 0; i < seaObjCount; ++i) ensureTex3D(seaObjs[i].gfx);
        for (int i = 0; i < propCount; ++i) ensureTex3D(seabedPropGfx(props[i].kind));

        if (regionSupportsDolphins(th.region)) {
            static const GfxId DJ6[6] = {GFX_ANIM_DOLPHIN_0,GFX_ANIM_DOLPHIN_1,GFX_ANIM_DOLPHIN_3,GFX_ANIM_DOLPHIN_5,GFX_ANIM_DOLPHIN_6,GFX_ANIM_DOLPHIN_7};
            static const GfxId DS[4]  = {GFX_WILDLIFE_DOLPHIN_SWIM_0,GFX_WILDLIFE_DOLPHIN_SWIM_1,GFX_WILDLIFE_DOLPHIN_SWIM_2,GFX_WILDLIFE_DOLPHIN_SWIM_3};
            for (int i = 0; i < 6; ++i) ensureTex3D(DJ6[i]);
            for (int i = 0; i < 4; ++i) ensureTex3D(DS[i]);
        }
        for (int i = 0; i < 4 && i < MAX_MARINE; ++i) {
            for (int f = 0; f < 4; ++f) ensureTex3D(wildlifeGfxFor(marine[i].species, f));
        }
        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            ensureTex3D(fishGfxFor(schools[i].kind, 1));
            ensureTex3D(fishGfxFor(schools[i].kind, 2));
        }
        if (crabs[0].kind >= 0) {
            GfxId cid = (crabs[0].kind == 2) ? GFX_WILDLIFE_NAUTILUS : ((crabs[0].kind == 1) ? GFX_WILDLIFE_LOBSTER : GFX_WILDLIFE_CRAB);
            ensureTex3D(cid);
        }
        static const GfxId GULL4[4]     = {GFX_ANIM_SEAGULL_0,GFX_ANIM_SEAGULL_2,GFX_ANIM_SEAGULL_4,GFX_ANIM_SEAGULL_6};
        static const GfxId PARROT4[4]   = {GFX_ANIM_PARROT_0,GFX_ANIM_PARROT_2,GFX_ANIM_PARROT_4,GFX_ANIM_PARROT_6};
        static const GfxId TOUCAN4[4]   = {GFX_ANIM_TOUCAN_0,GFX_ANIM_TOUCAN_2,GFX_ANIM_TOUCAN_4,GFX_ANIM_TOUCAN_6};
        static const GfxId ALBAT4[4]    = {GFX_ANIM_ALBATROSS_0,GFX_ANIM_ALBATROSS_1,GFX_ANIM_ALBATROSS_2,GFX_ANIM_ALBATROSS_3};
        static const GfxId FLAMINGO4[4] = {GFX_ANIM_FLAMINGO_0,GFX_ANIM_FLAMINGO_1,GFX_ANIM_FLAMINGO_2,GFX_ANIM_FLAMINGO_3};
        for (int f = 0; f < 4; ++f) {
            GfxId bid = (birds[0].kind == 4) ? FLAMINGO4[f]
                      : ((birds[0].kind == 2) ? TOUCAN4[f]
                      : ((birds[0].kind == 1) ? PARROT4[f]
                      : ((birds[0].kind == 3) ? ALBAT4[f] : GULL4[f])));
            ensureTex3D(bid);
        }
        if (birds[0].kind == 0) { ensureTex3D(GFX_BIRD_SEAGULL_DIVE); ensureTex3D(GFX_BIRD_SEAGULL_CATCH); }
        else if (birds[0].kind == 3) { ensureTex3D(GFX_BIRD_ALBATROSS_DIVE); ensureTex3D(GFX_BIRD_ALBATROSS_CATCH); }

        ensureTex3D(GFX_OBJ_HELI_BODY);
        ensureTex3D(GFX_OBJ_HELI_ROTOR);
        ensureTex3D(GFX_ENV_CLOUD_0); ensureTex3D(GFX_ENV_CLOUD_1);
        ensureTex3D(GFX_ENV_CLOUD_2); ensureTex3D(GFX_ENV_CLOUD_3);
        ensureTex3D(GFX_VFX_WHITECAP_FOAM);
        ensureTex3D(GFX_VFX_SINKING_FOAM);
        ensureTex3D(GFX_OBJ_RESCUE_FLARE);
        ensureTex3D(GFX_ENEMY_FLARE_BEACON);
        ensureTex3D(GFX_VFX_SMOKE_PLUME);
        if (hasNight) ensureTex3D(GFX_VFX_SEARCHLIGHT);

        // PRIORITY 4: Unlocked Weapons & Tactical Objects
        if (stage >= 15) ensureTex3D(GFX_OBJ_SEA_MINE);
        if (stage >= 20) ensureTex3D(GFX_OBJ_SUPPLY_CRATE);
        if (hasSonarUnlocked()) { ensureTex3D(GFX_OBJ_SONAR_BUOY); ensureTex3D(GFX_ENEMY_SONAR_BUOY); ensureTex3D(GFX_VFX_SONAR_WAVE); }
        if (hasTorpedoUnlocked()) { ensureTex3D(GFX_PROJ_TORPEDO); ensureTex3D(GFX_ENEMY_TORPEDO); ensureTex3D(GFX_VFX_TORPEDO_WAKE); }
        if (hasJetsUnlocked()) { ensureTex3D(GFX_VFX_FIGHTER_JET); ensureTex3D(GFX_ENEMY_JET); ensureTex3D(GFX_VFX_JET_CONTRAIL); ensureTex3D(GFX_PROJ_AERIAL_BOMB); ensureTex3D(GFX_ENEMY_AERIAL_BOMB); }
        if (hasSatelliteUnlocked()) { ensureTex3D(GFX_OBJ_SATELLITE); ensureTex3D(GFX_ENEMY_SATELLITE); }

        // PRIORITY 5: Core Combat VFX & Weather
        static const GfxId CORE_VFX[] = {
            GFX_VFX_EXP_0, GFX_VFX_EXP_1, GFX_VFX_EXP_2, GFX_VFX_EXP_3, GFX_VFX_EXP_5, GFX_VFX_EXP_7,
            GFX_VFX_SPLASH_0, GFX_VFX_SPLASH_2, GFX_VFX_SPLASH_4, GFX_VFX_SPLASH_6,
            GFX_VFX_FIRE_0, GFX_VFX_FIRE_2, GFX_VFX_FIRE_4, GFX_VFX_FIRE_6,
            GFX_VFX_SHOCKWAVE_RING, GFX_VFX_OIL_SLICK, GFX_VFX_SHIP_WAKE,
            GFX_VFX_MISS_RING, GFX_VFX_BUBBLE_CLUSTER, GFX_OBJ_LIFEBOAT,
            // True-3D Chase-Cam Missile Sprites (all 6 flight states!)
            GFX_CAM_MISSILE_BOOST_0,   GFX_CAM_MISSILE_BOOST_2,
            GFX_CAM_MISSILE_CRUISE_0,  GFX_CAM_MISSILE_CRUISE_2,
            GFX_CAM_MISSILE_BANK_L_0,  GFX_CAM_MISSILE_BANK_R_0,
            GFX_CAM_MISSILE_DIVE_0,    GFX_CAM_MISSILE_DIVE_2,
            GFX_CAM_MISSILE_DAMAGED_0, GFX_CAM_MISSILE_DAMAGED_2,
            // Overhead/Side Tactical Missiles & Rockets
            GFX_PROJ_CRUISE_MISSILE_0, GFX_PROJ_CRUISE_MISSILE_2,
            GFX_PROJ_CRUISE_MISSILE_DIVE_0, GFX_PROJ_CRUISE_MISSILE_DIVE_2,
            GFX_PROJ_CRUISE_MISSILE_BOOST_0,
            GFX_PROJ_CRUISE_MISSILE_BANK_0,
            GFX_PROJ_CRUISE_MISSILE_DAMAGED_0,
            GFX_PROJ_SALVO_ROCKET_0, GFX_PROJ_SALVO_ROCKET_BOOST_0, GFX_PROJ_SALVO_ROCKET_DIVE_0,
            GFX_ENEMY_CRUISE_MISSILE_0, GFX_ENEMY_CRUISE_MISSILE_BOOST_0, GFX_ENEMY_CRUISE_MISSILE_DIVE_0,
            GFX_ENEMY_SALVO_ROCKET_0, GFX_ENEMY_SALVO_ROCKET_DIVE_0,
            // Missile Zoom Situation VFX
            GFX_VFX_MISSILE_FLAME_0, GFX_VFX_MISSILE_FLAME_2, GFX_VFX_THRUSTER_PLUME,
            GFX_VFX_MISSILE_LAUNCH_0, GFX_VFX_MISSILE_LAUNCH_2,
            GFX_VFX_MISSILE_SMOKE_0, GFX_VFX_MISSILE_SMOKE_2,
            GFX_VFX_MISSILE_BOOSTER_SEP_0, GFX_VFX_MISSILE_BOOSTER_SEP_2,
            GFX_VFX_MISSILE_MACH_CONE_0,   GFX_VFX_MISSILE_MACH_CONE_2,
            GFX_VFX_MISSILE_FLARE_0,       GFX_VFX_MISSILE_FLARE_2,
            GFX_VFX_MISSILE_HEAT_GLOW_0,   GFX_VFX_MISSILE_HEAT_GLOW_2,
            GFX_VFX_MISSILE_DMG_SMOKE_0,   GFX_VFX_MISSILE_DMG_SMOKE_2,
            GFX_VFX_MISSILE_WATER_SKIM_0,  GFX_VFX_MISSILE_WATER_SKIM_2,
            GFX_VFX_EMBER_SPARK, GFX_VFX_MIST_BANK
        };
        for (unsigned i = 0; i < sizeof(CORE_VFX) / sizeof(CORE_VFX[0]); ++i) ensureTex3D(CORE_VFX[i]);
        if (hasSnow)  { ensureTex3D(GFX_VFX_SNOWFLAKE_0); ensureTex3D(GFX_VFX_SNOWFLAKE_1); }
        if (hasStorm) { ensureTex3D(GFX_VFX_RAIN_STREAK); ensureTex3D(GFX_VFX_LIGHTNING_BOLT); }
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

    void spawnFx(bool onPlayer, int kind, float gx, float gy, float scale = 1.0f, bool enemyTint = false, float yH = 0.08f) {
        for (int i = 0; i < MAX_FX; ++i) {
            if (!fx[i].active) { fx[i] = {true, onPlayer, kind, gx, gy, yH, 0.0f, scale, enemyTint}; return; }
        }
    }

    void initStage(int newStage, bool persistSave = true, int forcedTheater = -1) {
        stage = (newStage < 1) ? 1 : (newStage > 100 ? 100 : newStage);
        if (forcedTheater >= 0 && forcedTheater < MAX_THEATERS) theaterIdx = forcedTheater;
        else theaterIdx = theaterOrder[(stage - 1) % MAX_THEATERS];
        gLastSavedTheater = theaterIdx;
        gridN = gridForStage(stage);
        std::memset(enemyFog, 0, sizeof(enemyFog));
        std::memset(playerHits, 0, sizeof(playerHits));
        std::memset(enemyBurnDelay, 0, sizeof(enemyBurnDelay));
        std::memset(playerBurnDelay, 0, sizeof(playerBurnDelay));
        std::memset(missiles, 0, sizeof(missiles));
        std::memset(torps, 0, sizeof(torps));
        std::memset(jets, 0, sizeof(jets));
        std::memset(bombs, 0, sizeof(bombs));
        std::memset(fx, 0, sizeof(fx));
        sat = {false, false, false, 0.0f};

        placeFleet(enemyShips, enemyShipCount);
        placeFleet(playerShips, playerShipCount);
        configureBiomeEcosystem();

        featureCount = 0;
        int minesToPlace = 0;
        int cratesToPlace = 0;
        int crateTurns = 7;
        if (gDifficulty == DIFF_EASY) {
            minesToPlace  = (stage >= 40) ? 1 : 0;
            cratesToPlace = (stage >= 55) ? 2 : ((stage >= 20) ? 1 : 0);
            crateTurns    = 10;
        } else if (gDifficulty == DIFF_NORMAL) {
            minesToPlace  = (stage >= 30) ? (2 + (stage % 2)) : 0;
            cratesToPlace = (stage >= 55) ? 1 : 0;
            crateTurns    = 7;
        } else if (gDifficulty == DIFF_HARD) {
            minesToPlace  = (stage >= 45) ? (3 + (stage % 2)) : ((stage >= 20) ? (2 + (stage % 2)) : 0);
            cratesToPlace = (stage >= 55) ? 1 : 0;
            crateTurns    = 5;
        } else { // DIFF_EXTREME
            minesToPlace  = (stage >= 40) ? (4 + (stage % 2)) : ((stage >= 15) ? (3 + (stage % 2)) : 0);
            cratesToPlace = (stage >= 55) ? 1 : 0;
            crateTurns    = 4;
        }
        for (int tries = 0; tries < 100 && (minesToPlace > 0 || cratesToPlace > 0) && featureCount < MAX_FEATURES; ++tries) {
            int c = rndInt(gridN), r = rndInt(gridN);
            bool busy = false;
            for (int i = 0; i < enemyShipCount; ++i) if (shipContains(enemyShips[i], c, r)) busy = true;
            for (int i = 0; i < featureCount; ++i) if (features[i].c == c && features[i].r == r) busy = true;
            if (busy) continue;
            if (minesToPlace > 0) { features[featureCount++] = {c, r, 0, false, false, 99}; minesToPlace--; }
            else if (cratesToPlace > 0) { features[featureCount++] = {c, r, 1, false, true, crateTurns}; cratesToPlace--; }
        }

        int startCh = (gDifficulty == DIFF_EASY) ? 2 : 1;
        charges[W_CANNON]  = 99;
        charges[W_SONAR]   = hasSonarUnlocked()     ? startCh : 0;
        charges[W_TORPEDO] = hasTorpedoUnlocked()   ? startCh : 0;
        charges[W_SALVO]   = hasSalvoUnlocked()     ? startCh : 0;
        charges[W_JETS]    = hasJetsUnlocked()      ? startCh : 0;
        charges[W_SAT]     = hasSatelliteUnlocked() ? startCh : 0;
        activeWeapon = W_CANNON;

        enemyCharges[W_CANNON] = 99;
        if (gDifficulty == DIFF_EASY) {
            enemyCharges[W_SONAR]   = (stage >= 70) ? 1 : 0;
            enemyCharges[W_TORPEDO] = (stage >= 74) ? 1 : 0;
            enemyCharges[W_SALVO]   = (stage >= 78) ? 1 : 0;
            enemyCharges[W_JETS]    = (stage >= 82) ? 1 : 0;
            enemyCharges[W_SAT]     = (stage >= 86) ? 1 : 0;
            enemySpecialCd = 2;
        } else if (gDifficulty == DIFF_NORMAL) {
            enemyCharges[W_SONAR]   = (stage >= 76) ? 2 : ((stage >= 60) ? 1 : 0);
            enemyCharges[W_TORPEDO] = (stage >= 80) ? 2 : ((stage >= 64) ? 1 : 0);
            enemyCharges[W_SALVO]   = (stage >= 84) ? 2 : ((stage >= 68) ? 1 : 0);
            enemyCharges[W_JETS]    = (stage >= 88) ? 2 : ((stage >= 72) ? 1 : 0);
            enemyCharges[W_SAT]     = (stage >= 76) ? 1 : 0;
            enemySpecialCd = 1;
        } else if (gDifficulty == DIFF_HARD) {
            enemyCharges[W_SONAR]   = (stage >= 60) ? 2 : ((stage >= 40) ? 1 : 0);
            enemyCharges[W_TORPEDO] = (stage >= 64) ? 2 : ((stage >= 44) ? 1 : 0);
            enemyCharges[W_SALVO]   = (stage >= 68) ? 2 : ((stage >= 48) ? 1 : 0);
            enemyCharges[W_JETS]    = (stage >= 72) ? 2 : ((stage >= 52) ? 1 : 0);
            enemyCharges[W_SAT]     = (stage >= 56) ? 2 : ((stage >= 44) ? 1 : 0);
            enemySpecialCd = 1;
        } else { // DIFF_EXTREME
            enemyCharges[W_SONAR]   = (stage >= 45) ? 3 : ((stage >= 20) ? 2 : 0);
            enemyCharges[W_TORPEDO] = (stage >= 50) ? 3 : ((stage >= 24) ? 2 : 0);
            enemyCharges[W_SALVO]   = (stage >= 55) ? 3 : ((stage >= 28) ? 2 : 0);
            enemyCharges[W_JETS]    = (stage >= 60) ? 2 : ((stage >= 32) ? 1 : 0);
            enemyCharges[W_SAT]     = (stage >= 36) ? 2 : ((stage >= 24) ? 1 : 0);
            enemySpecialCd = 0;
        }

        showPlayerOnBot = false; autoReturnEnemy = false; playerTurn = true;
        status = 0; statusLockFrames = 0; enemyDelayFrames = 0; returnDelayFrames = 0;
        cursorC = gridN / 2; cursorR = gridN / 2;
        hitStreak = 0; turnHits = 0; enemyTurnNum = 0;
        shotsFired = 0; totalHits = 0; score = 0;
        followCamCooldown = 0;
        alertFlash = 0.0f; shakeMag = 0.0f;

        for (int i = 0; i < MAX_DROPS; ++i) drops[i] = {rndF(), rndF(), 0.28f + rndF() * 0.35f};

        gCam.targetZoom = 1.0f; gCam.zoom = 1.0f; gCam.panX = 0.0f; gCam.panZ = 0.0f;
        gCam.snapToTactical();
        preloadStageVRAM();

        if (!gNitroOk) {
            setTicker("NITROFS NOT LOADED - RUNNING 3D FALLBACK");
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
                case 70: setTicker("UNLOCKED: STAGE + BIOME SELECT & FREE SKIRMISH!"); break;
                default: setTicker("3D HD ENGINE READY - TAP TO FIRE | L/R ZOOM!"); break;
            }
        }
        if (persistSave) {
            saveProgress(stage, gBestScore, gAudioOn, theaterIdx);
            playRadioCat(RC_START, 2, 118);
        }
    }

    bool hasActiveProjectiles() const {
        for (int i = 0; i < MAX_MISSILES; ++i) if (missiles[i].active) return true;
        for (int i = 0; i < MAX_TORPS; ++i) if (torps[i].active) return true;
        for (int i = 0; i < MAX_JETS; ++i) if (jets[i].active) return true;
        for (int i = 0; i < MAX_BOMBS; ++i) if (bombs[i].active) return true;
        if (sat.active) return true;
        return false;
    }

    int spawnMissile(float sx, float sy, int tc, int tr, bool enemy, bool salvo) {
        const TheaterDef& th = curTheater();
        WeatherType wx = th.wx[((int)wxPhase) & 3];
        bool targetHasShip = false;
        if (!enemy) {
            for (int s = 0; s < enemyShipCount; ++s)
                if (shipContains(enemyShips[s], tc, tr)) { targetHasShip = true; break; }
        } else {
            for (int s = 0; s < playerShipCount; ++s)
                if (shipContains(playerShips[s], tc, tr)) { targetHasShip = true; break; }
        }

        for (int i = 0; i < MAX_MISSILES; ++i) {
            if (!missiles[i].active) {
                float distG = sqrtf((tc + 0.5f - sx) * (tc + 0.5f - sx) + (tr + 0.5f - sy) * (tr + 0.5f - sy));
                float dur = enemy ? (salvo ? 0.78f : 0.62f) : (salvo ? 1.05f : 0.96f);
                bool doBoosterSep = !salvo;
                bool doSeaSkim    = (!salvo && distG > 3.2f && rndInt(100) < 34);
                bool doMachCone   = (!doSeaSkim && (salvo || rndInt(100) < 62));
                bool doHighGBank  = (!salvo && rndInt(100) < 48);
                bool doCloud      = (wx == WX_MIST || wx == WX_STORM || rndInt(100) < 28);
                bool doFlares     = (targetHasShip && rndInt(100) < 75);
                bool doFlak       = ((targetHasShip || wx == WX_STORM) && rndInt(100) < 38);
                float bankDir     = (rndInt(2) == 0) ? 1.0f : -1.0f;
                float arcPeak     = doSeaSkim ? 1.35f : (salvo ? 2.45f : 2.15f);

                Missile& m = missiles[i];
                m.active = true; m.enemy = enemy; m.salvo = salvo;
                m.sx = sx; m.sy = sy; m.tx = tc + 0.5f; m.ty = tr + 0.5f;
                m.tc = tc; m.tr = tr; m.prog = 0.0f; m.dur = dur; m.smokeAcc = 0.0f;
                m.bankDir = bankDir; m.arcPeak = arcPeak;
                m.hasBoosterSep = doBoosterSep; m.hasMachCone = doMachCone;
                m.hasHighGBank = doHighGBank;   m.hasCloudPierce = doCloud;
                m.hasFlares = doFlares;         m.hasFlakGraze = doFlak;
                m.hasSeaSkim = doSeaSkim;
                m.didBoosterSep = false; m.didFlares = false;
                m.didCloudFlash = false; m.didSkimFx = false;

                spawnFx(enemy, 3, sx, sy, 1.40f, enemy, 0.20f);
                return i;
            }
        }
        return -1;
    }

    bool shouldTriggerPlayerFollowCam(const int* cols, const int* rows, int count, bool salvo) {
        if (!gCam.followEnabled || count <= 0) return false;
        bool anyShipHit = false, willSink = false, willHitMine = false;
        int shipsLeftAlive = 0, shipsSunkByShot = 0;

        for (int s = 0; s < enemyShipCount; ++s) {
            if (isShipSunk(enemyShips[s], enemyFog)) continue;
            shipsLeftAlive++;
            int remCells = 0;
            bool touched = false;
            for (int k = 0; k < enemyShips[s].len; ++k) {
                int sc = enemyShips[s].horiz ? (enemyShips[s].c0 + k) : enemyShips[s].c0;
                int sr = enemyShips[s].horiz ? enemyShips[s].r0 : (enemyShips[s].r0 + k);
                if (enemyFog[sr][sc] == 2) continue;
                bool hitNow = false;
                for (int i = 0; i < count; ++i) if (cols[i] == sc && rows[i] == sr) { hitNow = true; break; }
                if (hitNow) touched = true;
                else remCells++;
            }
            if (touched) {
                anyShipHit = true;
                if (remCells == 0) { willSink = true; shipsSunkByShot++; }
            }
        }
        for (int i = 0; i < count; ++i) {
            for (int f = 0; f < featureCount; ++f) {
                if (!features[f].triggered && features[f].kind == 0 &&
                    features[f].c == cols[i] && features[f].r == rows[i]) {
                    willHitMine = true;
                }
            }
        }

        // Truly RARE cinematic Follow-Cam (~1-2 times per entire stage) with strict cooldown!
        // Probabilities stay very low on misses and climb meaningfully only on hits, streaks, kills & victory.
        bool willWinStage = (shipsLeftAlive > 0 && shipsSunkByShot >= shipsLeftAlive);
        int chancePct = 0;
        if (willWinStage) {
            chancePct = 75;  // Memorable finale kill-cam on stage victory
        } else if (willSink || willHitMine) {
            // Sinking a ship or hitting a sea mine: 24% when ready, 8% if still in cooldown, 0% back-to-back
            chancePct = (followCamCooldown >= 3) ? 0 : ((followCamCooldown > 0) ? 8 : 24);
        } else if (anyShipHit) {
            // Direct hit: 8% base (+4% per streak up to +12% -> max 20%; Salvo 12% base), 0% during cooldown
            int streakBonus = (hitStreak < 3 ? hitStreak : 3) * 4;
            chancePct = (followCamCooldown > 0) ? 0 : ((salvo ? 12 : 8) + streakBonus);
        } else {
            // Regular miss: ultra-rare 2% (3% on Salvo), 0% during cooldown
            chancePct = (followCamCooldown > 0) ? 0 : (salvo ? 3 : 2);
        }

        if (rndInt(100) < chancePct) {
            followCamCooldown = 4; // Strict 4-shot cooldown prevents frequent/back-to-back zoom cams!
            return true;
        }
        if (followCamCooldown > 0) followCamCooldown--;
        return false;
    }

    void beginMissileZoomCam(int missileIdx) {
        if (!gCam.followEnabled || missileIdx < 0) return;
        const TheaterDef& th = curTheater();
        WeatherType wx = th.wx[((int)wxPhase) & 3];
        gCam.mode = CAM_MISSILE_FOLLOW;
        gCam.trackMissileIdx = missileIdx;
        gCam.curSit = MZS_VLS_BOOST;
        gCam.cloudWash = 0.0f;
        gCam.zoomJitter = 0.0f;
        gCam.timeScale = 1.0f;
        // Prefer iconic 3/4 Chase-Cam (70%), Dive (20%), or Side Optic (10%); FLIR auto on Night/Aurora!
        if (wx == WX_NIGHT || wx == WX_AURORA) {
            gCam.zoomAngle = ZCA_FLIR_LOCK;
            gCam.flirActive = true;
        } else {
            int r = rndInt(10);
            gCam.zoomAngle = (r < 7) ? ZCA_CHASE : ((r < 9) ? ZCA_NOSE_DIVE : ZCA_SIDE_TRACK);
            gCam.flirActive = false;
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
        int focusC = (count > 0) ? cols[0] : cursorC;
        int focusR = (count > 0) ? rows[0] : cursorR;

        while (qHead < qTail) {
            int tc = qC[qHead], tr = qR[qHead]; qHead++;
            if (vis[tr][tc]) continue;
            vis[tr][tc] = true;

            for (int f = 0; f < featureCount; ++f) {
                if (!features[f].triggered && features[f].c == tc && features[f].r == tr) {
                    features[f].triggered = true;
                    if (features[f].kind == 0) {
                        anyMine = true;
                        spawnFx(false, 0, tc + 0.5f, tr + 0.5f, 1.85f, false, 0.25f);
                        spawnFx(false, 4, tc + 0.5f, tr + 0.5f, 2.2f, false, 0.06f);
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
                if (enemyFog[tr][tc] != 2) {
                    totalHits++;
                    enemyBurnDelay[tr][tc] = 0.22f;
                }
                enemyFog[tr][tc] = 2;
                anyHit = true;
                focusC = tc; focusR = tr;
                bool sunk = isShipSunk(enemyShips[hitIdx], enemyFog);
                if (sunk) {
                    sunkShip = &enemyShips[hitIdx];
                    if (enemyShips[hitIdx].sinkAnim == 0.0f) {
                        enemyShips[hitIdx].sinkAnim = 0.01f;
                        gSlots[gActiveSlot].totalSunk++;
                        repelAllUnderwaterFromSunkenShips();
                    }
                }
                score += scaleScoreByDiff((sunk ? 250 : 100) * (1 + (hitStreak < 3 ? hitStreak : 3)));
                if (score > gBestScore) gBestScore = score;
                spawnFx(false, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.95f : 1.45f, false, 0.22f);
                spawnFx(false, 4, tc + 0.5f, tr + 0.5f, sunk ? 2.4f : 1.65f, false, 0.05f);
                shakeMag = sunk ? 0.28f : 0.16f;
            } else {
                if (enemyFog[tr][tc] != 2) enemyFog[tr][tc] = 1;
                if (!suppressMissSplashes) {
                    spawnFx(false, 1, tc + 0.5f, tr + 0.5f, 1.35f, false, 0.18f);
                    spawnFx(false, 4, tc + 0.5f, tr + 0.5f, 1.25f, false, 0.04f);
                }
            }
        }

        if (gCam.mode == CAM_MISSILE_FOLLOW) {
            gCam.mode = CAM_IMPACT_SLOWMO;
            gCam.trackMissileIdx = -1;
            gCam.impactX = gridToWorldX(focusC + 0.5f);
            gCam.impactZ = gridToWorldZ(focusR + 0.5f);
            if (sunkShip) {
                gCam.curSit = MZS_KILL_CAM;
                gCam.impactDur = 1.42f;
                gCam.timeScale = 0.20f;
            } else if (anyMine) {
                gCam.curSit = MZS_MINE_CHAIN;
                gCam.impactDur = 1.32f;
                gCam.timeScale = 0.22f;
            } else if (anyCrate && !anyHit) {
                gCam.curSit = MZS_CRATE_HIT;
                gCam.impactDur = 0.95f;
                gCam.timeScale = 0.28f;
            } else if (anyHit) {
                gCam.curSit = MZS_DIRECT_HIT;
                gCam.impactDur = 1.05f;
                gCam.timeScale = 0.24f;
            } else {
                gCam.curSit = MZS_SPLASH_MISS;
                gCam.impactDur = 0.76f;
                gCam.timeScale = 0.34f;
            }
            gCam.impactTimer = gCam.impactDur;
        }

        bool allDead = true;
        for (int s = 0; s < enemyShipCount; ++s) if (!isShipSunk(enemyShips[s], enemyFog)) { allDead = false; break; }
        if (allDead) {
            status = 1;
            statusLockFrames = 75;
            enemyDelayFrames = 0;
            returnDelayFrames = 0;
            score = ((score > 300) ? score : 300) + scaleScoreByDiff(stage * 30);
            if (score > gBestScore) gBestScore = score;
            int nextSt = (stage < 100) ? (stage + 1) : 100;
            gSlots[gActiveSlot].totalWins++;
            if (gSkirmishRun) {
                if (gBestScore > gSlots[gActiveSlot].bestScore) gSlots[gActiveSlot].bestScore = gBestScore;
                writeAllSaveSlots(gAudioOn);
            } else {
                saveProgress(nextSt, gBestScore, gAudioOn, theaterIdx);
            }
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
            } else if (anyHit && turnHits < maxPlayerHitsPerTurn()) {
                int remBonus = maxPlayerHitsPerTurn() - turnHits;
                char buf[56];
                if (sunkShip) std::snprintf(buf, sizeof(buf), "SUNK %s! +%d BONUS SHOT", sunkShip->name, remBonus);
                else std::snprintf(buf, sizeof(buf), "DIRECT HIT! STREAK X%d (+%d BONUS)", hitStreak, remBonus);
                setTicker(buf);
            } else {
                if (anyCrate && !anyHit) {
                    setTicker(repairedHull ? "HULL REPAIRED! ENEMY TURN..." : "CRATE LOOT! ENEMY TURN...");
                } else if (gDifficulty == DIFF_EXTREME) {
                    setTicker(sunkShip ? "SHIP SUNK! (EXTREME: ENEMY TURN)" : "DIRECT HIT! (EXTREME: ENEMY TURN)");
                } else {
                    setTicker("BONUS COMPLETE! ENEMY RETURNING FIRE...");
                }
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
                if (playerHits[tr][tc] != 2) playerBurnDelay[tr][tc] = 0.22f;
                playerHits[tr][tc] = 2;
                anyHit = true;
                hitShip = &playerShips[hitIdx];
                bool sunk = isShipSunk(playerShips[hitIdx], playerHits);
                if (sunk) {
                    sunkShip = &playerShips[hitIdx];
                    if (playerShips[hitIdx].sinkAnim == 0.0f) {
                        playerShips[hitIdx].sinkAnim = 0.01f;
                        repelAllUnderwaterFromSunkenShips();
                    }
                }
                spawnFx(true, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.85f : 1.35f, false, 0.22f);
                spawnFx(true, 4, tc + 0.5f, tr + 0.5f, 1.5f, true, 0.05f);
                shakeMag = sunk ? 0.26f : 0.14f;
            } else {
                if (playerHits[tr][tc] == 0 || playerHits[tr][tc] == 3) playerHits[tr][tc] = 1;
                if (!suppressMiss) spawnFx(true, 1, tc + 0.5f, tr + 0.5f, 1.25f, false, 0.16f);
            }
        }
        if (gCam.mode == CAM_MISSILE_FOLLOW && count > 0) {
            gCam.mode = CAM_IMPACT_SLOWMO;
            gCam.trackMissileIdx = -1;
            gCam.impactX = gridToWorldX(cols[0] + 0.5f);
            gCam.impactZ = gridToWorldZ(rows[0] + 0.5f);
            gCam.curSit = sunkShip ? MZS_KILL_CAM : (anyHit ? MZS_DIRECT_HIT : MZS_SPLASH_MISS);
            gCam.impactDur = sunkShip ? 1.25f : (anyHit ? 0.92f : 0.65f);
            gCam.impactTimer = gCam.impactDur;
            gCam.timeScale = anyHit ? 0.24f : 0.36f;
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
                if (gSkirmishRun) {
                    if (gBestScore > gSlots[gActiveSlot].bestScore) gSlots[gActiveSlot].bestScore = gBestScore;
                    writeAllSaveSlots(gAudioOn);
                } else {
                    saveProgress(stage, gBestScore, gAudioOn);
                }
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
        if (gDifficulty == DIFF_EASY) {
            if (stage >= 40 && (enemyTurnNum % 3 == 0)) shotCnt = 2;
            else if (stage >= 15 && (enemyTurnNum % 4 == 0)) shotCnt = 2;
        } else if (gDifficulty == DIFF_NORMAL) {
            if (stage >= 10 && (enemyTurnNum % 5 == 0)) shotCnt = 3;
            else if (stage >= 7 && (enemyTurnNum % 2 == 0)) shotCnt = 2;
            else if (stage >= 3 && (enemyTurnNum % 3 == 0)) shotCnt = 2;
        } else if (gDifficulty == DIFF_HARD) {
            if (stage >= 8 && (enemyTurnNum % 3 == 0)) shotCnt = 3;
            else if (stage >= 15 || (stage >= 2 && (enemyTurnNum % 2 == 0))) shotCnt = 2;
        } else { // DIFF_EXTREME
            if (stage >= 8 && (enemyTurnNum % 2 == 0)) shotCnt = 3;
            else if (stage >= 4 || (enemyTurnNum % 2 == 0)) shotCnt = 2;
        }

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
        int parityBonus = (gDifficulty == DIFF_EASY) ? 0 : ((gDifficulty == DIFF_NORMAL) ? 4 : ((gDifficulty == DIFF_HARD) ? 9 : 16));
        for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
            if (forbidden[r][c]) heat[r][c] = 0;
            else {
                if (playerHits[r][c] == 3) heat[r][c] += 220;
                if (activeHits == 0 && minRemLen >= 2 && ((c + r) % minRemLen) == 0) heat[r][c] += parityBonus;
            }
        }

        int aiSpecUnlock = (gDifficulty == DIFF_EASY) ? 70 : ((gDifficulty == DIFF_NORMAL) ? 60 : ((gDifficulty == DIFF_HARD) ? 40 : 20));
        if (enemySpecialCd <= 0 && stage >= aiSpecUnlock && enemyTurnNum >= 2) {
            float baseW = (gDifficulty == DIFF_EASY) ? 0.22f : ((gDifficulty == DIFF_NORMAL) ? 0.36f : ((gDifficulty == DIFF_HARD) ? 0.50f : 0.68f));
            float wChance = baseW + fminf(0.28f, (stage - aiSpecUnlock) * 0.022f);
            if (rndF() < wChance) {
                auto showFleetForEnemySpecial = [&]() {
                    enemySpecialCd = (gDifficulty == DIFF_EASY) ? 3 : ((gDifficulty == DIFF_NORMAL) ? 2 : 1);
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
                        spawnFx(true, 2, bc + 0.5f, br + 0.5f, 1.6f, true, 0.06f);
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
                        int launched = 0, firstIdx = -1;
                        for (int k = 0; k < 5; ++k) {
                            int nc = bc + dcs[k], nr = br + drs[k];
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (playerHits[nr][nc] == 0 || playerHits[nr][nc] == 3) && !forbidden[nr][nc]) {
                                int mi = spawnMissile(gridN * (0.18f + launched * 0.16f), -0.58f, nc, nr, true, true);
                                if (firstIdx < 0) firstIdx = mi;
                                launched++;
                            }
                        }
                        if (firstIdx >= 0 && followCamCooldown == 0 && rndInt(100) < 8) { followCamCooldown = 4; beginMissileZoomCam(firstIdx); }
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
        if (gDifficulty == DIFF_EASY)         optimalProb = 0.38f + fminf(0.24f, (stage - 1) * 0.015f);
        else if (gDifficulty == DIFF_HARD)    optimalProb = 0.90f + fminf(0.09f, (stage - 1) * 0.018f);
        else if (gDifficulty == DIFF_EXTREME) optimalProb = 0.99f;
        bool picked[MAX_GRID][MAX_GRID] = {};
        int launched = 0;
        for (int sh = 0; sh < shotCnt; ++sh) {
            int maxV = -1;
            for (int r = 0; r < gridN; ++r) for (int c = 0; c < gridN; ++c) {
                if (!picked[r][c] && (playerHits[r][c] == 0 || playerHits[r][c] == 3) && heat[r][c] > maxV) maxV = heat[r][c];
            }
            bool useSmart = (rndF() < optimalProb) && (maxV > 0);
            int threshPct = (stage >= 6) ? 94 : 85;
            if (gDifficulty == DIFF_EASY)         threshPct = 68;
            else if (gDifficulty == DIFF_HARD)    threshPct = 96;
            else if (gDifficulty == DIFF_EXTREME) threshPct = 99;
            int thresh = (maxV * threshPct) / 100;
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
        if (!playerTurn || hasActiveProjectiles() || gCam.mode == CAM_MISSILE_FOLLOW || gCam.mode == CAM_IMPACT_SLOWMO) return;
        if (c < 0 || c >= gridN || r < 0 || r >= gridN) return;

        if (activeWeapon == W_SONAR && charges[W_SONAR] > 0) {
            charges[W_SONAR]--; activeWeapon = W_CANNON;
            spawnFx(false, 2, c + 0.5f, r + 0.5f, 1.6f, false, 0.06f);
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
            int cnt = 0, firstIdx = -1, hitIdx = -1;
            int sCols[5], sRows[5];
            for (int k = 0; k < 5; ++k) {
                int nc = c + dcs[k], nr = r + drs[k];
                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (enemyFog[nr][nc] == 0 || enemyFog[nr][nc] == 3)) {
                    int mi = spawnMissile(gridN * (0.22f + cnt * 0.14f), gridN + 0.58f, nc, nr, false, true);
                    if (firstIdx < 0) firstIdx = mi;
                    for (int s = 0; s < enemyShipCount; ++s)
                        if (shipContains(enemyShips[s], nc, nr)) { hitIdx = mi; break; }
                    sCols[cnt] = nc; sRows[cnt] = nr;
                    cnt++;
                }
            }
            if (cnt > 0) {
                charges[W_SALVO]--; activeWeapon = W_CANNON; shotsFired++;
                playSynth(fbCannon, sizeof(fbCannon), 11800, 115);
                playRadioCat(RC_SALVO, 2, 120);
                setTicker("5-ROCKET CROSS SALVO LAUNCHED!");
                if (shouldTriggerPlayerFollowCam(sCols, sRows, cnt, true)) {
                    beginMissileZoomCam(hitIdx >= 0 ? hitIdx : firstIdx);
                }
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
        int mi = spawnMissile(gridN * 0.5f, gridN + 0.56f, c, r, false, false);
        if (shouldTriggerPlayerFollowCam(&c, &r, 1, false)) {
            beginMissileZoomCam(mi);
        }
    }

    void triggerSatellite() {
        if (status != 0 || !playerTurn || charges[W_SAT] <= 0 || sat.active) return;
        charges[W_SAT]--; activeWeapon = W_CANNON; showPlayerOnBot = false;
        sat = {true, false, false, 0.0f};
        playSynth(fbSonar, sizeof(fbSonar), 13000, 112);
        playRadioCat(RC_RECON, 2, 118, SFX_RADIO_RECON_02);
        setTicker("ORBITAL SATELLITE SCANNING OCEAN...");
    }

    void updateCamera3D(float realDt) {
        gCam.zoom = lerpf(gCam.zoom, gCam.targetZoom, clampf(realDt * 11.0f, 0.0f, 1.0f));
        float maxPan = (gCam.zoom > 1.02f) ? (BOARD_HALF * (1.0f - 1.0f / gCam.zoom) + 0.55f) : 0.0f;
        gCam.panX = clampf(gCam.panX, -maxPan, maxPan);
        gCam.panZ = clampf(gCam.panZ, -maxPan, maxPan);

        if (gCam.cloudWash > 0.0f)  gCam.cloudWash  = fmaxf(0.0f, gCam.cloudWash  - realDt * 2.4f);
        if (gCam.zoomJitter > 0.0f) gCam.zoomJitter = fmaxf(0.0f, gCam.zoomJitter - realDt * 0.24f);

        const TheaterDef& th = curTheater();
        WeatherType wx = th.wx[((int)wxPhase) & 3];

        float desEx, desEy, desEz, desTx, desTy, desTz;
        float smooth = clampf(realDt * 9.5f, 0.0f, 1.0f);

        if (gCam.mode == CAM_MISSILE_FOLLOW) {
            if (gCam.trackMissileIdx < 0 || !missiles[gCam.trackMissileIdx].active) {
                gCam.cancelCinematic();
                gCam.computeTacticalPose(desEx, desEy, desEz, desTx, desTy, desTz);
            } else {
                const Missile& m = missiles[gCam.trackMissileIdx];
                float p = m.prog;
                float mx, my, mz;
                missilePos3D(m, p, mx, my, mz);
                float tx = gridToWorldX(m.tx);
                float tz = gridToWorldZ(m.ty);

                float dirX = tx - gridToWorldX(m.sx);
                float dirZ = tz - gridToWorldZ(m.sy);
                float len = sqrtf(dirX * dirX + dirZ * dirZ);
                if (len < 0.01f) { dirX = 0.0f; dirZ = -1.0f; } else { dirX /= len; dirZ /= len; }
                float sideX = -dirZ, sideZ = dirX;

                // Determine active flight situation label dynamically across all 11 flight phases
                if (p < 0.17f) {
                    gCam.curSit = MZS_VLS_BOOST;
                } else if (m.hasBoosterSep && p < 0.29f) {
                    gCam.curSit = MZS_STAGE_SEP;
                } else if (gCam.cloudWash > 0.18f) {
                    gCam.curSit = MZS_CLOUD_PIERCE;
                } else if (wx == WX_STORM && (lightningFlash > 0.15f || (p > 0.30f && p < 0.45f))) {
                    gCam.curSit = MZS_STORM_TURB;
                    if (gCam.zoomJitter < 0.055f) gCam.zoomJitter = 0.055f;
                } else if (m.hasFlakGraze && p >= 0.56f && p <= 0.78f) {
                    gCam.curSit = MZS_FLAK_DAMAGE;
                    if (gCam.zoomJitter < 0.085f) gCam.zoomJitter = 0.085f;
                } else if (m.hasFlares && p >= 0.58f && p <= 0.80f) {
                    gCam.curSit = MZS_FLARE_COUNTER;
                } else if (m.hasSeaSkim && p >= 0.70f) {
                    gCam.curSit = MZS_SEA_SKIM;
                } else if (p >= 0.64f) {
                    gCam.curSit = MZS_TERMINAL_DIVE;
                } else if (gCam.flirActive) {
                    gCam.curSit = MZS_THERMAL_FLIR;
                } else if (m.hasHighGBank && p >= 0.34f && p <= 0.58f) {
                    gCam.curSit = MZS_HIGH_G_BANK;
                } else if (m.hasMachCone && p >= 0.28f && p <= 0.58f) {
                    gCam.curSit = MZS_MACH_CONE;
                } else {
                    gCam.curSit = MZS_TERMINAL_DIVE;
                }

                // Live optical telemetry
                gCam.telemAlt   = fmaxf(4.0f, my * 110.0f);
                gCam.telemMach  = (p < 0.18f) ? lerpf(0.6f, 1.3f, p / 0.18f)
                                : (m.hasMachCone ? lerpf(1.4f, 2.4f, p) : lerpf(1.1f, 1.8f, p));
                gCam.telemZoomX = lerpf(32.0f, 118.0f, p);

                // Compute desired camera pose based on active ZoomCamAngle
                if (gCam.zoomAngle == ZCA_SIDE_TRACK) {
                    float sideDist = lerpf(2.55f, 1.65f, p);
                    float lead = lerpf(0.25f, 0.55f, p);
                    desEx = mx + sideX * sideDist * m.bankDir - dirX * 0.45f;
                    desEy = my + lerpf(0.75f, 0.65f, p);
                    desEz = mz + sideZ * sideDist * m.bankDir - dirZ * 0.45f;
                    desTx = mx + dirX * lead;
                    desTy = lerpf(my, 0.18f, p * 0.55f);
                    desTz = mz + dirZ * lead;
                } else if (gCam.zoomAngle == ZCA_NOSE_DIVE) {
                    float backDist = lerpf(1.90f, 1.25f, p);
                    desEx = mx - dirX * backDist + sideX * 0.35f;
                    desEy = my + lerpf(2.15f, 1.65f, p);
                    desEz = mz - dirZ * backDist + sideZ * 0.35f;
                    desTx = lerpf(mx, tx, 0.50f + p * 0.42f);
                    desTy = lerpf(my * 0.65f, 0.12f, p);
                    desTz = lerpf(mz, tz, 0.50f + p * 0.42f);
                } else if (gCam.zoomAngle == ZCA_FLIR_LOCK) {
                    float backDist = lerpf(2.05f, 1.35f, p);
                    desEx = mx - dirX * backDist - sideX * 0.72f;
                    desEy = my + lerpf(1.10f, 0.88f, p);
                    desEz = mz - dirZ * backDist - sideZ * 0.72f;
                    desTx = lerpf(mx, tx, 0.32f + p * 0.52f);
                    desTy = lerpf(my, 0.14f, p * 0.72f);
                    desTz = lerpf(mz, tz, 0.32f + p * 0.52f);
                } else { // ZCA_CHASE
                    float backDist = lerpf(2.35f, 1.55f, p);
                    float sideOff  = lerpf(0.82f, 0.48f, p) * m.bankDir;
                    desEx = mx - dirX * backDist + sideX * sideOff;
                    desEy = my + lerpf(1.30f, 0.96f, p);
                    desEz = mz - dirZ * backDist + sideZ * sideOff;
                    desTx = lerpf(mx, tx, 0.35f + p * 0.48f);
                    desTy = lerpf(my, 0.15f, p * 0.75f);
                    desTz = lerpf(mz, tz, 0.35f + p * 0.48f);
                }

                if (m.hasSeaSkim && p >= 0.70f) {
                    desEy = fmaxf(0.68f, my + 0.52f);
                } else if (desEy < 0.95f) {
                    desEy = 0.95f;
                }

                // Bullet-time approach ramp right before impact
                if (p >= 0.80f) gCam.timeScale = lerpf(gCam.timeScale, 0.24f, clampf(realDt * 14.0f, 0.0f, 1.0f));
                else gCam.timeScale = 1.0f;

                gCam.letterbox = lerpf(gCam.letterbox, 1.0f, clampf(realDt * 9.0f, 0.0f, 1.0f));
                smooth = clampf(realDt * 12.5f, 0.0f, 1.0f);
            }
        } else if (gCam.mode == CAM_IMPACT_SLOWMO) {
            float el = gCam.impactDur - gCam.impactTimer;
            float ang = 0.35f + el * 0.65f;
            float dist = (gCam.curSit == MZS_KILL_CAM ? 2.15f : 2.45f) + el * 0.42f;
            desEx = gCam.impactX + fastSin(ang) * dist * 0.60f;
            desEy = (gCam.curSit == MZS_KILL_CAM ? 1.58f : 1.85f) + el * 0.22f;
            desEz = gCam.impactZ + fastCos(ang) * dist;
            desTx = gCam.impactX;
            desTy = 0.25f;
            desTz = gCam.impactZ;
            gCam.telemZoomX = 120.0f;
            gCam.telemAlt   = 0.0f;
            gCam.letterbox = lerpf(gCam.letterbox, 1.0f, clampf(realDt * 10.0f, 0.0f, 1.0f));
            gCam.impactTimer -= realDt;
            if (gCam.impactTimer <= 0.0f) {
                gCam.mode = CAM_RETURN;
                gCam.returnTimer = 0.36f;
                gCam.flirActive = false;
                gCam.timeScale = 1.0f;
            }
            smooth = clampf(realDt * 10.0f, 0.0f, 1.0f);
        } else if (gCam.mode == CAM_RETURN) {
            gCam.computeTacticalPose(desEx, desEy, desEz, desTx, desTy, desTz);
            gCam.timeScale = 1.0f;
            gCam.flirActive = false;
            gCam.curSit = MZS_NONE;
            gCam.letterbox = lerpf(gCam.letterbox, 0.0f, clampf(realDt * 10.0f, 0.0f, 1.0f));
            gCam.returnTimer -= realDt;
            if (gCam.returnTimer <= 0.0f) {
                gCam.mode = CAM_TACTICAL;
                gCam.letterbox = 0.0f;
            }
            smooth = clampf(realDt * 11.0f, 0.0f, 1.0f);
        } else {
            gCam.computeTacticalPose(desEx, desEy, desEz, desTx, desTy, desTz);
            gCam.timeScale = 1.0f;
            gCam.flirActive = false;
            gCam.curSit = MZS_NONE;
            gCam.letterbox = lerpf(gCam.letterbox, 0.0f, clampf(realDt * 10.0f, 0.0f, 1.0f));
            smooth = clampf(realDt * 14.0f, 0.0f, 1.0f);
        }

        gCam.eyeX = lerpf(gCam.eyeX, desEx, smooth);
        gCam.eyeY = lerpf(gCam.eyeY, desEy, smooth);
        gCam.eyeZ = lerpf(gCam.eyeZ, desEz, smooth);
        gCam.tgtX = lerpf(gCam.tgtX, desTx, smooth);
        gCam.tgtY = lerpf(gCam.tgtY, desTy, smooth);
        gCam.tgtZ = lerpf(gCam.tgtZ, desTz, smooth);
    }

    void stepSim(float realDt) {
        updateCamera3D(realDt);
        const float dt = realDt * gCam.timeScale;
        const TheaterDef& th = curTheater();

        timeSec += dt;
        wxPhase += dt * 0.034f;
        radarDeg += realDt * 65.0f; if (radarDeg >= 360.0f) radarDeg -= 360.0f;
        if (shakeMag > 0.005f) shakeMag *= 0.88f; else shakeMag = 0.0f;
        if (alertFlash > 0.0f) alertFlash = fmaxf(0.0f, alertFlash - realDt * 1.8f);
        if (lightningFlash > 0.0f) lightningFlash = fmaxf(0.0f, lightningFlash - realDt * 3.5f);
        if (gRadioFramesLeft > 0 && --gRadioFramesLeft == 0) gRadioCurPrio = 0;

        WeatherType curWx = th.wx[((int)wxPhase) & 3];
        SfxId wantAmb = SFX_AMB_NIGHT_SEA;
        if (curWx == WX_STORM) wantAmb = SFX_AMB_STORM_RAIN;
        else if ((th.flags & TF_ICE) || curWx == WX_SNOW) wantAmb = SFX_AMB_ARCTIC_WIND;
        else if (th.flags & TF_VOLC) wantAmb = SFX_AMB_VOLCANIC_RUMBLE;
        else if ((th.flags & TF_BIOLUM) || th.region == REG_MARIANA) wantAmb = SFX_AMB_ABYSS_DEEP;
        else if (curWx == WX_NIGHT || curWx == WX_AURORA) wantAmb = SFX_AMB_NIGHT_SEA;
        else if (th.region == REG_TROPICAL || th.region == REG_BARRIER_REEF || th.region == REG_CARIBBEAN ||
                 th.region == REG_MANGROVE || th.region == REG_MEDITERRANEAN || th.region == REG_DESERT ||
                 th.region == REG_VENICE_LAGOON || th.region == REG_SOLAR_SALT_FLATS)
            wantAmb = SFX_AMB_TROPICAL_BREEZE;
        updateAudioAmbience(wantAmb);

        if (curWx == WX_STORM) {
            nextLightning -= realDt;
            if (nextLightning <= 0.0f) {
                lightningFlash = 1.0f;
                if (!gInMenuMode) playSfxId(SFX_ENV_THUNDER_DISTANT_ROLL, 92);
                nextLightning = 4.5f + rndF() * 6.5f;
            }
        }

        if (status == 0 && !gInMenuMode) {
            nextChatter -= realDt;
            if (nextChatter <= 0.0f) {
                nextChatter = 18.0f + rndF() * 14.0f;
                if (rndInt(100) < 22) playSfxId(SFX_COMMS_MORSE_BRIDGE, 48);
                else playRadioCat(shotsFired == 0 ? RC_START : RC_CHATTER, 1, 92);
            }
            nextWildlifeSfx -= realDt;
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
            nextAtmoSfx -= realDt;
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
            nextFireSfx -= realDt;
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
        if (status == 0 && gCam.mode == CAM_TACTICAL) {
            if (enemyDelayFrames > 0 && --enemyDelayFrames == 0) executeEnemyTurn();
            if (returnDelayFrames > 0 && --returnDelayFrames == 0) {
                showPlayerOnBot = false; autoReturnEnemy = false; playerTurn = true;
            }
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
            Missile& m = missiles[i];
            m.prog += dt / m.dur;
            m.smokeAcc += dt;

            float mx, my, mz;
            missilePos3D(m, clampf(m.prog, 0.0f, 1.0f), mx, my, mz);
            float mgx = (mx + BOARD_HALF) / cellWorld();
            float mgy = (mz + BOARD_HALF) / cellWorld();

            // Trigger in-flight Missile Zoom Situations VFX!
            if (m.hasBoosterSep && !m.didBoosterSep && m.prog >= 0.17f) {
                m.didBoosterSep = true;
                spawnFx(m.enemy, 6, mgx, mgy, 1.15f, m.enemy, my - 0.05f);
                if (gCam.mode == CAM_MISSILE_FOLLOW && gCam.trackMissileIdx == i) {
                    playSynth(fbCannon, sizeof(fbCannon) / 2, 13800, 62);
                }
            }
            if (m.hasCloudPierce && !m.didCloudFlash && m.prog >= 0.36f) {
                m.didCloudFlash = true;
                spawnFx(m.enemy, 11, mgx, mgy, 1.65f, false, my + 0.12f);
                if (gCam.mode == CAM_MISSILE_FOLLOW && gCam.trackMissileIdx == i) {
                    gCam.cloudWash = 0.95f;
                }
            }
            // Decoy chaff/flares ONLY in cinematic Follow-Cam, offset in mid-air near missile (NEVER burning on target cell pre-impact!)
            if (m.hasFlares && !m.didFlares && m.prog >= 0.62f &&
                gCam.mode == CAM_MISSILE_FOLLOW && gCam.trackMissileIdx == i) {
                m.didFlares = true;
                spawnFx(m.enemy, 7, mgx + 0.48f * m.bankDir, mgy, 0.95f, m.enemy, fmaxf(0.45f, my));
                playSynth(fbCrate, sizeof(fbCrate), 14500, 74);
            }
            if (m.hasSeaSkim && m.prog >= 0.70f && !m.didSkimFx) {
                m.didSkimFx = true;
                spawnFx(m.enemy, 10, mgx, mgy, 1.35f, false, 0.045f);
            }

            if (m.smokeAcc >= 0.042f && m.prog < 0.95f) {
                m.smokeAcc = 0.0f;
                if (m.hasFlakGraze && m.prog >= 0.56f && m.prog <= 0.80f) {
                    spawnFx(m.enemy, 9, mgx, mgy, 1.05f, m.enemy, my);
                    spawnFx(m.enemy, 8, mgx, mgy, 0.92f, m.enemy, my);
                } else {
                    spawnFx(m.enemy, 5, mgx, mgy, (m.prog < 0.18f) ? 1.10f : 0.85f, m.enemy, my);
                }
                if (m.hasSeaSkim && m.prog >= 0.72f) {
                    spawnFx(m.enemy, 10, mgx, mgy, 1.20f, false, 0.045f);
                }
            }
            if (m.prog >= 1.0f) {
                m.active = false;
                if (m.enemy) { eCols[eCnt] = m.tc; eRows[eCnt] = m.tr; eCnt++; }
                else { pCols[pCnt] = m.tc; pRows[pCnt] = m.tr; pCnt++; if (m.salvo) pSalvo = true; }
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
                        spawnFx(false, 1, torps[i].col + 0.5f, 0.5f, 1.3f, false, 0.16f);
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
                        spawnFx(true, 1, torps[i].col + 0.5f, gridN - 0.5f, 1.3f, false, 0.16f);
                        if (mCnt > 0) resolveEnemyImpacts(mc, mr, mCnt, true, true);
                        else { turnHits = 0; returnDelayFrames = 32; }
                    }
                }
            }
        }

        for (int r = 0; r < gridN; ++r) {
            for (int c = 0; c < gridN; ++c) {
                if (enemyBurnDelay[r][c] > 0.0f)  enemyBurnDelay[r][c]  = fmaxf(0.0f, enemyBurnDelay[r][c]  - dt);
                if (playerBurnDelay[r][c] > 0.0f) playerBurnDelay[r][c] = fmaxf(0.0f, playerBurnDelay[r][c] - dt);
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
                    for (int b = 0; b < MAX_BOMBS; ++b) {
                        if (!bombs[b].active) {
                            bombs[b] = {true, jets[i].enemy, (rem == 0), col, tr, 1.18f, 0.0f};
                            break;
                        }
                    }
                }
            }
            if (jets[i].prog >= 1.15f) jets[i].active = false;
        }

        for (int b = 0; b < MAX_BOMBS; ++b) {
            if (!bombs[b].active) continue;
            bombs[b].prog += dt * 3.10f;
            float p = clampf(bombs[b].prog, 0.0f, 1.0f);
            bombs[b].yH = lerpf(1.18f, 0.04f, p * p);
            if (bombs[b].prog >= 1.0f) {
                int bc = bombs[b].col, br = bombs[b].row;
                bool be = bombs[b].enemy, bLast = bombs[b].isLast;
                bombs[b].active = false;
                if (status != 0) continue;
                bool moreBombs = false;
                for (int j = 0; j < MAX_BOMBS; ++j) if (bombs[j].active && bombs[j].enemy == be) { moreBombs = true; break; }
                bool endTurn = bLast && !moreBombs;
                if (be) resolveEnemyImpacts(&bc, &br, 1, endTurn);
                else resolvePlayerImpacts(&bc, &br, 1, endTurn, false, !endTurn);
            }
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
                            if (playerHits[sr][sc] == 0) { playerHits[sr][sc] = 3; spawnFx(true, 2, sc + 0.5f, sr + 0.5f, 1.1f, true, 0.06f); got++; }
                        }
                    }
                    setTicker("ALERT! ENEMY SATELLITE LOCKED ONTO FLEET!");
                } else {
                    int got = 0;
                    for (int s = 0; s < enemyShipCount && got < 2; ++s) {
                        for (int k = 0; k < enemyShips[s].len && got < 2; ++k) {
                            int sc = enemyShips[s].horiz ? (enemyShips[s].c0 + k) : enemyShips[s].c0;
                            int sr = enemyShips[s].horiz ? enemyShips[s].r0 : (enemyShips[s].r0 + k);
                            if (enemyFog[sr][sc] == 0) { enemyFog[sr][sc] = 3; spawnFx(false, 2, sc + 0.5f, sr + 0.5f, 1.1f, false, 0.06f); got++; }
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
            float spd = 1.40f;
            if (fx[i].kind == 2) spd = 0.90f;
            else if (fx[i].kind == 3) spd = 2.0f;
            else if (fx[i].kind == 4) spd = 1.65f;
            else if (fx[i].kind == 5) { spd = 1.75f; fx[i].yH += dt * 0.25f; }
            else if (fx[i].kind == 6) { spd = 1.35f; fx[i].yH = fmaxf(0.05f, fx[i].yH - dt * 1.45f); } // Booster sep tumble down
            else if (fx[i].kind == 7) { spd = 1.15f; fx[i].yH += dt * 0.35f; }                          // Decoy flares drift up
            else if (fx[i].kind == 8) { spd = 2.65f; }                                                  // AA flak sparks
            else if (fx[i].kind == 9) { spd = 1.45f; fx[i].yH += dt * 0.32f; }                          // Damaged dark smoke
            else if (fx[i].kind == 10){ spd = 1.90f; }                                                  // Sea-skim water wake
            else if (fx[i].kind == 11){ spd = 1.60f; }                                                  // Cloud pierce mist bank
            else if (fx[i].kind == 12){ spd = 3.20f; fx[i].yH = fmaxf(0.05f, fx[i].yH - dt * 3.4f); }   // Jet aerial bomb drop
            fx[i].prog += dt * spd;
            if (fx[i].prog >= 1.0f) fx[i].active = false;
        }

        for (int i = 0; i < MAX_MARINE; ++i) {
            marine[i].ang += fastSin(timeSec * 0.65f + marine[i].phase) * 0.30f * dt;
            marine[i].x += fastCos(marine[i].ang) * marine[i].spd * dt;
            marine[i].y += fastSin(marine[i].ang) * marine[i].spd * dt;
            if (marine[i].x < 0.05f || marine[i].x > 0.95f) { marine[i].x = clampf(marine[i].x, 0.05f, 0.95f); marine[i].ang = 3.14159f - marine[i].ang; }
            if (marine[i].y < 0.05f || marine[i].y > 0.95f) { marine[i].y = clampf(marine[i].y, 0.05f, 0.95f); marine[i].ang = -marine[i].ang; }
            float pad = (marine[i].species == 0 || marine[i].species == 16) ? 0.105f : 0.080f;
            avoidSunkenShips(marine[i].x, marine[i].y, marine[i].ang, pad);
        }
        for (int i = 0; i < MAX_SCHOOLS; ++i) {
            schools[i].ang += fastSin(timeSec * 0.85f + schools[i].phase) * 0.45f * dt;
            schools[i].x += fastCos(schools[i].ang) * schools[i].spd * dt;
            schools[i].y += fastSin(schools[i].ang) * schools[i].spd * dt;
            if (schools[i].x < 0.08f || schools[i].x > 0.92f) { schools[i].x = clampf(schools[i].x, 0.08f, 0.92f); schools[i].ang = 3.14159f - schools[i].ang; }
            if (schools[i].y < 0.08f || schools[i].y > 0.92f) { schools[i].y = clampf(schools[i].y, 0.08f, 0.92f); schools[i].ang = -schools[i].ang; }
            avoidSunkenShips(schools[i].x, schools[i].y, schools[i].ang, 0.090f);
        }
        for (int i = 0; i < MAX_CRABS; ++i) {
            if (crabs[i].kind < 0) continue;
            crabs[i].x += fastCos(crabs[i].ang) * crabs[i].spd * dt;
            crabs[i].y += fastSin(crabs[i].ang) * crabs[i].spd * dt;
            if (crabs[i].x < 0.10f || crabs[i].x > 0.90f || crabs[i].y < 0.10f || crabs[i].y > 0.90f) {
                crabs[i].x = clampf(crabs[i].x, 0.10f, 0.90f);
                crabs[i].y = clampf(crabs[i].y, 0.10f, 0.90f);
                crabs[i].ang += 2.4f;
            }
            avoidSunkenShips(crabs[i].x, crabs[i].y, crabs[i].ang, 0.056f);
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
                    if (dolphins[i].x < 0.12f || dolphins[i].x > 0.88f) { dolphins[i].x = clampf(dolphins[i].x, 0.12f, 0.88f); dolphins[i].ang = 3.14159f - dolphins[i].ang; }
                    if (dolphins[i].y < 0.12f || dolphins[i].y > 0.88f) { dolphins[i].y = clampf(dolphins[i].y, 0.12f, 0.88f); dolphins[i].ang = -dolphins[i].ang; }
                    avoidSunkenShips(dolphins[i].x, dolphins[i].y, dolphins[i].ang, 0.082f);
                    dolphins[i].cd -= dt * (gCam.zoom > 1.3f ? 1.5f : 1.0f);
                    if (dolphins[i].cd <= 0.0f) {
                        dolphins[i].jumpT = 0.01f;
                        dolphins[i].breachSplash = false;
                        spawnFx(showPlayerOnBot, 1, dolphins[i].x * gridN, dolphins[i].y * gridN, 0.72f, false, 0.06f);
                    }
                } else {
                    dolphins[i].jumpT += dt * 0.68f;
                    dolphins[i].x += fastCos(dolphins[i].ang) * dolphins[i].spd * 1.45f * dt;
                    dolphins[i].y += fastSin(dolphins[i].ang) * dolphins[i].spd * 1.45f * dt;
                    if (dolphins[i].jumpT >= 1.0f) {
                        spawnFx(showPlayerOnBot, 1, dolphins[i].x * gridN, dolphins[i].y * gridN, 0.80f, false, 0.06f);
                        dolphins[i].jumpT = -1.0f;
                        dolphins[i].cd = 2.6f + rndF() * 3.4f;
                    }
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

        for (int i = 0; i < MAX_CLOUDS; ++i) {
            clouds[i].x = wrap01(clouds[i].x + clouds[i].spd * dt);
        }
        for (int i = 0; i < MAX_WHITECAPS; ++i) {
            whitecaps[i].wx += whitecaps[i].spd * dt;
            if (whitecaps[i].wx > 7.0f) whitecaps[i].wx = -7.0f;
        }
        if (curWx == WX_STORM || curWx == WX_SNOW) {
            for (int i = 0; i < MAX_DROPS; ++i) {
                drops[i].y = wrap01(drops[i].y + drops[i].spd * dt);
                drops[i].x = wrap01(drops[i].x + drops[i].spd * 0.22f * dt);
            }
        }
    }
};

static NavalGame G;

// =========================================================================
// HARDWARE 3D RENDERING HELPERS (GL_QUADS, TILTED SPRITES, 3D ORTHO HUD)
// =========================================================================
static inline void drawFlatQuad3D(GfxId id, float cx, float y, float cz,
                                  float w, float h, float rotRad,
                                  int alpha, int polyId,
                                  u8 r = 255, u8 g = 255, u8 b = 255,
                                  bool flipX = false,
                                  float uvOffU = 0.0f, float uvOffV = 0.0f, float uvScale = 1.0f) {
    int tid = (id >= 0 && (uint32_t)id < gGfxCount) ? gTexHandle[id] : -1;
    if (tid < 0) return;
    const Gfx3DEntry& e = gGfxTable[id];

    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(polyId));
    glBindTexture(0, tid);
    glColor3b(r, g, b);

    float ou = wrap01(uvOffU);
    float ov = wrap01(uvOffV);
    t16 u0 = floattot16(ou * (float)e.w);
    t16 v0 = floattot16(ov * (float)e.h);
    t16 u1 = floattot16((ou + uvScale) * (float)e.w);
    t16 v1 = floattot16((ov + uvScale) * (float)e.h);
    if (flipX) { t16 tmp = u0; u0 = u1; u1 = tmp; }

    float hw = w * 0.5f, hh = h * 0.5f;
    glPushMatrix();
    glTranslatef(cx, y, cz);
    if (rotRad != 0.0f) glRotatef(rotRad * 57.29578f, 0.0f, 1.0f, 0.0f);
    glBegin(GL_QUADS);
    glTexCoord2t16(u0, v0); glVertex3v16(floattov16(-hw), 0, floattov16(-hh));
    glTexCoord2t16(u1, v0); glVertex3v16(floattov16( hw), 0, floattov16(-hh));
    glTexCoord2t16(u1, v1); glVertex3v16(floattov16( hw), 0, floattov16( hh));
    glTexCoord2t16(u0, v1); glVertex3v16(floattov16(-hw), 0, floattov16( hh));
    glEnd();
    glPopMatrix(1);
}

static inline void drawTiltedQuad3D(GfxId id, float cx, float y, float cz,
                                    float w, float h, float pitchDeg, float yawDeg, float rollDeg,
                                    int alpha, int polyId,
                                    u8 r = 255, u8 g = 255, u8 b = 255, bool flipX = false) {
    int tid = (id >= 0 && (uint32_t)id < gGfxCount) ? gTexHandle[id] : -1;
    if (tid < 0) return;
    const Gfx3DEntry& e = gGfxTable[id];

    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(polyId));
    glBindTexture(0, tid);
    glColor3b(r, g, b);

    t16 u0 = 0, v0 = 0;
    t16 u1 = inttot16(e.w), v1 = inttot16(e.h);
    if (flipX) { t16 tmp = u0; u0 = u1; u1 = tmp; }

    float hw = w * 0.5f, hh = h * 0.5f;
    glPushMatrix();
    glTranslatef(cx, y, cz);
    if (yawDeg != 0.0f)   glRotatef(yawDeg,   0.0f, 1.0f, 0.0f);
    if (pitchDeg != 0.0f) glRotatef(pitchDeg, 1.0f, 0.0f, 0.0f);
    if (rollDeg != 0.0f)  glRotatef(rollDeg,  0.0f, 0.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2t16(u0, v0); glVertex3v16(floattov16(-hw), floattov16( hh), 0);
    glTexCoord2t16(u1, v0); glVertex3v16(floattov16( hw), floattov16( hh), 0);
    glTexCoord2t16(u1, v1); glVertex3v16(floattov16( hw), floattov16(-hh), 0);
    glTexCoord2t16(u0, v1); glVertex3v16(floattov16(-hw), floattov16(-hh), 0);
    glEnd();
    glPopMatrix(1);
}

static float gCamRightX = 1.0f, gCamRightY = 0.0f, gCamRightZ = 0.0f;
static float gCamUpX    = 0.0f, gCamUpY    = 1.0f, gCamUpZ    = 0.0f;
static float gCamFwdX   = 0.0f, gCamFwdY   = 0.0f, gCamFwdZ   = -1.0f;

static void computeCameraBasis(float ex, float ey, float ez, float tx, float ty, float tz) {
    float fx = tx - ex, fy = ty - ey, fz = tz - ez;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 0.001f) { fx = 0.0f; fy = 0.0f; fz = -1.0f; } else { fx /= fl; fy /= fl; fz /= fl; }
    float rx = -fz, ry = 0.0f, rz = fx;
    float rl = sqrtf(rx * rx + rz * rz);
    if (rl < 0.001f) { rx = 1.0f; rz = 0.0f; } else { rx /= rl; rz /= rl; }
    float ux = ry * fz - rz * fy;
    float uy = rz * fx - rx * fz;
    float uz = rx * fy - ry * fx;
    gCamFwdX = fx; gCamFwdY = fy; gCamFwdZ = fz;
    gCamRightX = rx; gCamRightY = ry; gCamRightZ = rz;
    gCamUpX = ux; gCamUpY = uy; gCamUpZ = uz;
}

static inline void drawBillboard3D(GfxId id, float cx, float y, float cz,
                                   float w, float h, float rollRad,
                                   int alpha, int polyId,
                                   u8 r = 255, u8 g = 255, u8 b = 255, bool flipX = false) {
    int tid = (id >= 0 && (uint32_t)id < gGfxCount) ? gTexHandle[id] : -1;
    if (tid < 0) return;
    const Gfx3DEntry& e = gGfxTable[id];

    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(polyId));
    glBindTexture(0, tid);
    glColor3b(r, g, b);

    t16 u0 = 0, v0 = 0;
    t16 u1 = inttot16(e.w), v1 = inttot16(e.h);
    if (flipX) { t16 tmp = u0; u0 = u1; u1 = tmp; }

    float cr = fastCos(rollRad), sr = fastSin(rollRad);
    float rx = (gCamRightX * cr + gCamUpX * sr) * (w * 0.5f);
    float ry = (gCamRightY * cr + gCamUpY * sr) * (w * 0.5f);
    float rz = (gCamRightZ * cr + gCamUpZ * sr) * (w * 0.5f);
    float ux = (gCamUpX * cr - gCamRightX * sr) * (h * 0.5f);
    float uy = (gCamUpY * cr - gCamRightY * sr) * (h * 0.5f);
    float uz = (gCamUpZ * cr - gCamRightZ * sr) * (h * 0.5f);

    glPushMatrix();
    glTranslatef(cx, y, cz);
    glBegin(GL_QUADS);
    glTexCoord2t16(u0, v0); glVertex3v16(floattov16(-rx + ux), floattov16(-ry + uy), floattov16(-rz + uz));
    glTexCoord2t16(u1, v0); glVertex3v16(floattov16( rx + ux), floattov16( ry + uy), floattov16( rz + uz));
    glTexCoord2t16(u1, v1); glVertex3v16(floattov16( rx - ux), floattov16( ry - uy), floattov16( rz - uz));
    glTexCoord2t16(u0, v1); glVertex3v16(floattov16(-rx - ux), floattov16(-ry - uy), floattov16(-rz - uz));
    glEnd();
    glPopMatrix(1);
}

static void drawSkyHorizonWalls3D(u8 skyR, u8 skyG, u8 skyB, u8 horR, u8 horG, u8 horB) {
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
    glBindTexture(0, 0);
    // 4 distant sky walls (radius = 30, tiled in 3 segments so each local quad stays within v16 [-8..+7.99]!)
    for (int side = 0; side < 4; ++side) {
        float ang = side * 90.0f;
        for (int seg = -2; seg <= 2; ++seg) {
            glPushMatrix();
            glRotatef(ang, 0.0f, 1.0f, 0.0f);
            glTranslatef(seg * 12.0f, 0.0f, -30.0f);
            glBegin(GL_QUADS);
            glColor3b(skyR, skyG, skyB); glVertex3v16(floattov16(-6.1f), floattov16( 7.8f), 0);
            glColor3b(skyR, skyG, skyB); glVertex3v16(floattov16( 6.1f), floattov16( 7.8f), 0);
            glColor3b(horR, horG, horB); glVertex3v16(floattov16( 6.1f), floattov16(-0.8f), 0);
            glColor3b(horR, horG, horB); glVertex3v16(floattov16(-6.1f), floattov16(-0.8f), 0);
            glEnd();
            glPopMatrix(1);
        }
    }
}

static inline void drawColorFlatQuad3D(float cx, float y, float cz, float w, float h,
                                       int alpha, int polyId, u8 r, u8 g, u8 b) {
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(polyId));
    glBindTexture(0, 0);
    glColor3b(r, g, b);
    float hw = w * 0.5f, hh = h * 0.5f;
    glPushMatrix();
    glTranslatef(cx, y, cz);
    glBegin(GL_QUADS);
    glVertex3v16(floattov16(-hw), 0, floattov16(-hh));
    glVertex3v16(floattov16( hw), 0, floattov16(-hh));
    glVertex3v16(floattov16( hw), 0, floattov16( hh));
    glVertex3v16(floattov16(-hw), 0, floattov16( hh));
    glEnd();
    glPopMatrix(1);
}

static inline void drawOutlineBox3D(float x0, float z0, float x1, float z1, float y, float thick,
                                    int polyId, u8 r, u8 g, u8 b) {
    float cx = (x0 + x1) * 0.5f, cz = (z0 + z1) * 0.5f;
    float w = x1 - x0, h = z1 - z0;
    drawColorFlatQuad3D(cx, y, z0, w, thick, 31, polyId, r, g, b);
    drawColorFlatQuad3D(cx, y, z1, w, thick, 31, polyId, r, g, b);
    drawColorFlatQuad3D(x0, y, cz, thick, h, 31, polyId, r, g, b);
    drawColorFlatQuad3D(x1, y, cz, thick, h, 31, polyId, r, g, b);
}

// 3D Orthographic HUD (256x192 mapped to 4.0 x 3.0; z in [+2.2 .. +3.6] is ALWAYS in front of 3D world!)
static inline void hudRect(float px, float py, float pw, float ph, u8 r, u8 g, u8 b, int alpha = 31, int pid = 20, float z = 2.4f) {
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(pid));
    glBindTexture(0, 0);
    glColor3b(r, g, b);
    v16 x0 = floattov16(px * (1.0f / 64.0f));
    v16 y0 = floattov16(py * (1.0f / 64.0f));
    v16 x1 = floattov16((px + pw) * (1.0f / 64.0f));
    v16 y1 = floattov16((py + ph) * (1.0f / 64.0f));
    v16 vz = floattov16(z);
    glBegin(GL_QUADS);
    glVertex3v16(x0, y0, vz);
    glVertex3v16(x1, y0, vz);
    glVertex3v16(x1, y1, vz);
    glVertex3v16(x0, y1, vz);
    glEnd();
}

static inline void hudBorder(float px, float py, float pw, float ph, u8 r, u8 g, u8 b, float z = 2.5f) {
    hudRect(px, py, pw, 1.0f, r, g, b, 31, 21, z);
    hudRect(px, py + ph - 1.0f, pw, 1.0f, r, g, b, 31, 21, z);
    hudRect(px, py, 1.0f, ph, r, g, b, 31, 21, z);
    hudRect(px + pw - 1.0f, py, 1.0f, ph, r, g, b, 31, 21, z);
}

static void hudText(float px, float py, const char* s, u8 r, u8 g, u8 b, float scale = 1.0f, float z = 2.7f) {
    if (gFontTexId < 0 || !s) return;
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(22));
    glBindTexture(0, gFontTexId);
    glColor3b(r, g, b);
    v16 vz = floattov16(z);
    float cx = px;
    float cw = 8.0f * scale;
    float ch = 8.0f * scale;
    glBegin(GL_QUADS);
    while (*s) {
        int gi = glyphIndexOf(*s++);
        int gx = (gi & 7) * 8;
        int gy = (gi >> 3) * 8;
        t16 u0 = inttot16(gx), v0 = inttot16(gy);
        t16 u1 = inttot16(gx + 8), v1 = inttot16(gy + 8);
        v16 x0 = floattov16((cx - 2.0f * scale) * (1.0f / 64.0f));
        v16 y0 = floattov16((py - 1.0f * scale) * (1.0f / 64.0f));
        v16 x1 = floattov16((cx - 2.0f * scale + cw) * (1.0f / 64.0f));
        v16 y1 = floattov16((py - 1.0f * scale + ch) * (1.0f / 64.0f));
        glTexCoord2t16(u0, v0); glVertex3v16(x0, y0, vz);
        glTexCoord2t16(u1, v0); glVertex3v16(x1, y0, vz);
        glTexCoord2t16(u1, v1); glVertex3v16(x1, y1, vz);
        glTexCoord2t16(u0, v1); glVertex3v16(x0, y1, vz);
        cx += 4.0f * scale;
    }
    glEnd();
}

// =========================================================================
// MAIN HARDWARE 3D SCENE RENDERER (BOTTOM TOUCH SCREEN @ 60 FPS!)
// =========================================================================
enum AppState { APP_MENU = 0, APP_PLAYING, APP_PAUSE };
enum MenuPage { MP_MAIN = 0, MP_SLOTS, MP_STAGE_SELECT, MP_OPTIONS, MP_GUIDE, MP_DIFFICULTY };
enum MainMenuAction { MMA_PLAY = 0, MMA_SLOTS, MMA_STAGE_BIOME, MMA_OPTIONS, MMA_GUIDE };

static constexpr int STAGE_SELECT_UNLOCK_STAGE = 70;
static inline bool isStageBiomeSelectUnlocked() {
    return gMaxStage >= STAGE_SELECT_UNLOCK_STAGE;
}
static int buildVisibleMainMenu(MainMenuAction outActs[5]) {
    int n = 0;
    outActs[n++] = MMA_PLAY;
    outActs[n++] = MMA_SLOTS;
    if (isStageBiomeSelectUnlocked()) {
        outActs[n++] = MMA_STAGE_BIOME;
    }
    outActs[n++] = MMA_OPTIONS;
    outActs[n++] = MMA_GUIDE;
    return n;
}

struct MenuCtrl {
    AppState state = APP_MENU;
    MenuPage page = MP_MAIN;
    bool fromPause = false;
    int  sel = 0;
    int  confirmDelSlot = -1;
    int  pickStage = 1;
    int  pickTheater = -1;
    bool freeSkirmish = false;
    int  pendingNewSlot = 0;
    Difficulty pickDiff = DIFF_NORMAL;
    int  saveFlashFrames = 0;
    int  pauseSel = 0;
    float menuTime = 0.0f;
};
static MenuCtrl M;

static void renderMenuOverlay3D();
static void renderPauseOverlay3D();

static void render3DBottomScreen() {
    const TheaterDef& th = G.curTheater();
    WeatherType wx = th.wx[((int)G.wxPhase) & 3];
    bool isPlayerBoard = G.showPlayerOnBot;
    int n = G.gridN;
    float cs = G.cellWorld();

    bool inZoom = (gCam.mode == CAM_MISSILE_FOLLOW || gCam.mode == CAM_IMPACT_SLOWMO);
    bool flir = inZoom && gCam.flirActive;

    // Cohesive sky & horizon palette per weather so there is NEVER a dark cut-off map edge!
    u8 skyR = 32,  skyG = 104, skyB = 168, horR = 112, horG = 186, horB = 224;
    if (flir)                 { skyR = 8;   skyG = 16;  skyB = 26;  horR = 16;  horG = 34;  horB = 48;  }
    else if (wx == WX_NIGHT)  { skyR = 8;   skyG = 22;  skyB = 52;  horR = 18;  horG = 46;  horB = 88;  }
    else if (wx == WX_SUNSET) { skyR = 72;  skyG = 46;  skyB = 88;  horR = 235; horG = 128; horB = 82;  }
    else if (wx == WX_MIST)   { skyR = 125; skyG = 152; skyB = 172; horR = 182; horG = 204; horB = 216; }
    else if (wx == WX_STORM)  { skyR = 24;  skyG = 44;  skyB = 64;  horR = 58;  horG = 84;  horB = 106; }
    else if (wx == WX_SNOW)   { skyR = 96;  skyG = 132; skyB = 168; horR = 176; horG = 206; horB = 228; }
    else if (wx == WX_AURORA) { skyR = 12;  skyG = 48;  skyB = 66;  horR = 38;  horG = 156; horB = 138; }

    glClearColor(skyR >> 3, skyG >> 3, skyB >> 3, 31);
    glViewport(0, 0, 255, 191);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    float fovDeg = (inZoom && gCam.zoomAngle == ZCA_SIDE_TRACK) ? 36.0f : 46.0f;
    gluPerspective(fovDeg, 256.0f / 192.0f, 0.25f, 68.0f);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    float totShake = G.shakeMag + (inZoom ? gCam.zoomJitter : 0.0f);
    float shX = (totShake > 0.004f) ? (fastSin(G.timeSec * 68.0f) * totShake) : 0.0f;
    float shY = (totShake > 0.004f) ? (fastCos(G.timeSec * 57.0f) * totShake * 0.72f) : 0.0f;
    float camEx = gCam.eyeX + shX, camEy = gCam.eyeY + shY, camEz = gCam.eyeZ;
    computeCameraBasis(camEx, camEy, camEz, gCam.tgtX, gCam.tgtY, gCam.tgtZ);
    gluLookAt(camEx,     camEy,     camEz,
              gCam.tgtX, gCam.tgtY, gCam.tgtZ,
              0.0f, 1.0f, 0.0f);

    u8 ambR = 255, ambG = 255, ambB = 255;
    if (flir)                 { ambR = 40;  ambG = 66;  ambB = 88;  }
    else if (wx == WX_NIGHT)  { ambR = 142; ambG = 166; ambB = 218; }
    else if (wx == WX_SUNSET) { ambR = 255; ambG = 198; ambB = 165; }
    else if (wx == WX_MIST)   { ambR = 215; ambG = 228; ambB = 238; }
    else if (wx == WX_STORM)  { ambR = 175; ambG = 195; ambB = 215; }
    else if (wx == WX_AURORA) { ambR = 170; ambG = 248; ambB = 215; }

    // LAYER 0A: Seamless Atmospheric Horizon Sky Walls (eliminates map-edge void from EVERY angle!)
    drawSkyHorizonWalls3D(skyR, skyG, skyB, horR, horG, horB);

    // LAYER 0B: Endless 5x5 Tiled 128x128 Biome Seabed (60x60 world units -> extends seamlessly to horizon!)
    GfxId sbId = seabedForRegion(th.region);
    for (int iz = -2; iz <= 2; ++iz) {
        for (int ix = -2; ix <= 2; ++ix) {
            float tcx = ix * 12.0f, tcz = iz * 12.0f;
            if (gTexHandle[sbId] >= 0) {
                drawFlatQuad3D(sbId, tcx, -0.36f, tcz, 12.05f, 12.05f, 0.0f, 31, 0, ambR, ambG, ambB, false, 0.0f, 0.0f, 3.0f);
            } else {
                drawColorFlatQuad3D(tcx, -0.36f, tcz, 12.05f, 12.05f, 31, 0, 12, 62, 102);
            }
        }
    }

    const Ship* ships = isPlayerBoard ? G.playerShips : G.enemyShips;
    int sCnt = isPlayerBoard ? G.playerShipCount : G.enemyShipCount;
    const uint8_t (*board)[MAX_GRID] = isPlayerBoard ? G.playerHits : G.enemyFog;

    // Strict sunken-ship overlap guard so underwater animals NEVER render underneath a sunken ship model!
    auto overlapsSunkenShip = [&](float wx, float wz, float padW, float padH) -> bool {
        for (int s = 0; s < sCnt; ++s) {
            if (ships[s].sinkAnim <= 0.0f && !G.isShipSunk(ships[s], board)) continue;
            float sx0 = G.gridToWorldX((float)ships[s].c0) - padW;
            float sx1 = G.gridToWorldX((float)(ships[s].c0 + (ships[s].horiz ? ships[s].len : 1))) + padW;
            float sz0 = G.gridToWorldZ((float)ships[s].r0) - padH;
            float sz1 = G.gridToWorldZ((float)(ships[s].r0 + (ships[s].horiz ? 1 : ships[s].len))) + padH;
            if (wx >= sx0 && wx <= sx1 && wz >= sz0 && wz <= sz1) return true;
        }
        return false;
    };

    // LAYER 1: Seabed Props & Crabs (distinct POLY_IDs so they never clip each other!)
    for (int i = 0; i < G.propCount; ++i) {
        float wxp = -BOARD_HALF + G.props[i].x * BOARD_SPAN;
        float wzp = -BOARD_HALF + G.props[i].y * BOARD_SPAN;
        drawFlatQuad3D(seabedPropGfx(G.props[i].kind), wxp, -0.31f, wzp, 0.68f, 0.68f, (i & 1) ? 0.6f : -0.4f, 27, 1 + (i & 1),
                       (u8)((ambR * 4) / 5), (u8)((ambG * 9) / 10), ambB);
    }
    for (int i = 0; i < MAX_CRABS; ++i) {
        if (G.crabs[i].kind < 0) continue;
        float wxc = -BOARD_HALF + G.crabs[i].x * BOARD_SPAN;
        float wzc = -BOARD_HALF + G.crabs[i].y * BOARD_SPAN;
        if (overlapsSunkenShip(wxc, wzc, 0.24f, 0.24f)) continue;
        GfxId cid = (G.crabs[i].kind == 2) ? GFX_WILDLIFE_NAUTILUS : ((G.crabs[i].kind == 1) ? GFX_WILDLIFE_LOBSTER : GFX_WILDLIFE_CRAB);
        drawFlatQuad3D(cid, wxc, -0.29f, wzc, 0.42f, 0.42f, -G.crabs[i].ang, 28, 3, ambR, ambG, ambB);
    }

    // LAYER 2: Underwater Fish Schools & 22 Marine Wildlife Species (steer around sunken wrecks!)
    int f4 = ((int)(G.timeSec * 5.0f)) & 3;
    for (int i = 0; i < MAX_SCHOOLS; ++i) {
        float ang = G.schools[i].ang;
        for (int m = 0; m < MAX_FISH_PER_SCHOOL; ++m) {
            float fx = -BOARD_HALF + G.schools[i].x * BOARD_SPAN + ((m - 2) * 0.17f) + fastSin(G.timeSec * 3.0f + m) * 0.06f;
            float fz = -BOARD_HALF + G.schools[i].y * BOARD_SPAN + ((m & 1) ? 0.14f : -0.14f);
            if (overlapsSunkenShip(fx, fz, 0.20f, 0.20f)) continue;
            GfxId fid = fishGfxFor(G.schools[i].kind, ((f4 + m) & 1) ? 1 : 2);
            drawFlatQuad3D(fid, fx, -0.20f, fz, 0.34f, 0.18f, -ang, 27, 4 + ((i + m) & 1), ambR, ambG, ambB);
        }
    }
    for (int i = 0; i < MAX_MARINE; ++i) {
        float mx = -BOARD_HALF + G.marine[i].x * BOARD_SPAN;
        float mz = -BOARD_HALF + G.marine[i].y * BOARD_SPAN;
        float w = (G.marine[i].species == 0 || G.marine[i].species == 16) ? 1.15f : 0.80f;
        float h = (G.marine[i].species == 0 || G.marine[i].species == 16) ? 0.62f : 0.46f;
        if (overlapsSunkenShip(mx, mz, w * 0.48f, w * 0.48f)) continue;
        GfxId wid = wildlifeGfxFor(G.marine[i].species, (f4 + i) & 3);
        drawFlatQuad3D(wid, mx + 0.08f, -0.33f, mz + 0.10f, w * 0.92f, h * 0.92f, -G.marine[i].ang, 10, 6, 8, 22, 38);
        drawFlatQuad3D(wid, mx, -0.14f, mz, w, h, -G.marine[i].ang, 28, 7 + (i & 3), ambR, ambG, ambB);
    }

    if (regionSupportsDolphins(th.region)) {
        static const GfxId DSWIM[4] = {GFX_WILDLIFE_DOLPHIN_SWIM_0, GFX_WILDLIFE_DOLPHIN_SWIM_1, GFX_WILDLIFE_DOLPHIN_SWIM_2, GFX_WILDLIFE_DOLPHIN_SWIM_3};
        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            if (G.dolphins[i].jumpT >= 0.0f) continue;
            float dx = -BOARD_HALF + G.dolphins[i].x * BOARD_SPAN;
            float dz = -BOARD_HALF + G.dolphins[i].y * BOARD_SPAN;
            if (overlapsSunkenShip(dx, dz, 0.42f, 0.42f)) continue;
            drawFlatQuad3D(DSWIM[f4], dx + 0.06f, -0.32f, dz + 0.08f, 0.76f, 0.38f, -G.dolphins[i].ang, 10, 6, 8, 22, 38);
            drawFlatQuad3D(DSWIM[f4], dx, -0.10f, dz, 0.84f, 0.42f, -G.dolphins[i].ang, 29, 11 + (i & 1), ambR, ambG, ambB);
        }
    }

    // LAYER 3: Endless 5x5 Tiled Translucent Scrolling Ocean Surface + Sunlit Caustics + Whitecaps
    float ox = G.timeSec * 0.09f, oz = G.timeSec * 0.06f;
    if (gTexHandle[GFX_TEX_OCEAN_DEEP] >= 0) {
        for (int iz = -2; iz <= 2; ++iz) {
            for (int ix = -2; ix <= 2; ++ix) {
                drawFlatQuad3D(GFX_TEX_OCEAN_DEEP, ix * 12.0f, -0.02f, iz * 12.0f, 12.05f, 12.05f, 0.0f, 12, 13, ambR, ambG, ambB, false, ox, oz, 3.0f);
            }
        }
    }
    if ((wx == WX_CLEAR || wx == WX_SUNSET) && gTexHandle[GFX_VFX_SEABED_CAUSTICS] >= 0) {
        for (int iz = -1; iz <= 1; ++iz) {
            for (int ix = -1; ix <= 1; ++ix) {
                drawFlatQuad3D(GFX_VFX_SEABED_CAUSTICS, ix * 12.0f, -0.01f, iz * 12.0f, 12.05f, 12.05f, 0.0f, 9, 14, ambR, ambG, ambB, false, -ox * 1.3f, oz * 1.2f, 3.5f);
            }
        }
    }
    for (int i = 0; i < MAX_WHITECAPS; ++i) {
        float wa = 10 + (int)(fastSin(G.timeSec * 2.2f + G.whitecaps[i].phase) * 5.0f);
        if (wa > 4) {
            drawFlatQuad3D(GFX_VFX_WHITECAP_FOAM, G.whitecaps[i].wx, 0.002f, G.whitecaps[i].wz, 0.95f, 0.44f, 0.0f, wa, 15, ambR, ambG, ambB);
        }
    }

    // LAYER 4: Tactical Grid Lines + Landmarks + Ambient Sea Props + Patrol Vessel + Warships + Markers
    u8 grR = isPlayerBoard ? 80 : 120, grG = isPlayerBoard ? 205 : 228, grB = 255;
    for (int i = 0; i <= n; ++i) {
        float pos = -BOARD_HALF + i * cs;
        drawColorFlatQuad3D(pos, 0.005f, 0.0f, 0.022f, BOARD_SPAN, 12, 16, grR, grG, grB);
        drawColorFlatQuad3D(0.0f, 0.005f, pos, BOARD_SPAN, 0.022f, 12, 16, grR, grG, grB);
    }
    drawOutlineBox3D(-BOARD_HALF, -BOARD_HALF, BOARD_HALF, BOARD_HALF, 0.008f, 0.045f, 16, grR, grG, grB);

    // Visible Biome Landmarks framed around the tactical arena + horizon accent!
    drawFlatQuad3D(landmarkForTheater(th, 0), -BOARD_HALF - 0.55f, 0.04f, -BOARD_HALF - 0.35f, 1.85f, 1.85f, 0.0f, 30, 17, ambR, ambG, ambB);
    drawFlatQuad3D(landmarkForTheater(th, 1),  BOARD_HALF + 0.52f, 0.04f,  BOARD_HALF + 0.25f, 1.75f, 1.75f, 0.0f, 30, 18, ambR, ambG, ambB, true);
    drawFlatQuad3D(landmarkForTheater(th, 1),  BOARD_HALF + 1.85f, 0.04f, -BOARD_HALF - 1.45f, 2.25f, 2.25f, 0.35f, 29, 19, ambR, ambG, ambB);

    // Floating Biome Sea Objects (Buoys, Ice Drifts, Kelp Flotsam, Debris)
    for (int i = 0; i < G.seaObjCount; ++i) {
        float bob = fastSin(G.timeSec * 2.4f + G.seaObjs[i].phase) * 0.018f;
        drawFlatQuad3D(G.seaObjs[i].gfx, G.seaObjs[i].wx, 0.035f + bob, G.seaObjs[i].wz,
                       G.seaObjs[i].sc, G.seaObjs[i].sc, fastSin(G.timeSec * 0.6f + i) * 0.14f, 30, 20 + (i & 1), ambR, ambG, ambB);
    }

    static const GfxId VESSELS[11] = {
        GFX_OBJ_RHIB_PATROL, GFX_OBJ_ARCTIC_ICEBREAKER, GFX_OBJ_TROPICAL_CATAMARAN,
        GFX_OBJ_CARGO_TANKER, GFX_OBJ_SAILING_SCHOONER, GFX_OBJ_FUEL_BARGE,
        GFX_OBJ_GHOST_FRIGATE, GFX_OBJ_CYBER_HYDROFOIL, GFX_OBJ_CRYSTAL_SKIFF,
        GFX_OBJ_VENICE_GONDOLA, GFX_OBJ_SALT_HARVESTER
    };
    float vwx = -BOARD_HALF + G.vessel.x * BOARD_SPAN;
    float vwz = -BOARD_HALF + G.vessel.y * BOARD_SPAN;
    drawFlatQuad3D(GFX_VFX_SHIP_WAKE, vwx - fastCos(G.vessel.ang) * 0.34f, 0.015f, vwz - fastSin(G.vessel.ang) * 0.34f, 0.90f, 0.36f, -G.vessel.ang, 16, 22, 235, 250, 255);
    if ((wx == WX_NIGHT || wx == WX_STORM || wx == WX_MIST) && gTexHandle[GFX_VFX_SEARCHLIGHT] >= 0) {
        drawFlatQuad3D(GFX_VFX_SEARCHLIGHT, vwx + fastCos(G.vessel.ang) * 0.65f, 0.045f, vwz + fastSin(G.vessel.ang) * 0.65f,
                       1.25f, 0.72f, -G.vessel.ang, 15, 23, 255, 248, 205);
    }
    drawFlatQuad3D(VESSELS[G.vessel.kind % 11], vwx, 0.045f, vwz, 0.96f, 0.48f, -G.vessel.ang, 31, 0, ambR, ambG, ambB);

    for (int i = 0; i < sCnt; ++i) {
        bool sunk = G.isShipSunk(ships[i], board);
        if (isPlayerBoard || sunk || G.status != 0) {
            float scx = G.gridToWorldX(ships[i].c0 + (ships[i].horiz ? ships[i].len * 0.5f : 0.5f));
            float scz = G.gridToWorldZ(ships[i].r0 + (ships[i].horiz ? 0.5f : ships[i].len * 0.5f));
            float sw  = ships[i].len * cs * 0.94f;
            float sh  = cs * 0.86f;
            float rot = ships[i].horiz ? 0.0f : -1.570796f;
            float bob = fastSin(G.timeSec * 2.2f + i * 1.4f) * 0.015f;

            if (sunk) {
                drawFlatQuad3D(GFX_VFX_OIL_SLICK, scx, 0.012f, scz, sw * 1.15f, sh * 1.45f, rot, 18, 6, 220, 220, 235);
            } else {
                drawFlatQuad3D(GFX_VFX_SHIP_WAKE, scx, 0.014f, scz, sw * 1.08f, sh * 1.30f, rot, 14, 6, 225, 245, 255);
            }
            drawColorFlatQuad3D(scx + 0.05f, 0.018f, scz + 0.06f, ships[i].horiz ? sw * 0.92f : sh * 0.92f,
                                ships[i].horiz ? sh * 0.82f : sw * 0.82f, 11, 6, 4, 14, 26);

            GfxId sid = shipGfxFor(ships[i].cls, !isPlayerBoard, sunk ? 1 : 0);
            u8 sr = sunk ? (u8)((ambR * 3) >> 2) : ambR;
            u8 sg = sunk ? (u8)((ambG * 3) >> 2) : ambG;
            u8 sb = sunk ? (u8)((ambB * 4) / 5)  : ambB;
            float shipY = sunk ? (0.025f - ships[i].sinkAnim * 0.06f) : (0.055f + bob);
            if (gTexHandle[sid] >= 0) {
                drawFlatQuad3D(sid, scx, shipY, scz, sw, sh, rot, 31, 0, sr, sg, sb);
            } else {
                drawColorFlatQuad3D(scx, shipY, scz, ships[i].horiz ? sw : sh, ships[i].horiz ? sh : sw,
                                    31, 0, isPlayerBoard ? 120 : 200, isPlayerBoard ? 160 : 72, isPlayerBoard ? 195 : 78);
            }
            if (sunk && ships[i].sinkAnim > 0.15f && ships[i].sinkAnim < 0.88f) {
                drawFlatQuad3D(GFX_VFX_SINKING_FOAM, scx, 0.024f, scz, sw * 1.18f, sh * 1.48f, rot, 20, 24, 235, 250, 255);
            }
            if (sunk && ships[i].sinkAnim > 0.55f) {
                drawFlatQuad3D(GFX_OBJ_LIFEBOAT, scx + 0.25f, 0.05f, scz + 0.25f, 0.34f, 0.28f, 0.3f, 28, 25, ambR, ambG, ambB);
                drawFlatQuad3D(isPlayerBoard ? GFX_OBJ_RESCUE_FLARE : GFX_ENEMY_FLARE_BEACON,
                               scx - 0.22f, 0.055f, scz - 0.18f, 0.32f, 0.32f, 0.0f, 29, 26, 255, 225, 195);
            }
        }
    }

    if (!isPlayerBoard) {
        for (int i = 0; i < G.featureCount; ++i) {
            if (G.features[i].triggered) continue;
            if (!G.features[i].revealed && G.status == 0) continue;
            float fx = G.gridToWorldX(G.features[i].c + 0.5f);
            float fz = G.gridToWorldZ(G.features[i].r + 0.5f);
            drawFlatQuad3D(G.features[i].kind == 0 ? GFX_OBJ_SEA_MINE : GFX_OBJ_SUPPLY_CRATE,
                           fx, 0.06f, fz, cs * 0.78f, cs * 0.78f, 0.0f, 30, 8, ambR, ambG, ambB);
        }
    }

    static const GfxId FIRE4[4] = {GFX_VFX_FIRE_0, GFX_VFX_FIRE_2, GFX_VFX_FIRE_4, GFX_VFX_FIRE_6};
    int fireIdx = ((int)(G.timeSec * 10.0f)) & 3;
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            uint8_t st = board[r][c];
            if (st == 0) continue;
            float cx = G.gridToWorldX(c + 0.5f);
            float cz = G.gridToWorldZ(r + 0.5f);
            if (st == 1) {
                if (gTexHandle[GFX_VFX_MISS_RING] >= 0) {
                    drawFlatQuad3D(GFX_VFX_MISS_RING, cx, 0.025f, cz, cs * 0.72f, cs * 0.72f, 0.0f, 24, 7, 220, 248, 255);
                } else {
                    drawColorFlatQuad3D(cx, 0.025f, cz, cs * 0.34f, cs * 0.34f, 22, 7, 190, 238, 255);
                }
            } else if (st == 2) {
                float bDelay = isPlayerBoard ? G.playerBurnDelay[r][c] : G.enemyBurnDelay[r][c];
                bool submerged = false;
                for (int s = 0; s < sCnt; ++s)
                    if (G.shipContains(ships[s], c, r) && G.isShipSunk(ships[s], board) && ships[s].sinkAnim > 0.78f) submerged = true;
                if (!submerged) {
                    if (bDelay <= 0.0f) {
                        drawTiltedQuad3D(FIRE4[(fireIdx + c + r) & 3], cx, 0.24f, cz, cs * 0.85f, cs * 0.92f,
                                         gCam.mode25D ? -38.0f : -75.0f, 0.0f, 0.0f, 28, 9, 255, 245, 220);
                    }
                } else {
                    drawFlatQuad3D(GFX_VFX_BUBBLE_CLUSTER, cx, 0.03f, cz, cs * 0.62f, cs * 0.62f, 0.0f, 18, 7, 200, 245, 255);
                }
            } else if (st == 3) {
                drawOutlineBox3D(cx - cs * 0.44f, cz - cs * 0.44f, cx + cs * 0.44f, cz + cs * 0.44f,
                                 0.035f, 0.035f, 8, isPlayerBoard ? 255 : 46, isPlayerBoard ? 70 : 245, isPlayerBoard ? 90 : 175);
                drawFlatQuad3D(isPlayerBoard ? GFX_ENEMY_SONAR_BUOY : GFX_OBJ_SONAR_BUOY,
                               cx, 0.055f, cz, cs * 0.65f, cs * 0.65f, 0.0f, 28, 8, 255, 255, 255);
            }
        }
    }

    // LAYER 5: HD JUMPING DOLPHINS leaping in 3D space!
    if (regionSupportsDolphins(th.region)) {
        static const GfxId DJUMP6[6] = {GFX_ANIM_DOLPHIN_0,GFX_ANIM_DOLPHIN_1,GFX_ANIM_DOLPHIN_3,GFX_ANIM_DOLPHIN_5,GFX_ANIM_DOLPHIN_6,GFX_ANIM_DOLPHIN_7};
        for (int i = 0; i < MAX_DOLPHINS; ++i) {
            if (G.dolphins[i].jumpT < 0.0f) continue;
            float jt = G.dolphins[i].jumpT;
            float dx = -BOARD_HALF + G.dolphins[i].x * BOARD_SPAN;
            float dz = -BOARD_HALF + G.dolphins[i].y * BOARD_SPAN;
            float liftY = fastSin(jt * 3.14159f) * 0.92f + 0.16f;
            int jf = (int)(jt * 5.99f);
            if (jf < 0) jf = 0; else if (jf > 5) jf = 5;
            bool flip = (fastCos(G.dolphins[i].ang) < 0.0f);
            drawColorFlatQuad3D(dx, 0.022f, dz, 0.55f * (1.0f - liftY * 0.35f), 0.26f * (1.0f - liftY * 0.35f), 11, 27, 4, 16, 30);
            drawBillboard3D(DJUMP6[jf], dx, liftY, dz, 1.08f, 0.64f, 0.0f, 30, 28 + (i & 1), ambR, ambG, ambB, flip);
        }
    }

    // LAYER 6: 3D Projectiles & True-3D Chase-Cam Missile Billboard Sprites
    for (int i = 0; i < MAX_MISSILES; ++i) {
        if (!G.missiles[i].active || G.missiles[i].enemy != isPlayerBoard) continue;
        const Missile& m = G.missiles[i];
        float p = m.prog;
        float mx, my, mz;
        G.missilePos3D(m, p, mx, my, mz);
        float p2 = clampf(p + 0.02f, 0.0f, 1.0f);
        float nx2, ny2, nz2;
        G.missilePos3D(m, p2, nx2, ny2, nz2);

        drawColorFlatQuad3D(mx, 0.025f, mz, 0.30f, 0.30f, 12, 30, 6, 14, 24);

        float vx = nx2 - mx, vy = ny2 - my, vz = nz2 - mz;
        float spd3 = sqrtf(vx * vx + vy * vy + vz * vz);
        float horizLen = sqrtf(vx * vx + vz * vz);
        if (horizLen < 0.001f) {
            vx = G.gridToWorldX(m.tx) - G.gridToWorldX(m.sx);
            vz = G.gridToWorldZ(m.ty) - G.gridToWorldZ(m.sy);
            horizLen = fmaxf(0.01f, sqrtf(vx * vx + vz * vz));
            spd3 = horizLen;
        }
        float dirX = vx / spd3, dirY = vy / spd3, dirZ = vz / spd3;
        float yawDeg = -atan2f(vz, vx) * 57.29578f;
        float pitchRoll = atan2f(vy, horizLen) * 57.29578f;

        bool anim2 = ((((int)(G.timeSec * 16.0f)) + i) & 1) != 0;
        bool isBoost   = (p < 0.18f);
        bool isDamaged = (m.hasFlakGraze && p >= 0.56f && p <= 0.82f);
        bool isBank    = (m.hasHighGBank && p >= 0.28f && p <= 0.62f && !isDamaged);
        bool isDiving  = (p > 0.60f && !m.hasSeaSkim);

        bool useChase3D = (gCam.mode == CAM_MISSILE_FOLLOW && gCam.trackMissileIdx == i &&
                           gCam.zoomAngle != ZCA_SIDE_TRACK && !m.salvo);

        u8 mr = flir ? 255 : (m.enemy ? 255 : 255);
        u8 mg = flir ? 245 : (m.enemy ? 185 : 255);
        u8 mb = flir ? 215 : (m.enemy ? 185 : 255);

        if (useChase3D) {
            // TRUE 3D CAMERA-FACING BILLBOARD using dedicated 3/4 rear-quarter Chase-Cam sprites!
            GfxId cid = anim2 ? GFX_CAM_MISSILE_CRUISE_2 : GFX_CAM_MISSILE_CRUISE_0;
            if (isBoost)        cid = anim2 ? GFX_CAM_MISSILE_BOOST_2   : GFX_CAM_MISSILE_BOOST_0;
            else if (isDamaged) cid = anim2 ? GFX_CAM_MISSILE_DAMAGED_2 : GFX_CAM_MISSILE_DAMAGED_0;
            else if (isDiving)  cid = anim2 ? GFX_CAM_MISSILE_DIVE_2    : GFX_CAM_MISSILE_DIVE_0;
            else if (isBank)    cid = (m.bankDir < 0.0f) ? GFX_CAM_MISSILE_BANK_L_0 : GFX_CAM_MISSILE_BANK_R_0;

            // Mirror horizontally if screen-projected velocity goes left so nose ALWAYS faces target!
            float scrVx = dirX * gCamRightX + dirY * gCamRightY + dirZ * gCamRightZ;
            bool flipX = (scrVx < -0.04f);
            float wobRad = isDamaged ? (fastSin(G.timeSec * 42.0f) * 0.14f) : 0.0f;

            drawBillboard3D(cid, mx, my, mz, 1.24f, 0.86f, wobRad, 30, 34, mr, mg, mb, flipX);

            if (m.hasMachCone && p >= 0.28f && p <= 0.60f) {
                GfxId mc = anim2 ? GFX_VFX_MISSILE_MACH_CONE_2 : GFX_VFX_MISSILE_MACH_CONE_0;
                drawBillboard3D(mc, mx + dirX * 0.08f, my + dirY * 0.08f, mz + dirZ * 0.08f,
                                1.10f, 0.90f, 0.0f, 20, 35, flir ? 190 : 235, flir ? 235 : 248, 255, flipX);
            }
            if (isDiving && p >= 0.68f) {
                GfxId hg = anim2 ? GFX_VFX_MISSILE_HEAT_GLOW_2 : GFX_VFX_MISSILE_HEAT_GLOW_0;
                drawBillboard3D(hg, mx + dirX * 0.30f, my + dirY * 0.30f, mz + dirZ * 0.30f,
                                0.85f, 0.60f, -0.35f, 24, 36, 255, 225, 165, flipX);
            }
        } else {
            // Overhead tactical or Side Optical Telephoto profile view — flame strictly attached along 3D velocity!
            GfxId mid = anim2 ? GFX_PROJ_CRUISE_MISSILE_2 : GFX_PROJ_CRUISE_MISSILE_0;
            if (m.enemy) {
                if (m.salvo) mid = isDiving ? GFX_ENEMY_SALVO_ROCKET_DIVE_0 : GFX_ENEMY_SALVO_ROCKET_0;
                else if (isBoost) mid = GFX_ENEMY_CRUISE_MISSILE_BOOST_0;
                else if (isDiving) mid = GFX_ENEMY_CRUISE_MISSILE_DIVE_0;
                else mid = GFX_ENEMY_CRUISE_MISSILE_0;
            } else if (m.salvo) {
                if (isBoost) mid = GFX_PROJ_SALVO_ROCKET_BOOST_0;
                else if (isDiving) mid = GFX_PROJ_SALVO_ROCKET_DIVE_0;
                else mid = GFX_PROJ_SALVO_ROCKET_0;
            } else {
                if (isBoost) mid = GFX_PROJ_CRUISE_MISSILE_BOOST_0;
                else if (isDamaged) mid = GFX_PROJ_CRUISE_MISSILE_DAMAGED_0;
                else if (isDiving) mid = anim2 ? GFX_PROJ_CRUISE_MISSILE_DIVE_2 : GFX_PROJ_CRUISE_MISSILE_DIVE_0;
                else if (isBank) mid = GFX_PROJ_CRUISE_MISSILE_BANK_0;
            }

            GfxId flm = isBoost ? GFX_VFX_THRUSTER_PLUME : (anim2 ? GFX_VFX_MISSILE_FLAME_2 : GFX_VFX_MISSILE_FLAME_0);
            float mScale = (gCam.mode == CAM_MISSILE_FOLLOW) ? 1.18f : 0.94f;
            float back = (isBoost ? 0.42f : 0.36f) * mScale;
            float wobRoll = isDamaged ? (fastSin(G.timeSec * 45.0f) * 10.0f) : 0.0f;
            float tiltX = (gCam.mode == CAM_MISSILE_FOLLOW) ? -14.0f : (gCam.mode25D ? -38.0f : -78.0f);

            drawTiltedQuad3D(flm, mx - dirX * back, my - dirY * back, mz - dirZ * back,
                             (isBoost ? 0.68f : 0.56f) * mScale, (isBoost ? 0.34f : 0.28f) * mScale,
                             tiltX, yawDeg, pitchRoll + wobRoll, 28, 33, 255, flir ? 255 : 232, flir ? 235 : 185);
            drawTiltedQuad3D(mid, mx, my, mz, 0.82f * mScale, 0.42f * mScale, tiltX, yawDeg, pitchRoll + wobRoll, 30, 34, mr, mg, mb);

            if (m.hasMachCone && p >= 0.28f && p <= 0.60f) {
                GfxId mc = anim2 ? GFX_VFX_MISSILE_MACH_CONE_2 : GFX_VFX_MISSILE_MACH_CONE_0;
                drawTiltedQuad3D(mc, mx + dirX * 0.06f, my + dirY * 0.06f, mz + dirZ * 0.06f,
                                 0.88f * mScale, 0.72f * mScale, tiltX, yawDeg, pitchRoll, 20, 35,
                                 flir ? 190 : 235, flir ? 235 : 248, 255);
            }
            if (isDiving && p >= 0.68f) {
                GfxId hg = anim2 ? GFX_VFX_MISSILE_HEAT_GLOW_2 : GFX_VFX_MISSILE_HEAT_GLOW_0;
                drawTiltedQuad3D(hg, mx + dirX * 0.22f, my + dirY * 0.22f, mz + dirZ * 0.22f,
                                 0.70f * mScale, 0.50f * mScale, tiltX, yawDeg, pitchRoll, 24, 36, 255, 225, 165);
            }
        }
    }

    for (int i = 0; i < MAX_TORPS; ++i) {
        if (!G.torps[i].active || G.torps[i].enemy != isPlayerBoard) continue;
        float tx = G.gridToWorldX(G.torps[i].col + 0.5f);
        float tz = G.gridToWorldZ(G.torps[i].gy);
        drawFlatQuad3D(GFX_VFX_TORPEDO_WAKE, tx, 0.025f, tz + (G.torps[i].enemy ? -0.45f : 0.45f), 0.36f, 0.85f, 0.0f, 20, 7, 210, 245, 255);
        drawFlatQuad3D(G.torps[i].enemy ? GFX_ENEMY_TORPEDO : GFX_PROJ_TORPEDO, tx, 0.045f, tz, 0.65f, 0.28f,
                       G.torps[i].enemy ? -1.5708f : 1.5708f, 30, 11, 255, 255, 255);
    }

    for (int i = 0; i < MAX_JETS; ++i) {
        if (!G.jets[i].active || G.jets[i].enemy != isPlayerBoard) continue;
        float jx = G.jets[i].enemy ? ((n + 1.5f) - G.jets[i].prog * (n + 3.0f)) : (-1.5f + G.jets[i].prog * (n + 3.0f));
        float wxj = G.gridToWorldX(jx);
        float wzj = G.gridToWorldZ(G.jets[i].row + 0.5f);
        drawFlatQuad3D(GFX_VFX_JET_CONTRAIL, wxj + (G.jets[i].enemy ? 0.85f : -0.85f), 1.32f, wzj, 1.35f, 0.42f, 0.0f, 18, 13, 240, 250, 255, G.jets[i].enemy);
        drawFlatQuad3D(G.jets[i].enemy ? GFX_ENEMY_JET : GFX_VFX_FIGHTER_JET, wxj, 1.38f, wzj, 1.30f, 1.10f, 0.0f, 30, 14, 255, 255, 255, G.jets[i].enemy);
    }

    for (int b = 0; b < MAX_BOMBS; ++b) {
        if (!G.bombs[b].active || G.bombs[b].enemy != isPlayerBoard) continue;
        float bx = G.gridToWorldX(G.bombs[b].col + 0.5f);
        float bz = G.gridToWorldZ(G.bombs[b].row + 0.5f);
        float shSz = lerpf(0.14f, 0.34f, clampf(G.bombs[b].prog, 0.0f, 1.0f));
        drawColorFlatQuad3D(bx, 0.025f, bz, shSz, shSz, 14, 30, 6, 14, 24);
        drawBillboard3D(G.bombs[b].enemy ? GFX_ENEMY_AERIAL_BOMB : GFX_PROJ_AERIAL_BOMB,
                        bx, G.bombs[b].yH, bz, 0.46f, 0.26f, -1.5708f, 30, 34, 255, 245, 235);
    }

    if (G.sat.active && G.sat.enemy == isPlayerBoard) {
        float beamZ = -BOARD_HALF + G.sat.prog * BOARD_SPAN;
        drawColorFlatQuad3D(0.0f, 0.08f, beamZ, BOARD_SPAN, 0.24f, 16, 12, G.sat.enemy ? 255 : 175, G.sat.enemy ? 70 : 120, G.sat.enemy ? 96 : 255);
        drawColorFlatQuad3D(0.0f, 0.09f, beamZ, BOARD_SPAN, 0.05f, 31, 0, 245, 235, 255);
        drawFlatQuad3D(G.sat.enemy ? GFX_ENEMY_SATELLITE : GFX_OBJ_SATELLITE, 0.0f, 1.65f, beamZ, 1.35f, 0.72f, 0.0f, 30, 14, 255, 255, 255);
    }

    static const GfxId EXP6[6] = {GFX_VFX_EXP_0,GFX_VFX_EXP_1,GFX_VFX_EXP_2,GFX_VFX_EXP_3,GFX_VFX_EXP_5,GFX_VFX_EXP_7};
    static const GfxId SPL4[4] = {GFX_VFX_SPLASH_0,GFX_VFX_SPLASH_2,GFX_VFX_SPLASH_4,GFX_VFX_SPLASH_6};
    for (int i = 0; i < MAX_FX; ++i) {
        if (!G.fx[i].active || G.fx[i].onPlayer != isPlayerBoard) continue;
        float fxX = G.gridToWorldX(G.fx[i].gx);
        float fxZ = G.gridToWorldZ(G.fx[i].gy);
        float p = G.fx[i].prog;
        int a = (int)((1.0f - p * 0.55f) * 30.0f);
        if (a < 4) a = 4;
        int pid = 37 + (i & 7);
        if (G.fx[i].kind == 0) {
            int fIdx = (int)(p * 5.99f);
            if (fIdx < 0) fIdx = 0; else if (fIdx > 5) fIdx = 5;
            float sz = cs * 1.45f * G.fx[i].scale * (0.75f + p * 0.55f);
            drawBillboard3D(EXP6[fIdx], fxX, G.fx[i].yH + p * 0.38f, fxZ, sz, sz, 0.0f, a, pid, 255, 245, 225);
        } else if (G.fx[i].kind == 1) {
            int fIdx = (int)(p * 3.99f) & 3;
            float sz = cs * 1.25f * G.fx[i].scale * (0.72f + p * 0.45f);
            drawBillboard3D(SPL4[fIdx], fxX, G.fx[i].yH + p * 0.22f, fxZ, sz, sz, 0.0f, a, pid, 230, 250, 255);
        } else if (G.fx[i].kind == 2) {
            float sz = cs * (0.8f + p * 3.4f) * G.fx[i].scale;
            GfxId sw = (gTexHandle[GFX_VFX_SONAR_WAVE] >= 0) ? GFX_VFX_SONAR_WAVE : GFX_VFX_SHOCKWAVE_RING;
            drawFlatQuad3D(sw, fxX, 0.06f, fxZ, sz, sz, 0.0f, (int)((1.0f - p) * 28.0f), pid,
                           G.fx[i].enemyTint ? 255 : 46, G.fx[i].enemyTint ? 75 : 245, G.fx[i].enemyTint ? 95 : 185);
        } else if (G.fx[i].kind == 3) {
            GfxId ln = (p > 0.48f) ? GFX_VFX_MISSILE_LAUNCH_2 : GFX_VFX_MISSILE_LAUNCH_0;
            drawBillboard3D(ln, fxX, G.fx[i].yH, fxZ, 0.90f, 0.90f, 0.0f, a, pid, 255, 240, 210);
        } else if (G.fx[i].kind == 4) {
            float sz = cs * (0.65f + p * 2.4f) * G.fx[i].scale;
            drawFlatQuad3D(GFX_VFX_SHOCKWAVE_RING, fxX, 0.055f, fxZ, sz, sz, p * 1.4f, (int)((1.0f - p) * 26.0f), pid,
                           255, G.fx[i].enemyTint ? 110 : 225, G.fx[i].enemyTint ? 110 : 165);
        } else if (G.fx[i].kind == 5) {
            GfxId sm = ((i + (int)(p * 2.0f)) & 1) ? GFX_VFX_MISSILE_SMOKE_2 : GFX_VFX_MISSILE_SMOKE_0;
            float sz = (0.28f + p * 0.44f) * G.fx[i].scale;
            drawBillboard3D(sm, fxX, G.fx[i].yH, fxZ, sz, sz, p * 1.2f, (int)((1.0f - p) * 20.0f), pid,
                            flir ? 195 : 225, flir ? 215 : 232, flir ? 235 : 240);
        } else if (G.fx[i].kind == 6) {
            GfxId bs = (p > 0.5f) ? GFX_VFX_MISSILE_BOOSTER_SEP_2 : GFX_VFX_MISSILE_BOOSTER_SEP_0;
            float sz = 0.72f * G.fx[i].scale;
            drawBillboard3D(bs, fxX, G.fx[i].yH, fxZ, sz, sz, p * 2.8f, a, pid, 255, 240, 220);
        } else if (G.fx[i].kind == 7) {
            GfxId flr = (p > 0.5f) ? GFX_VFX_MISSILE_FLARE_2 : GFX_VFX_MISSILE_FLARE_0;
            float sz = (0.85f + p * 0.65f) * G.fx[i].scale;
            drawBillboard3D(flr, fxX, G.fx[i].yH, fxZ, sz, sz, 0.0f, a, pid, 255, 245, 210);
        } else if (G.fx[i].kind == 8) {
            float sz = (0.45f + p * 0.45f) * G.fx[i].scale;
            drawBillboard3D(GFX_VFX_EMBER_SPARK, fxX, G.fx[i].yH, fxZ, sz, sz, p * 1.6f, (int)((1.0f - p) * 30.0f), pid, 255, 235, 160);
        } else if (G.fx[i].kind == 9) {
            GfxId dsm = ((i + (int)(p * 2.0f)) & 1) ? GFX_VFX_MISSILE_DMG_SMOKE_2 : GFX_VFX_MISSILE_DMG_SMOKE_0;
            float sz = (0.36f + p * 0.56f) * G.fx[i].scale;
            drawBillboard3D(dsm, fxX, G.fx[i].yH, fxZ, sz, sz, p * 1.1f, (int)((1.0f - p) * 25.0f), pid, 255, 225, 200);
        } else if (G.fx[i].kind == 10) {
            GfxId skm = (p > 0.5f) ? GFX_VFX_MISSILE_WATER_SKIM_2 : GFX_VFX_MISSILE_WATER_SKIM_0;
            float sz = (0.72f + p * 0.48f) * G.fx[i].scale;
            drawFlatQuad3D(skm, fxX, 0.045f, fxZ, sz * 1.35f, sz, 0.0f, (int)((1.0f - p) * 26.0f), pid, 225, 248, 255);
        } else if (G.fx[i].kind == 11) {
            float sz = (1.45f + p * 0.90f) * G.fx[i].scale;
            drawBillboard3D(GFX_VFX_MIST_BANK, fxX, G.fx[i].yH, fxZ, sz * 1.4f, sz * 0.85f, 0.0f, (int)((1.0f - p) * 22.0f), pid, 235, 245, 255);
        } else if (G.fx[i].kind == 12) {
            drawBillboard3D(G.fx[i].enemyTint ? GFX_ENEMY_AERIAL_BOMB : GFX_PROJ_AERIAL_BOMB,
                            fxX, G.fx[i].yH, fxZ, 0.45f, 0.25f, -1.57f, 30, pid, 255, 245, 235);
        }
    }

    // LAYER 7: Helicopter (+ Night Searchlight), Birds (Seagulls/Parrots/Toucans/Albatross + Diving), Clouds 0..3, Snow & Storm
    float hx = -BOARD_HALF + G.heli.x * BOARD_SPAN;
    float hz = -BOARD_HALF + G.heli.y * BOARD_SPAN;
    if ((wx == WX_NIGHT || wx == WX_STORM || wx == WX_MIST) && gTexHandle[GFX_VFX_SEARCHLIGHT] >= 0) {
        drawFlatQuad3D(GFX_VFX_SEARCHLIGHT, hx + fastCos(G.heli.ang) * 0.72f, 0.12f, hz + fastSin(G.heli.ang) * 0.72f,
                       1.45f, 0.85f, -G.heli.ang, 12, 46, 255, 248, 200);
    }
    drawFlatQuad3D(GFX_OBJ_HELI_BODY, hx, 1.30f, hz, 0.76f, 0.54f, -G.heli.ang, 30, 47, ambR, ambG, ambB);
    drawFlatQuad3D(GFX_OBJ_HELI_ROTOR, hx, 1.36f, hz, 0.82f, 0.82f, G.timeSec * 22.0f, 20, 48, 220, 235, 245);

    static const GfxId GULL4[4]     = {GFX_ANIM_SEAGULL_0,GFX_ANIM_SEAGULL_2,GFX_ANIM_SEAGULL_4,GFX_ANIM_SEAGULL_6};
    static const GfxId PARROT4[4]   = {GFX_ANIM_PARROT_0,GFX_ANIM_PARROT_2,GFX_ANIM_PARROT_4,GFX_ANIM_PARROT_6};
    static const GfxId TOUCAN4[4]   = {GFX_ANIM_TOUCAN_0,GFX_ANIM_TOUCAN_2,GFX_ANIM_TOUCAN_4,GFX_ANIM_TOUCAN_6};
    static const GfxId ALBAT4[4]    = {GFX_ANIM_ALBATROSS_0,GFX_ANIM_ALBATROSS_1,GFX_ANIM_ALBATROSS_2,GFX_ANIM_ALBATROSS_3};
    static const GfxId FLAMINGO4[4] = {GFX_ANIM_FLAMINGO_0,GFX_ANIM_FLAMINGO_1,GFX_ANIM_FLAMINGO_2,GFX_ANIM_FLAMINGO_3};
    for (int i = 0; i < MAX_BIRDS; ++i) {
        float bx = -BOARD_HALF + G.birds[i].x * BOARD_SPAN;
        float bz = -BOARD_HALF + G.birds[i].y * BOARD_SPAN;
        int wf = ((int)G.birds[i].wing) & 3;
        float diveCycle = wrap01(G.timeSec * 0.11f + i * 0.27f);
        float by = 1.48f;
        GfxId bid = (G.birds[i].kind == 4) ? FLAMINGO4[wf]
                  : ((G.birds[i].kind == 2) ? TOUCAN4[wf]
                  : ((G.birds[i].kind == 1) ? PARROT4[wf]
                  : ((G.birds[i].kind == 3) ? ALBAT4[wf] : GULL4[wf])));
        if ((G.birds[i].kind == 0 || G.birds[i].kind == 3) && diveCycle > 0.82f) {
            float dtNorm = (diveCycle - 0.82f) / 0.18f;
            by = 1.48f - fastSin(dtNorm * 3.14159f) * 1.15f;
            bid = (G.birds[i].kind == 0)
                  ? ((dtNorm > 0.50f) ? GFX_BIRD_SEAGULL_CATCH : GFX_BIRD_SEAGULL_DIVE)
                  : ((dtNorm > 0.50f) ? GFX_BIRD_ALBATROSS_CATCH : GFX_BIRD_ALBATROSS_DIVE);
        }
        drawFlatQuad3D(bid, bx, by, bz, 0.58f, 0.48f, -G.birds[i].ang, 29, 49 + (i & 1), ambR, ambG, ambB);
    }

    static const GfxId CLOUD4[4] = {GFX_ENV_CLOUD_0, GFX_ENV_CLOUD_1, GFX_ENV_CLOUD_2, GFX_ENV_CLOUD_3};
    for (int i = 0; i < MAX_CLOUDS; ++i) {
        float cx = -6.0f + G.clouds[i].x * 12.0f;
        float cz = -4.6f + G.clouds[i].y * 9.2f;
        drawFlatQuad3D(CLOUD4[G.clouds[i].kind & 3],
                       cx, 2.05f, cz, 2.4f * G.clouds[i].sc, 1.20f * G.clouds[i].sc, 0.0f, 12, 51 + (i & 1), ambR, ambG, ambB);
    }

    if (wx == WX_SNOW) {
        for (int i = 0; i < 18; ++i) {
            float sx = -BOARD_HALF + G.drops[i].x * BOARD_SPAN;
            float sz = -BOARD_HALF + G.drops[i].y * BOARD_SPAN;
            GfxId sf = ((i & 1) && gTexHandle[GFX_VFX_SNOWFLAKE_1] >= 0) ? GFX_VFX_SNOWFLAKE_1 : GFX_VFX_SNOWFLAKE_0;
            drawFlatQuad3D(sf, sx, 1.55f, sz, 0.22f, 0.22f, G.timeSec + i, 22, 53, 235, 245, 255);
        }
    } else if (wx == WX_STORM) {
        for (int i = 0; i < 16; ++i) {
            float rx = -BOARD_HALF + G.drops[i].x * BOARD_SPAN;
            float rz = -BOARD_HALF + G.drops[i].y * BOARD_SPAN;
            drawBillboard3D(GFX_VFX_RAIN_STREAK, rx, 1.35f, rz, 0.16f, 0.65f, 0.24f, 16, 53, 190, 225, 255);
        }
    }
    if (G.lightningFlash > 0.05f) {
        drawBillboard3D(GFX_VFX_LIGHTNING_BOLT, 0.0f, 1.55f, -1.2f, 1.2f, 2.6f, 0.0f, (int)(G.lightningFlash * 30.0f), 54, 235, 248, 255);
    }

    if (M.state == APP_PLAYING && G.status == 0 && gCam.mode == CAM_TACTICAL) {
        float rx0 = G.gridToWorldX((float)G.cursorC), rz0 = G.gridToWorldZ((float)G.cursorR);
        float rx1 = rx0 + cs, rz1 = rz0 + cs;
        u8 rr = 255, rg = 230, rb = 75;
        if (G.activeWeapon == W_SONAR) {
            rr = 46; rg = 245; rb = 175;
            drawOutlineBox3D(rx0 - cs, rz0 - cs, rx1 + cs, rz1 + cs, 0.05f, 0.045f, 18, rr, rg, rb);
        } else if (G.activeWeapon == W_TORPEDO) {
            rr = 56; rg = 200; rb = 255;
            drawColorFlatQuad3D(rx0 + cs * 0.5f, 0.04f, 0.0f, cs, BOARD_SPAN, 9, 17, rr, rg, rb);
        } else if (G.activeWeapon == W_JETS) {
            rr = 255; rg = 175; rb = 64;
            drawColorFlatQuad3D(0.0f, 0.04f, rz0 + cs * 0.5f, BOARD_SPAN, cs, 9, 17, rr, rg, rb);
        } else if (G.activeWeapon == W_SALVO) {
            rr = 255; rg = 86; rb = 134;
            drawColorFlatQuad3D(rx0 + cs * 0.5f, 0.04f, rz0 + cs * 0.5f, cs * 3.0f, cs, 9, 17, rr, rg, rb);
            drawColorFlatQuad3D(rx0 + cs * 0.5f, 0.04f, rz0 + cs * 0.5f, cs, cs * 3.0f, 9, 17, rr, rg, rb);
        }
        drawOutlineBox3D(rx0 + 0.03f, rz0 + 0.03f, rx1 - 0.03f, rz1 - 0.03f, 0.06f, 0.055f, 18, rr, rg, rb);
    }

    // LAYER 8: 3D ORTHOGRAPHIC HUD OVERLAY (z in [+2.4 .. +3.5] -> ALWAYS strictly in front!)
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0f, 4.0f, 3.0f, 0.0f, -4.0f, 4.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    if (M.state == APP_MENU) {
        renderMenuOverlay3D();
        return;
    }

    if (gCam.letterbox > 0.02f) {
        // Cloud Occlusion atmospheric wash across camera lens
        if (gCam.cloudWash > 0.04f) {
            int cwA = (int)(gCam.cloudWash * 18.0f);
            if (cwA > 0) hudRect(0.0f, 17.0f, 256.0f, 134.0f, 230, 242, 255, cwA, 22, 2.74f);
        }

        float barH = 17.0f * gCam.letterbox;
        hudRect(0.0f, 0.0f, 256.0f, barH, 4, 9, 16, 31, 23, 2.80f);
        hudRect(0.0f, 168.0f - barH, 256.0f, barH, 4, 9, 16, 31, 23, 2.80f);

        // Optical EO/IR Targeting Brackets & Reticle inside Zoom Viewport
        bool hotAlert = (gCam.curSit == MZS_FLAK_DAMAGE || gCam.curSit == MZS_KILL_CAM ||
                         gCam.curSit == MZS_DIRECT_HIT  || gCam.curSit == MZS_MINE_CHAIN);
        u8 retR = hotAlert ? 255 : (flir ? 120 : 95);
        u8 retG = hotAlert ? 175 : (flir ? 255 : 230);
        u8 retB = hotAlert ? 60  : (flir ? 145 : 255);
        if (gCam.letterbox > 0.55f) {
            // Corner brackets around center tracking box (98..158, 58..110)
            hudRect(96.0f,  56.0f, 10.0f, 1.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(96.0f,  56.0f, 1.0f, 10.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(150.0f, 56.0f, 10.0f, 1.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(159.0f, 56.0f, 1.0f, 10.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(96.0f,  111.0f, 10.0f, 1.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(96.0f,  102.0f, 1.0f, 10.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(150.0f, 111.0f, 10.0f, 1.0f, retR, retG, retB, 22, 21, 2.76f);
            hudRect(159.0f, 102.0f, 1.0f, 10.0f, retR, retG, retB, 22, 21, 2.76f);
            // Center fine tick marks
            hudRect(123.0f, 83.0f, 4.0f, 1.0f, retR, retG, retB, 20, 21, 2.76f);
            hudRect(129.0f, 83.0f, 4.0f, 1.0f, retR, retG, retB, 20, 21, 2.76f);
            hudRect(128.0f, 78.0f, 1.0f, 4.0f, retR, retG, retB, 20, 21, 2.76f);
            hudRect(128.0f, 85.0f, 1.0f, 4.0f, retR, retG, retB, 20, 21, 2.76f);
        }

        // Top Bar: Current Situation Title + Tappable CAM Angle Button
        const char* sitTitle = MZS_LABEL[(int)gCam.curSit < 17 ? (int)gCam.curSit : 0];
        if (gCam.mode == CAM_IMPACT_SLOWMO || gCam.timeScale < 0.5f) {
            hudText(5.0f, 6.0f, sitTitle, 255, 212, 78, 1.0f, 2.95f);
        } else {
            hudText(5.0f, 6.0f, sitTitle, retR, retG, retB, 1.0f, 2.95f);
        }
        hudRect(198.0f, 2.0f, 55.0f, 13.0f, 16, 42, 66, 31, 24, 2.86f);
        hudBorder(198.0f, 2.0f, 55.0f, 13.0f, retR, retG, retB, 2.90f);
        char camBtn[16];
        std::snprintf(camBtn, sizeof(camBtn), "CAM:%s", ZCA_LABEL[(int)gCam.zoomAngle & 3]);
        hudText(202.0f, 6.0f, camBtn, 235, 248, 255, 1.0f, 2.95f);

        // Bottom Bar: Live Optical Telemetry + Controls Hint
        char telem[64];
        int zInt = (int)(gCam.telemZoomX + 0.5f);
        int m10  = (int)(gCam.telemMach * 10.0f + 0.5f);
        int aInt = (int)(gCam.telemAlt + 0.5f);
        std::snprintf(telem, sizeof(telem), "ZOOM:%dX M%d.%d ALT:%dM  L/R:CAM B:SKIP",
                      zInt, m10 / 10, m10 % 10, aInt);
        hudText(5.0f, 156.0f, telem, 190, 230, 248, 1.0f, 2.95f);
    } else {
        hudRect(3.0f, 3.0f, 54.0f, 13.0f, 8, 20, 34, 24, 20, 2.40f);
        hudBorder(3.0f, 3.0f, 54.0f, 13.0f, 48, 110, 155, 2.45f);
        if (G.showPlayerOnBot) hudText(7.0f, 7.0f, "MY FLEET", 80, 245, 180, 1.0f, 2.55f);
        else if (!G.playerTurn || G.hasActiveProjectiles()) hudText(7.0f, 7.0f, "WAIT...", 255, 95, 110, 1.0f, 2.55f);
        else hudText(7.0f, 7.0f, "ATTACK!", 255, 220, 85, 1.0f, 2.55f);

        // Compact tappable [MENU] button so touch-only players can pause/load saves anytime
        hudRect(60.0f, 3.0f, 34.0f, 13.0f, 12, 30, 50, 25, 20, 2.40f);
        hudBorder(60.0f, 3.0f, 34.0f, 13.0f, 80, 175, 225, 2.45f);
        hudText(65.0f, 7.0f, "MENU", 195, 235, 255, 1.0f, 2.55f);

        if (G.showPlayerOnBot && G.shotsFired == 0) {
            hudRect(3.0f, 18.0f, 54.0f, 11.0f, 12, 32, 48, 22, 20, 2.40f);
            hudText(7.0f, 21.0f, "TAP:ROT", 255, 225, 110, 1.0f, 2.55f);
        }

        // DEDICATED ZOOM IN (Z+) & ZOOM OUT (Z-) + 2.5D/TOP BUTTONS
        bool canIn  = (gCam.targetZoom < 2.75f);
        bool canOut = (gCam.targetZoom > 1.05f);

        hudRect(225.0f, 4.0f, 28.0f, 20.0f, canIn ? 18 : 10, canIn ? 54 : 18, canIn ? 86 : 28, 26, 20, 2.40f);
        hudBorder(225.0f, 4.0f, 28.0f, 20.0f, canIn ? 90 : 40, canIn ? 225 : 60, canIn ? 255 : 80, 2.45f);
        hudText(231.0f, 11.0f, "Z+", canIn ? 140 : 90, canIn ? 245 : 105, 255, 1.0f, 2.55f);

        hudRect(225.0f, 27.0f, 28.0f, 20.0f, canOut ? 18 : 10, canOut ? 54 : 18, canOut ? 86 : 28, 26, 20, 2.40f);
        hudBorder(225.0f, 27.0f, 28.0f, 20.0f, canOut ? 90 : 40, canOut ? 225 : 60, canOut ? 255 : 80, 2.45f);
        hudText(231.0f, 34.0f, "Z-", canOut ? 140 : 90, canOut ? 245 : 105, 255, 1.0f, 2.55f);

        hudRect(225.0f, 50.0f, 28.0f, 18.0f, 16, 38, 60, 26, 20, 2.40f);
        hudBorder(225.0f, 50.0f, 28.0f, 18.0f, 255, 205, 85, 2.45f);
        hudText(228.0f, 56.0f, gCam.mode25D ? "2.5D" : "TOP", 255, 225, 110, 1.0f, 2.55f);

        char zBuf[12];
        int z10 = (int)(gCam.zoom * 10.0f + 0.5f);
        std::snprintf(zBuf, sizeof(zBuf), "%d.%dX", z10 / 10, z10 % 10);
        hudRect(225.0f, 70.0f, 28.0f, 12.0f, 8, 18, 30, 24, 20, 2.40f);
        hudText(228.0f, 73.0f, zBuf, gCam.zoom > 1.08f ? 80 : 175, gCam.zoom > 1.08f ? 245 : 210, gCam.zoom > 1.08f ? 175 : 235, 1.0f, 2.55f);
    }

    hudRect(0.0f, 168.0f, 256.0f, 24.0f, 8, 20, 34, 31, 24, 3.00f);
    hudRect(0.0f, 168.0f, 256.0f, 1.0f, 55, 125, 175, 31, 24, 3.05f);

    const char* labels[7] = {"CAN", "SNR", "TRP", "SLV", "JET", "SAT", "FLT"};
    const char* lockTag[6] = {"", "S50", "S54", "S58", "S62", "S66"};
    const u8 cr[7] = {90,  46,  56, 255, 255, 192, 148};
    const u8 cg[7] = {195, 230, 189,  92, 196, 132, 196};
    const u8 cb[7] = {255, 166, 248, 138,  64, 252, 230};

    for (int i = 0; i < 7; ++i) {
        float bx = 3.0f + i * 36.0f;
        bool unlocked = (i == 0 || i == 6) || G.weaponUnlocked(i);
        bool sel = (i < 6 && G.activeWeapon == i) || (i == 6 && G.showPlayerOnBot);
        bool avail = (i == 0 || i == 6) || (unlocked && G.charges[i] > 0);
        hudRect(bx, 170.0f, 35.0f, 20.0f,
                sel ? 24 : (avail ? 14 : 10),
                sel ? 72 : (avail ? 34 : 15),
                sel ? 108 : (avail ? 54 : 22), 31, 25, 3.10f);
        hudBorder(bx, 170.0f, 35.0f, 20.0f,
                  sel ? cr[i] : (avail ? 44 : 26),
                  sel ? cg[i] : (avail ? 88 : 34),
                  sel ? cb[i] : (avail ? 122 : 44), 3.15f);
        hudText(bx + 5.0f, 173.0f, labels[i], avail ? cr[i] : 80, avail ? cg[i] : 90, avail ? cb[i] : 100, 1.0f, 3.22f);
        if (i >= 1 && i <= 5) {
            if (!unlocked) {
                hudText(bx + 7.0f, 181.0f, lockTag[i], 98, 108, 122, 1.0f, 3.22f);
            } else {
                char q[8]; std::snprintf(q, sizeof(q), "X%d", G.charges[i]);
                hudText(bx + 11.0f, 181.0f, q, avail ? 245 : 78, avail ? 250 : 88, avail ? 255 : 98, 1.0f, 3.22f);
            }
        } else if (i == 0) {
            hudText(bx + 9.0f, 181.0f, "INF", 210, 240, 255, 1.0f, 3.22f);
        } else {
            hudText(bx + 5.0f, 181.0f, G.showPlayerOnBot ? "FOE" : "YOU", 210, 240, 255, 1.0f, 3.22f);
        }
    }

    if (G.status != 0) {
        hudRect(24.0f, 56.0f, 208.0f, 52.0f, 8, 22, 38, 29, 26, 3.35f);
        hudBorder(24.0f, 56.0f, 208.0f, 52.0f, 255, G.status == 1 ? 220 : 80, G.status == 1 ? 80 : 95, 3.40f);
        hudText(48.0f, 68.0f, G.status == 1 ? "SECTOR CLEARED!" : "FLEET DESTROYED!",
                255, G.status == 1 ? 230 : 100, G.status == 1 ? 90 : 110, 1.8f, 3.48f);
        const char* hint = (G.statusLockFrames > 0) ? "STAND BY..." : (G.status == 1 ? "A/TAP: NEXT  B: MENU" : "A/TAP: RETRY  B: MENU");
        hudText((G.statusLockFrames > 0) ? 102.0f : 52.0f, 92.0f, hint, 225, 245, 255, 1.0f, 3.48f);
    }

    if (M.state == APP_PAUSE) {
        renderPauseOverlay3D();
    }
}

// =========================================================================
// TOP SCREEN 2D TACTICAL COMMAND CENTER (Sub Engine on VRAM_C @ 30-60 FPS)
// =========================================================================
static void drawMiniBoardTop(int bx, int by, int bw, int bh, bool isPlayerBoard) {
    int n = G.gridN;
    int cell = (bw < bh ? bw : bh) / n;
    int span = cell * n;
    int gx0 = bx + (bw - span) / 2;
    int gy0 = by + (bh - span) / 2;

    fillRect(fbTop, bx, by, bw, bh, isPlayerBoard ? rgb8(7, 42, 72) : rgb8(10, 34, 62));
    int waveOff = ((int)(G.timeSec * 14.0f)) & 15;
    for (int wy = by + waveOff; wy < by + bh; wy += 16) {
        fillRectA(fbTop, bx + 2, wy, bw - 4, 1, rgb8(32, 95, 138), 10);
    }

    u16 gridCol = isPlayerBoard ? rgb8(48, 128, 175) : rgb8(70, 138, 185);
    for (int i = 0; i <= n; ++i) {
        fillRect(fbTop, gx0 + i * cell, gy0, 1, span, gridCol);
        fillRect(fbTop, gx0, gy0 + i * cell, span, 1, gridCol);
    }

    const Ship* ships = isPlayerBoard ? G.playerShips : G.enemyShips;
    int sCnt = isPlayerBoard ? G.playerShipCount : G.enemyShipCount;
    const uint8_t (*board)[MAX_GRID] = isPlayerBoard ? G.playerHits : G.enemyFog;

    for (int i = 0; i < sCnt; ++i) {
        bool sunk = G.isShipSunk(ships[i], board);
        if (isPlayerBoard || sunk || G.status != 0) {
            int sx = gx0 + ships[i].c0 * cell + 2, sy = gy0 + ships[i].r0 * cell + 2;
            int sw = (ships[i].horiz ? ships[i].len * cell : cell) - 4;
            int sh = (ships[i].horiz ? cell : ships[i].len * cell) - 4;
            u16 hc = sunk ? rgb8(95, 58, 62) : (isPlayerBoard ? rgb8(105, 175, 215) : rgb8(205, 78, 86));
            fillRect(fbTop, sx, sy, sw, sh, hc);
            drawRect(fbTop, sx, sy, sw, sh, sunk ? rgb8(210, 90, 70) : rgb8(185, 232, 255));
        }
    }

    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            uint8_t st = board[r][c];
            int cx = gx0 + c * cell + cell / 2;
            int cy = gy0 + r * cell + cell / 2;
            if (st == 1) {
                drawCircleA(fbTop, cx, cy, cell / 4, rgb8(165, 225, 250), 26);
            } else if (st == 2) {
                fillCircleA(fbTop, cx, cy, cell / 3, rgb8(255, 108, 36), 31);
                fillCircleA(fbTop, cx, cy, cell / 5, rgb8(255, 230, 95), 31);
            } else if (st == 3) {
                drawRect(fbTop, gx0 + c * cell + 2, gy0 + r * cell + 2, cell - 4, cell - 4,
                         isPlayerBoard ? rgb8(255, 75, 95) : rgb8(46, 240, 175));
            }
        }
    }
}

static void renderTopScreen() {
    const TheaterDef& th = G.curTheater();
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, rgb8(6, 16, 28));
    drawMiniBoardTop(4, 14, 166, 166, !G.showPlayerOnBot);
    drawRect(fbTop, 4, 14, 166, 166, (!G.showPlayerOnBot && G.alertFlash > 0.1f) ? rgb8(255, 65, 85) : rgb8(42, 92, 132));

    fillRect(fbTop, 0, 0, SCR_W, 12, rgb8(10, 28, 48));
    drawText(fbTop, 6, 3, G.showPlayerOnBot ? "ENEMY WATERS (MAP)" : "YOUR FLEET (LIVE)", rgb8(120, 224, 255));
    char stBuf[24];
    std::snprintf(stBuf, sizeof(stBuf), "STG %d  %s", G.stage, WX_NAME[th.wx[((int)G.wxPhase) & 3]]);
    drawText(fbTop, 162, 3, stBuf, rgb8(255, 220, 110));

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
    static const u16 DIFF_COL15[4] = { rgb8(85, 240, 175), rgb8(120, 228, 255), rgb8(255, 198, 78), rgb8(255, 88, 108) };
    std::snprintf(line, sizeof(line), "DIFF:%s", DIFF_SHORT[(int)gDifficulty & 3]);
    drawText(fbTop, 178, 129, line, DIFF_COL15[(int)gDifficulty & 3]);
    drawText(fbTop, 178, 138, "L/R:ZOOM X:MAP", rgb8(150, 180, 205));
    drawText(fbTop, 178, 147, gAudioOn ? "Y:SFX ON" : "Y:SFX OFF", gAudioOn ? rgb8(90, 235, 170) : rgb8(220, 90, 90));
    drawText(fbTop, 178, 156, "START:PAUSE", rgb8(150, 180, 205));
    drawText(fbTop, 178, 165, gFatOk ? "AUTO-SAVE ON" : "SAVE:NO SD", gFatOk ? rgb8(80, 235, 175) : rgb8(190, 160, 95));

    fillRect(fbTop, 0, 181, SCR_W, 11, G.alertFlash > 0.1f ? rgb8(120, 24, 34) : rgb8(12, 30, 50));
    drawText(fbTop, 5, 184, G.ticker, rgb8(245, 248, 255));
}

// =========================================================================
// EXACT 3D RAY-PLANE INTERSECTION FOR TOUCH PICKING AT ANY ZOOM / TILT / PAN
// =========================================================================
static bool pickGridCell3D(int tx, int ty, int& outC, int& outR) {
    float fx = gCam.tgtX - gCam.eyeX;
    float fy = gCam.tgtY - gCam.eyeY;
    float fz = gCam.tgtZ - gCam.eyeZ;
    float flen = sqrtf(fx * fx + fy * fy + fz * fz);
    if (flen < 0.001f) return false;
    fx /= flen; fy /= flen; fz /= flen;

    float rx = -fz, ry = 0.0f, rz = fx;
    float rlen = sqrtf(rx * rx + rz * rz);
    if (rlen < 0.001f) { rx = 1.0f; rz = 0.0f; } else { rx /= rlen; rz /= rlen; }

    float ux = ry * fz - rz * fy;
    float uy = rz * fx - rx * fz;
    float uz = rx * fy - ry * fx;

    constexpr float TAN_HALF_FOV = 0.4244748f;
    constexpr float ASPECT = 256.0f / 192.0f;
    float ndcX = ((float)tx / 128.0f) - 1.0f;
    float ndcY = 1.0f - ((float)ty / 96.0f);

    float dx = fx + rx * (ndcX * ASPECT * TAN_HALF_FOV) + ux * (ndcY * TAN_HALF_FOV);
    float dy = fy + ry * (ndcX * ASPECT * TAN_HALF_FOV) + uy * (ndcY * TAN_HALF_FOV);
    float dz = fz + rz * (ndcX * ASPECT * TAN_HALF_FOV) + uz * (ndcY * TAN_HALF_FOV);
    if (dy >= -0.001f) return false;

    float t = -gCam.eyeY / dy;
    if (t <= 0.0f) return false;
    float wx = gCam.eyeX + t * dx;
    float wz = gCam.eyeZ + t * dz;

    if (wx < -BOARD_HALF || wx >= BOARD_HALF || wz < -BOARD_HALF || wz >= BOARD_HALF) return false;
    float cs = G.cellWorld();
    int c = (int)((wx + BOARD_HALF) / cs);
    int r = (int)((wz + BOARD_HALF) / cs);
    if (c < 0 || c >= G.gridN || r < 0 || r >= G.gridN) return false;
    outC = c; outR = r;
    return true;
}

static bool handleHudTouch(int tx, int ty) {
    if (ty >= 168) {
        if (tx < 3) return true;
        int idx = (tx - 3) / 36;
        if (idx < 0 || idx > 6) return true;
        if (idx == 6) {
            G.showPlayerOnBot = !G.showPlayerOnBot;
            G.repelAllUnderwaterFromSunkenShips();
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
        return true;
    }

    if (tx >= 224 && ty <= 72 && gCam.mode == CAM_TACTICAL) {
        if (ty >= 2 && ty <= 25) {
            gCam.adjustZoom(0.45f);
            playSynth(fbCrate, sizeof(fbCrate), 14000, 55);
            char zb[48];
            int z10 = (int)(gCam.targetZoom * 10.0f + 0.5f);
            std::snprintf(zb, sizeof(zb), "HD ZOOM IN: %d.%dX (DRAG TO PAN!)", z10 / 10, z10 % 10);
            G.setTicker(zb);
            return true;
        }
        if (ty >= 26 && ty <= 48) {
            gCam.adjustZoom(-0.45f);
            playSynth(fbCrate, sizeof(fbCrate), 11000, 55);
            char zb[48];
            int z10 = (int)(gCam.targetZoom * 10.0f + 0.5f);
            std::snprintf(zb, sizeof(zb), "ZOOM OUT: %d.%dX", z10 / 10, z10 % 10);
            G.setTicker(zb);
            return true;
        }
        if (ty >= 49 && ty <= 70) {
            gCam.mode25D = !gCam.mode25D;
            playSynth(fbCrate, sizeof(fbCrate), 12500, 55);
            G.setTicker(gCam.mode25D ? "CAMERA: 2.5D DEPTH VIEW" : "CAMERA: TOP-DOWN VIEW");
            return true;
        }
    }
    if (tx >= 58 && tx <= 96 && ty >= 1 && ty <= 18 && gCam.mode == CAM_TACTICAL && G.status == 0) {
        M.state = APP_PAUSE;
        M.pauseSel = 0;
        playSynth(fbCrate, sizeof(fbCrate), 13200, 62);
        return true;
    }
    return false;
}

// =========================================================================
// DUAL-SCREEN MAIN MENU, 3-SLOT SAVE MANAGER, BIOME SELECT & PAUSE MENU
// =========================================================================
static void applyUserPrefsToCam() {
    gCam.mode25D = gPref25D;
    gCam.followEnabled = gPrefFollowCam;
}

static void runLoadingScreen(u16* vramTop, int targetStage, int targetTheater, bool isSkirmish);

static void launchBattleFromMenu(int slotIdx, int stageNum, int forcedTheater, bool isNewSlot, bool asSkirmish = false, Difficulty newDiff = DIFF_NORMAL) {
    if (slotIdx >= 0 && slotIdx < SAVE_SLOTS) gActiveSlot = slotIdx;
    if (!isStageBiomeSelectUnlocked()) {
        asSkirmish = false;
        forcedTheater = -1;
    }
    if (isNewSlot) {
        clearSlotData(gActiveSlot);
        gSlots[gActiveSlot].used = true;
        gSlots[gActiveSlot].stage = stageNum;
        gSlots[gActiveSlot].maxStage = stageNum;
        gSlots[gActiveSlot].bestScore = 0;
        gSlots[gActiveSlot].totalWins = 0;
        gSlots[gActiveSlot].totalSunk = 0;
        gSlots[gActiveSlot].difficulty = (uint8_t)newDiff;
    } else if (!gSlots[gActiveSlot].used) {
        gSlots[gActiveSlot].used = true;
        gSlots[gActiveSlot].stage = stageNum;
        gSlots[gActiveSlot].maxStage = stageNum;
        gSlots[gActiveSlot].difficulty = (uint8_t)newDiff;
    }
    syncActiveSlotGlobals();
    applyUserPrefsToCam();
    M.state = APP_PLAYING;
    M.fromPause = false;
    M.confirmDelSlot = -1;
    gInMenuMode = false;
    stopMenuBgm();
    gSkirmishRun = asSkirmish;
    if (gVramTopPtr) {
        runLoadingScreen(gVramTopPtr, stageNum, forcedTheater, asSkirmish);
    }
    G.initStage(stageNum, !asSkirmish, forcedTheater);
    if (asSkirmish) {
        playRadioCat(RC_START, 2, 118);
    }
    if (forcedTheater >= 0 && forcedTheater < MAX_THEATERS) {
        char buf[56];
        std::snprintf(buf, sizeof(buf), "%s: %s (S%d)!", asSkirmish ? "SKIRMISH" : "DEPLOYED", THEATERS[forcedTheater].name, stageNum);
        G.setTicker(buf);
    } else if (asSkirmish) {
        char buf[56];
        std::snprintf(buf, sizeof(buf), "FREE SKIRMISH: STAGE %d DEPLOYED!", stageNum);
        G.setTicker(buf);
    } else if (!isNewSlot && stageNum > 1) {
        char buf[56];
        std::snprintf(buf, sizeof(buf), "SLOT %d LOADED: STAGE %d | BEST %d", gActiveSlot + 1, stageNum, gBestScore);
        G.setTicker(buf);
    }
}

static void enterMainMenu(bool reloadPreview = false) {
    M.state = APP_MENU;
    M.page = MP_MAIN;
    M.fromPause = false;
    gInMenuMode = true;
    M.sel = 0;
    M.confirmDelSlot = -1;
    gSkirmishRun = false;
    M.pickStage = gSavedStage;
    M.pickTheater = -1;
    if (!isStageBiomeSelectUnlocked()) {
        M.freeSkirmish = false;
    }
    applyUserPrefsToCam();
    if (reloadPreview) {
        int pvTh = gSlots[gActiveSlot].used ? gSlots[gActiveSlot].lastTheater : -1;
        G.initStage(gSavedStage, false, pvTh);
    }
    gCam.targetZoom = 1.15f;
    gCam.zoom = 1.15f;
    gCam.mode = CAM_TACTICAL;
    updateAudioAmbience(SFX_NONE);
}

static void renderMenuOverlay3D() {
    hudRect(0.0f, 0.0f, 256.0f, 18.0f, 6, 16, 28, 29, 20, 2.60f);
    hudRect(0.0f, 18.0f, 256.0f, 1.0f, 52, 138, 192, 31, 21, 2.62f);
    hudRect(0.0f, 174.0f, 256.0f, 18.0f, 6, 16, 28, 29, 20, 2.60f);
    hudRect(0.0f, 173.0f, 256.0f, 1.0f, 44, 108, 152, 31, 21, 2.62f);

    if (M.page == MP_MAIN) {
        hudText(6.0f, 6.0f, "NAVAL COMMAND MENU", 125, 232, 255, 1.0f, 2.95f);
        char sTag[24];
        std::snprintf(sTag, sizeof(sTag), "SLOT %d  %s", gActiveSlot + 1, gFatOk ? "SD" : "RAM");
        hudText(192.0f, 6.0f, sTag, gFatOk ? 85 : 240, gFatOk ? 242 : 205, gFatOk ? 180 : 100, 1.0f, 2.95f);

        bool hasSave = (countUsedSlots() > 0);
        char b0Right[24], b1Right[16], b3Right[20];
        if (hasSave) {
            std::snprintf(b0Right, sizeof(b0Right), "S%d SL%d", gSlots[gActiveSlot].stage, gActiveSlot + 1);
        } else {
            std::snprintf(b0Right, sizeof(b0Right), "STAGE 1");
        }
        std::snprintf(b1Right, sizeof(b1Right), "%d/3 USED", countUsedSlots());
        std::snprintf(b3Right, sizeof(b3Right), "%s %s", gPref25D ? "2.5D" : "TOP", gAudioOn ? "SFX" : "MUTE");

        const char* titles[5] = {
            hasSave ? "CONTINUE CAMPAIGN" : "START NEW CAMPAIGN",
            "LOAD / SAVE SLOTS",
            "STAGE + BIOME SELECT",
            "OPTIONS + CAMERA",
            "CONTROLS + ARSENAL"
        };
        const char* badges[5] = { b0Right, b1Right, "65 MAPS", b3Right, "GUIDE" };
        const u8 ar[5] = {  72,  90, 255, 195, 140 };
        const u8 ag[5] = { 242, 212, 206, 155, 220 };
        const u8 ab[5] = { 175, 255,  88, 255, 255 };

        MainMenuAction acts[5];
        int visCnt = buildVisibleMainMenu(acts);
        if (M.sel >= visCnt) M.sel = visCnt - 1;
        float startY = (visCnt == 4) ? 33.0f : 25.0f;
        float stepY  = (visCnt == 4) ? 34.0f : 29.0f;

        for (int i = 0; i < visCnt; ++i) {
            int a = (int)acts[i];
            float by = startY + i * stepY;
            bool sel = (M.sel == i);
            hudRect(18.0f, by, 220.0f, 24.0f,
                    sel ? 18 : 8, sel ? 56 : 22, sel ? 86 : 38,
                    sel ? 29 : 24, 21 + (i & 1), 2.70f);
            hudBorder(18.0f, by, 220.0f, 24.0f,
                      sel ? ar[a] : 44, sel ? ag[a] : 98, sel ? ab[a] : 138, 2.75f);
            hudRect(19.0f, by + 2.0f, 3.0f, 20.0f, ar[a], ag[a], ab[a], 31, 22, 2.78f);
            if (sel) hudText(26.0f, by + 9.0f, ">", ar[a], ag[a], ab[a], 1.0f, 2.95f);
            hudText(34.0f, by + 9.0f, titles[a], sel ? 255 : 218, sel ? 255 : 235, sel ? 255 : 248, 1.0f, 2.95f);

            int bLen = (int)std::strlen(badges[a]);
            hudText(232.0f - (float)(bLen * 4), by + 9.0f, badges[a], ar[a], ag[a], ab[a], 1.0f, 2.95f);
        }
        hudText(18.0f, 180.0f, "TAP OPTION OR D-PAD + A TO SELECT", 175, 220, 245, 1.0f, 2.95f);
        return;
    }

    hudRect(206.0f, 2.0f, 46.0f, 14.0f, 18, 42, 64, 31, 21, 2.72f);
    hudBorder(206.0f, 2.0f, 46.0f, 14.0f, 110, 210, 255, 2.76f);
    hudText(212.0f, 6.0f, "< BACK", 230, 248, 255, 1.0f, 2.95f);

    if (M.page == MP_SLOTS) {
        hudText(6.0f, 6.0f, "LOAD / SAVE SLOTS", 125, 232, 255, 1.0f, 2.95f);
        for (int i = 0; i < SAVE_SLOTS; ++i) {
            float cy = 24.0f + i * 48.0f;
            bool sel = (M.sel == i);
            const SaveSlot& s = gSlots[i];
            hudRect(8.0f, cy, 192.0f, 42.0f,
                    sel ? 16 : 8, sel ? 48 : 22, sel ? 74 : 38,
                    sel ? 29 : 25, 21 + (i & 1), 2.70f);
            hudBorder(8.0f, cy, 192.0f, 42.0f,
                      sel ? 90 : 44, sel ? 235 : 96, sel ? 255 : 138, 2.75f);
            hudRect(9.0f, cy + 2.0f, 3.0f, 38.0f,
                    s.used ? (i == gActiveSlot ? 75 : 80) : 95,
                    s.used ? (i == gActiveSlot ? 245 : 190) : 120,
                    s.used ? (i == gActiveSlot ? 175 : 255) : 145, 31, 22, 2.78f);

            char hdr[36], sub[40], thLine[36];
            if (s.used) {
                std::snprintf(hdr, sizeof(hdr), "SL%d%s S%d %s", i + 1, (i == gActiveSlot ? "*" : ""), s.stage, DIFF_SHORT[s.difficulty & 3]);
                std::snprintf(sub, sizeof(sub), "MAX:%d  BEST:%d  W:%d", s.maxStage, s.bestScore, s.totalWins);
                std::snprintf(thLine, sizeof(thLine), "%s", THEATERS[s.lastTheater % MAX_THEATERS].name);
                hudText(17.0f, cy + 5.0f,  hdr, 255, 232, 110, 1.0f, 2.95f);
                hudText(17.0f, cy + 16.0f, sub, 210, 238, 255, 1.0f, 2.95f);
                hudText(17.0f, cy + 27.0f, thLine, 120, 225, 245, 1.0f, 2.95f);
                hudRect(17.0f, cy + 36.0f, 174.0f, 3.0f, 16, 34, 52, 31, 22, 2.80f);
                float fillW = clampf((float)s.maxStage / 100.0f, 0.04f, 1.0f) * 174.0f;
                hudRect(17.0f, cy + 36.0f, fillW, 3.0f, 65, 235, 175, 31, 23, 2.84f);
            } else {
                std::snprintf(hdr, sizeof(hdr), "SLOT %d - EMPTY", i + 1);
                hudText(17.0f, cy + 8.0f,  hdr, 165, 195, 220, 1.0f, 2.95f);
                hudText(17.0f, cy + 23.0f, "TAP TO START NEW CAMPAIGN", 105, 210, 240, 1.0f, 2.95f);
            }

            bool confirming = (M.confirmDelSlot == i);
            hudRect(204.0f, cy, 44.0f, 42.0f,
                    s.used ? (confirming ? 120 : 48) : 14,
                    s.used ? (confirming ? 24 : 18)  : 54,
                    s.used ? (confirming ? 34 : 26)  : 44, 28, 22, 2.70f);
            hudBorder(204.0f, cy, 44.0f, 42.0f,
                      s.used ? (confirming ? 255 : 210) : 70,
                      s.used ? (confirming ? 90 : 85)   : 235,
                      s.used ? (confirming ? 100 : 95)  : 170, 2.75f);
            if (s.used) {
                hudText(confirming ? 210.0f : 218.0f, cy + 14.0f, confirming ? "SURE?" : "DEL", 255, confirming ? 230 : 120, confirming ? 95 : 130, 1.0f, 2.95f);
                if (confirming) hudText(214.0f, cy + 24.0f, "TAP!", 255, 150, 150, 1.0f, 2.95f);
            } else {
                hudText(218.0f, cy + 18.0f, "NEW", 95, 245, 185, 1.0f, 2.95f);
            }
        }
        hudText(10.0f, 180.0f,
                M.confirmDelSlot >= 0 ? "TAP SURE? AGAIN TO ERASE SLOT!" : "TAP SLOT TO LOAD/START - X:DEL - B:BACK",
                M.confirmDelSlot >= 0 ? 255 : 175, M.confirmDelSlot >= 0 ? 185 : 220, M.confirmDelSlot >= 0 ? 95 : 245, 1.0f, 2.95f);
        return;
    }

    if (M.page == MP_STAGE_SELECT) {
        hudText(6.0f, 6.0f, "STAGE + BIOME SELECT", 255, 218, 96, 1.0f, 2.95f);

        bool s0 = (M.sel == 0);
        hudRect(10.0f, 24.0f, 236.0f, 44.0f, s0 ? 16 : 8, s0 ? 44 : 22, s0 ? 68 : 38, 28, 21, 2.70f);
        hudBorder(10.0f, 24.0f, 236.0f, 44.0f, s0 ? 90 : 44, s0 ? 225 : 96, s0 ? 255 : 138, 2.75f);

        hudRect(15.0f, 29.0f, 28.0f, 17.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(15.0f, 29.0f, 28.0f, 17.0f, 80, 185, 240, 2.82f);
        hudText(20.0f, 35.0f, "-10", 220, 245, 255, 1.0f, 2.95f);

        hudRect(47.0f, 29.0f, 24.0f, 17.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(47.0f, 29.0f, 24.0f, 17.0f, 80, 185, 240, 2.82f);
        hudText(53.0f, 35.0f, "-1", 220, 245, 255, 1.0f, 2.95f);

        char stLbl[32];
        int maxLim = M.freeSkirmish ? 100 : gMaxStage;
        std::snprintf(stLbl, sizeof(stLbl), "STAGE %d / %d", M.pickStage, maxLim);
        hudText(86.0f, 35.0f, stLbl, 255, 232, 110, 1.0f, 2.95f);

        hudRect(185.0f, 29.0f, 24.0f, 17.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(185.0f, 29.0f, 24.0f, 17.0f, 80, 185, 240, 2.82f);
        hudText(191.0f, 35.0f, "+1", 220, 245, 255, 1.0f, 2.95f);

        hudRect(213.0f, 29.0f, 28.0f, 17.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(213.0f, 29.0f, 28.0f, 17.0f, 80, 185, 240, 2.82f);
        hudText(218.0f, 35.0f, "+10", 220, 245, 255, 1.0f, 2.95f);

        hudRect(15.0f, 50.0f, 226.0f, 14.0f, M.freeSkirmish ? 40 : 12, M.freeSkirmish ? 30 : 34, M.freeSkirmish ? 72 : 52, 31, 22, 2.78f);
        hudBorder(15.0f, 50.0f, 226.0f, 14.0f, M.freeSkirmish ? 195 : 70, M.freeSkirmish ? 140 : 210, M.freeSkirmish ? 255 : 185, 2.82f);
        hudText(26.0f, 54.0f,
                M.freeSkirmish ? "MODE: FREE SKIRMISH (ALL 100 STAGES!)" : "MODE: CAMPAIGN (UNLOCKED STAGES)",
                M.freeSkirmish ? 225 : 115, M.freeSkirmish ? 185 : 245, 255, 1.0f, 2.95f);

        bool s1 = (M.sel == 1);
        hudRect(10.0f, 74.0f, 236.0f, 52.0f, s1 ? 16 : 8, s1 ? 44 : 22, s1 ? 68 : 38, 28, 21, 2.70f);
        hudBorder(10.0f, 74.0f, 236.0f, 52.0f, s1 ? 90 : 44, s1 ? 225 : 96, s1 ? 255 : 138, 2.75f);

        hudRect(15.0f, 79.0f, 26.0f, 20.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(15.0f, 79.0f, 26.0f, 20.0f, 80, 185, 240, 2.82f);
        hudText(25.0f, 86.0f, "<", 230, 248, 255, 1.0f, 2.95f);

        hudRect(215.0f, 79.0f, 26.0f, 20.0f, 16, 42, 66, 31, 22, 2.78f);
        hudBorder(215.0f, 79.0f, 26.0f, 20.0f, 80, 185, 240, 2.82f);
        hudText(226.0f, 86.0f, ">", 230, 248, 255, 1.0f, 2.95f);

        if (M.pickTheater < 0) {
            hudText(60.0f, 82.0f, "THEATER: AUTO (STAGE)", 140, 232, 255, 1.0f, 2.95f);
            hudText(56.0f, 92.0f, "USES CAMPAIGN ROTATION", 170, 205, 230, 1.0f, 2.95f);
        } else {
            char thNum[32];
            std::snprintf(thNum, sizeof(thNum), "MAP %d/%d%s", M.pickTheater + 1, MAX_THEATERS, M.pickTheater >= 55 ? " (NEW!)" : "");
            hudText(54.0f, 81.0f, thNum, M.pickTheater >= 55 ? 95 : 155, M.pickTheater >= 55 ? 250 : 225, M.pickTheater >= 55 ? 185 : 255, 1.0f, 2.95f);
            hudText(54.0f, 91.0f, THEATERS[M.pickTheater].name, 255, 232, 110, 1.0f, 2.95f);
        }

        hudRect(15.0f, 105.0f, 54.0f, 16.0f, 14, 34, 54, 31, 22, 2.78f);
        hudBorder(15.0f, 105.0f, 54.0f, 16.0f, 80, 165, 215, 2.82f);
        hudText(28.0f, 110.0f, "AUTO", 205, 238, 255, 1.0f, 2.95f);

        hudRect(74.0f, 105.0f, 82.0f, 16.0f, 16, 56, 48, 31, 22, 2.78f);
        hudBorder(74.0f, 105.0f, 82.0f, 16.0f, 75, 245, 185, 2.82f);
        hudText(82.0f, 110.0f, "NEW BIOMES!", 105, 255, 200, 1.0f, 2.95f);

        hudRect(161.0f, 105.0f, 80.0f, 16.0f, 44, 34, 72, 31, 22, 2.78f);
        hudBorder(161.0f, 105.0f, 80.0f, 16.0f, 185, 145, 255, 2.82f);
        hudText(171.0f, 110.0f, "PREVIEW 3D", 220, 195, 255, 1.0f, 2.95f);

        bool s2 = (M.sel == 2);
        hudRect(24.0f, 134.0f, 208.0f, 30.0f, s2 ? 22 : 14, s2 ? 78 : 56, s2 ? 66 : 48, 30, 22, 2.74f);
        hudBorder(24.0f, 134.0f, 208.0f, 30.0f, 80, 250, 185, 2.78f);
        hudText(73.0f, 145.0f, "DEPLOY FLEET - LAUNCH!", 255, 240, 115, 1.25f, 2.95f);

        hudText(10.0f, 180.0f, "L/R:BIOME  LEFT/RIGHT:STAGE  A:DEPLOY", 175, 220, 245, 1.0f, 2.95f);
        return;
    }

    if (M.page == MP_OPTIONS) {
        hudText(6.0f, 6.0f, "OPTIONS + SETTINGS", 195, 165, 255, 1.0f, 2.95f);
        const char* optNames[5] = {
            "AUDIO + RADIO COMMS",
            "DEFAULT CAMERA VIEW",
            "MISSILE FOLLOW-CAM",
            "SAVE PROGRESS NOW",
            "REPLAY INTRO STORY"
        };
        const char* optVals[5] = {
            gAudioOn ? "ON" : "OFF",
            gPref25D ? "2.5D DEPTH" : "TOP-DOWN",
            gPrefFollowCam ? "ON (RARE)" : "OFF",
            (M.saveFlashFrames > 0) ? "SAVED!" : (gFatOk ? "SD READY" : "RAM ONLY"),
            "WATCH >"
        };
        const bool optHi[5] = { gAudioOn, gPref25D, gPrefFollowCam, gFatOk || (M.saveFlashFrames > 0), true };

        for (int i = 0; i < 5; ++i) {
            float by = 24.0f + i * 29.0f;
            bool sel = (M.sel == i);
            hudRect(14.0f, by, 228.0f, 24.0f, sel ? 18 : 8, sel ? 50 : 22, sel ? 78 : 38, sel ? 29 : 25, 21 + (i & 1), 2.70f);
            hudBorder(14.0f, by, 228.0f, 24.0f, sel ? 110 : 44, sel ? 225 : 96, sel ? 255 : 138, 2.75f);
            hudText(22.0f, by + 9.0f, optNames[i], 230, 242, 255, 1.0f, 2.95f);

            int vLen = (int)std::strlen(optVals[i]);
            hudText(234.0f - (float)(vLen * 4), by + 9.0f, optVals[i],
                    optHi[i] ? (i == 4 ? 255 : 85) : 240,
                    optHi[i] ? (i == 4 ? 210 : 245) : 115,
                    optHi[i] ? (i == 4 ? 95 : 185) : 120, 1.0f, 2.95f);
        }
        hudText(18.0f, 180.0f, "TAP SETTING OR PRESS A TO TOGGLE", 175, 220, 245, 1.0f, 2.95f);
        return;
    }

    if (M.page == MP_DIFFICULTY) {
        char hdrD[36];
        std::snprintf(hdrD, sizeof(hdrD), "SELECT DIFFICULTY (SL%d)", M.pendingNewSlot + 1);
        hudText(6.0f, 6.0f, hdrD, 255, 224, 102, 1.0f, 2.95f);

        const char* dTitles[4] = {
            "EASY    - CADET",
            "NORMAL  - CAPTAIN",
            "HARD    - ADMIRAL",
            "EXTREME - LEGEND"
        };
        const char* dSubs[4] = {
            "AI:LOW  +2 BONUS  MORE CRATES  0.75X",
            "AI:STD  +1 BONUS  BALANCED     1.00X",
            "AI:HIGH  SALVOS   SMART S40+   1.50X",
            "AI:ELITE NO BONUS SMART S20+   2.25X"
        };
        const u8 dr[4] = {  72,  95, 255, 255 };
        const u8 dg[4] = { 242, 222, 196,  86 };
        const u8 db[4] = { 175, 255,  72, 108 };

        for (int i = 0; i < 4; ++i) {
            float by = 24.0f + i * 29.0f;
            bool sel = ((int)M.pickDiff == i);
            hudRect(10.0f, by, 236.0f, 25.0f,
                    sel ? 18 : 8, sel ? 52 : 22, sel ? 78 : 38,
                    sel ? 29 : 24, 21 + (i & 1), 2.70f);
            hudBorder(10.0f, by, 236.0f, 25.0f,
                      sel ? dr[i] : 44, sel ? dg[i] : 96, sel ? db[i] : 138, 2.75f);
            hudRect(11.0f, by + 2.0f, 3.0f, 21.0f, dr[i], dg[i], db[i], 31, 22, 2.78f);
            if (sel) hudText(18.0f, by + 4.0f, ">", dr[i], dg[i], db[i], 1.0f, 2.95f);
            hudText(26.0f, by + 4.0f, dTitles[i], sel ? 255 : dr[i], sel ? 255 : dg[i], sel ? 255 : db[i], 1.0f, 2.95f);
            hudText(26.0f, by + 15.0f, dSubs[i], sel ? 225 : 168, sel ? 242 : 198, sel ? 255 : 220, 1.0f, 2.95f);
        }

        hudRect(24.0f, 143.0f, 208.0f, 25.0f, 18, 74, 62, 30, 22, 2.74f);
        hudBorder(24.0f, 143.0f, 208.0f, 25.0f, 80, 250, 185, 2.78f);
        hudText(56.0f, 152.0f, "START CAMPAIGN - LAUNCH!", 255, 240, 115, 1.15f, 2.95f);

        hudText(10.0f, 180.0f, "TAP LEVEL TO SELECT  A/LAUNCH: START", 175, 220, 245, 1.0f, 2.95f);
        return;
    }

    hudText(6.0f, 6.0f, "CONTROLS + ARSENAL GUIDE", 125, 232, 255, 1.0f, 2.95f);

    hudRect(10.0f, 24.0f, 236.0f, 68.0f, 8, 22, 38, 28, 21, 2.70f);
    hudBorder(10.0f, 24.0f, 236.0f, 68.0f, 55, 145, 200, 2.75f);
    hudText(16.0f, 29.0f, "CONTROLS:", 255, 225, 100, 1.0f, 2.95f);
    hudText(16.0f, 40.0f, "TOUCH / A : FIRE - DRAG: PAN ZOOMED", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 50.0f, "Z+/Z- L/R : 3D ZOOM / FOLLOW ANGLE", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 60.0f, "X : SWITCH BOARD - B : 2.5D/TOP SKIP", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 70.0f, "Y : AUDIO ON/OFF - SELECT : WEAPON", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 80.0f, "START / MENU : PAUSE + SAVE SLOTS", 130, 240, 195, 1.0f, 2.95f);

    hudRect(10.0f, 98.0f, 236.0f, 68.0f, 8, 22, 38, 28, 21, 2.70f);
    hudBorder(10.0f, 98.0f, 236.0f, 68.0f, 75, 215, 175, 2.75f);
    hudText(16.0f, 103.0f, "ARSENAL + MILESTONES:", 95, 245, 185, 1.0f, 2.95f);
    hudText(16.0f, 114.0f, "CAN:INF  SNR:STG 50  TRP:STG 54", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 124.0f, "SLV:STG 58  JET:STG 62  SAT:STG 66", 215, 240, 255, 1.0f, 2.95f);
    hudText(16.0f, 134.0f, "STG 30: SEA MINES   STG 55: CRATES", 255, 215, 115, 1.0f, 2.95f);
    hudText(16.0f, 144.0f, "TIP: HIT STREAKS EARN BONUS CHARGES!", 150, 225, 255, 1.0f, 2.95f);
    hudText(16.0f, 154.0f, "TIP: TAP SHIPS ON TURN 0 TO ROTATE!", 150, 225, 255, 1.0f, 2.95f);

    hudText(42.0f, 180.0f, "PRESS B OR TAP < BACK TO RETURN", 175, 220, 245, 1.0f, 2.95f);
}

static void renderPauseOverlay3D() {
    hudRect(0.0f, 0.0f, 256.0f, 192.0f, 2, 8, 16, 17, 25, 3.25f);
    hudRect(34.0f, 22.0f, 188.0f, 146.0f, 8, 22, 38, 30, 26, 3.30f);
    hudBorder(34.0f, 22.0f, 188.0f, 146.0f, 88, 215, 255, 3.34f);

    hudText(92.0f, 29.0f, "BATTLE PAUSED", 255, 232, 105, 1.4f, 3.45f);
    char sub[32];
    std::snprintf(sub, sizeof(sub), "SL%d  STG %d  %s", gActiveSlot + 1, G.stage, DIFF_SHORT[(int)gDifficulty & 3]);
    hudText(86.0f, 43.0f, sub, 135, 225, 255, 1.0f, 3.45f);

    const char* items[4] = {
        "RESUME BATTLE",
        "RESTART STAGE",
        "OPTIONS + CAMERA",
        "SAVE + MAIN MENU"
    };
    const u8 ir[4] = { 80, 255, 195, 255 };
    const u8 ig[4] = { 245, 210, 160, 120 };
    const u8 ib[4] = { 180, 95,  255, 130 };

    for (int i = 0; i < 4; ++i) {
        float by = 56.0f + i * 26.0f;
        bool sel = (M.pauseSel == i);
        hudRect(46.0f, by, 164.0f, 21.0f, sel ? 20 : 12, sel ? 60 : 30, sel ? 92 : 48, 31, 27, 3.38f);
        hudBorder(46.0f, by, 164.0f, 21.0f, sel ? ir[i] : 46, sel ? ig[i] : 98, sel ? ib[i] : 138, 3.41f);
        if (sel) hudText(52.0f, by + 8.0f, ">", ir[i], ig[i], ib[i], 1.0f, 3.46f);
        hudText(62.0f, by + 8.0f, items[i], sel ? 255 : 215, sel ? 255 : 235, sel ? 255 : 250, 1.0f, 3.46f);
    }
}

static void renderTopMenuScreen() {
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, rgb8(5, 14, 26));
    for (int gy = 44; gy < 176; gy += 16) fillRect(fbTop, 4, gy, SCR_W - 8, 1, rgb8(9, 24, 42));

    // Render Official HD Game Title Logo Banner (256x44) + subtle live metallic glint sweep!
    {
        int px = 0;
        const int totalPx = GAME_LOGO_W * GAME_LOGO_H;
        const int rleLen = (int)sizeof(GAME_LOGO_RLE);
        for (int i = 0; i + 1 < rleLen && px < totalPx; i += 2) {
            int cnt = GAME_LOGO_RLE[i];
            u16 col = GAME_LOGO_PAL[GAME_LOGO_RLE[i + 1]];
            while (cnt-- > 0 && px < totalPx) fbTop[px++] = col;
        }
        float sweepPhase = wrap01(M.menuTime * 0.24f);
        if (sweepPhase < 0.36f) {
            int sweepX = (int)((sweepPhase / 0.36f) * 320.0f) - 48;
            u16 glintCol = rgb8(245, 252, 255);
            for (int ly = 4; ly < 36; ++ly) {
                int sx = sweepX + (ly >> 1);
                for (int dx = 0; dx < 8; ++dx) {
                    int gx = sx + dx;
                    if (gx < 16 || gx >= 240) continue;
                    u16 cur = fbTop[ly * SCR_W + gx];
                    int lum = (cur & 31) + ((cur >> 5) & 31) + ((cur >> 10) & 31);
                    if (lum >= 54) {
                        int a = (dx >= 2 && dx <= 5) ? 16 : 9;
                        fbTop[ly * SCR_W + gx] = blend15(cur, glintCol, a);
                    }
                }
            }
        }
    }

    fillRect(fbTop, 6, 46, 152, 128, rgb8(8, 22, 38));
    drawRect(fbTop, 6, 46, 152, 128, rgb8(40, 96, 140));
    fillRect(fbTop, 7, 47, 150, 12, rgb8(14, 38, 62));

    char buf[44];
    if (M.page == MP_STAGE_SELECT) {
        drawText(fbTop, 11, 50, "MISSION BRIEFING", rgb8(255, 225, 105));
        int st = M.pickStage;
        int thIdx = (M.pickTheater >= 0) ? M.pickTheater : G.theaterOrder[(st - 1) % MAX_THEATERS];
        const TheaterDef& th = THEATERS[thIdx];
        int gn = G.gridForStage(st);
        int ships = (st <= 4) ? 4 : ((st <= 9) ? 5 : ((st <= 14) ? 6 : 7));

        std::snprintf(buf, sizeof(buf), "STAGE:%d  GRID:%dX%d", st, gn, gn);
        drawText(fbTop, 11, 64, buf, rgb8(230, 245, 255));
        std::snprintf(buf, sizeof(buf), "FLEET:%d SHIPS EACH", ships);
        drawText(fbTop, 11, 74, buf, rgb8(165, 220, 250));
        drawText(fbTop, 11, 86, "THEATER:", rgb8(120, 175, 210));
        drawText(fbTop, 11, 95, th.name, thIdx >= 55 ? rgb8(95, 250, 185) : rgb8(255, 230, 115));
        std::snprintf(buf, sizeof(buf), "BIOME:%s", REGION_NAME[(int)th.region]);
        drawText(fbTop, 11, 106, buf, rgb8(135, 230, 255));
        std::snprintf(buf, sizeof(buf), "WX:%s / %s", WX_NAME[th.wx[0]], WX_NAME[th.wx[1]]);
        drawText(fbTop, 11, 116, buf, rgb8(190, 220, 240));

        fillRect(fbTop, 11, 126, 142, 1, rgb8(32, 74, 108));
        drawText(fbTop, 11, 131, "UNLOCKED GEAR:", rgb8(120, 185, 215));
        std::snprintf(buf, sizeof(buf), "CAN %s%s%s%s%s",
                      st >= 50 ? "SNR " : "", st >= 54 ? "TRP " : "",
                      st >= 58 ? "SLV " : "", st >= 62 ? "JET " : "", st >= 66 ? "SAT" : "");
        drawText(fbTop, 11, 141, buf, rgb8(90, 245, 185));
        std::snprintf(buf, sizeof(buf), "MINES:%s  CRATES:%s", st >= 30 ? "ON" : "NO", st >= 55 ? "ON" : "NO");
        drawText(fbTop, 11, 152, buf, rgb8(255, 195, 105));
        std::snprintf(buf, sizeof(buf), "SMART ENEMY AI:%s", st >= 60 ? "ACTIVE" : "STD");
        drawText(fbTop, 11, 162, buf, st >= 60 ? rgb8(255, 110, 120) : rgb8(165, 200, 220));
    } else if (M.page == MP_OPTIONS) {
        drawText(fbTop, 11, 50, "SYSTEM + PREFERENCES", rgb8(195, 165, 255));
        std::snprintf(buf, sizeof(buf), "AUDIO/RADIO : %s", gAudioOn ? "ENABLED" : "MUTED");
        drawText(fbTop, 11, 66, buf, gAudioOn ? rgb8(90, 245, 185) : rgb8(245, 115, 125));
        std::snprintf(buf, sizeof(buf), "CAMERA MODE : %s", gPref25D ? "2.5D DEPTH" : "TOP-DOWN");
        drawText(fbTop, 11, 78, buf, rgb8(140, 232, 255));
        std::snprintf(buf, sizeof(buf), "FOLLOW-CAM  : %s", gPrefFollowCam ? "ON (RARE)" : "DISABLED");
        drawText(fbTop, 11, 90, buf, gPrefFollowCam ? rgb8(255, 224, 100) : rgb8(170, 185, 200));
        fillRect(fbTop, 11, 103, 142, 1, rgb8(32, 74, 108));
        std::snprintf(buf, sizeof(buf), "3D MODELS   : %lu HD", (unsigned long)gGfxCount);
        drawText(fbTop, 11, 110, buf, rgb8(180, 230, 255));
        std::snprintf(buf, sizeof(buf), "AUDIO CLIPS : %lu PCM", (unsigned long)gSfxCount);
        drawText(fbTop, 11, 122, buf, rgb8(180, 230, 255));
        std::snprintf(buf, sizeof(buf), "BIOMES/MAPS : 22 / %d", MAX_THEATERS);
        drawText(fbTop, 11, 134, buf, rgb8(95, 245, 185));
        std::snprintf(buf, sizeof(buf), "STORAGE     : %s", gFatOk ? "SD AUTO-SAVE" : "RAM SESSION");
        drawText(fbTop, 11, 148, buf, gFatOk ? rgb8(85, 245, 180) : rgb8(245, 200, 95));
        drawText(fbTop, 11, 161, "ALL SETTINGS AUTO-SAVED", rgb8(140, 185, 215));
    } else if (M.page == MP_DIFFICULTY) {
        int d = (int)M.pickDiff & 3;
        static const u16 DC15[4] = { rgb8(85, 242, 175), rgb8(120, 228, 255), rgb8(255, 200, 78), rgb8(255, 92, 112) };
        std::snprintf(buf, sizeof(buf), "%s (%s)", DIFF_NAME[d], DIFF_RANK[d]);
        drawText(fbTop, 11, 50, buf, DC15[d]);

        static const char* AI_ACC[4]  = { "38%-62% RELAX", "72%-98% SMART", "90%-99% SHARP", "99% RUTHLESS" };
        static const char* BARR[4]    = { "RARE (STG 15+)", "STD (STG 3+)",  "HEAVY (STG 2+)", "MAX (STG 1+)" };
        static const char* BONUS[4]   = { "+2 ON HIT",      "+1 ON HIT",     "+1 ON HIT",      "NONE (1/TURN)" };
        static const char* AI_WP[4]   = { "STAGE 70+",      "STAGE 60+",     "STAGE 40+",      "STAGE 20+" };
        static const char* MINES[4]   = { "LIGHT +2 CRATE", "STANDARD",      "DENSE (STG 20)", "MINEFIELD S15" };
        static const char* MULT[4]    = { "0.75X SCORE",    "1.00X SCORE",   "1.50X SCORE",    "2.25X SCORE" };

        std::snprintf(buf, sizeof(buf), "ENEMY AI : %s", AI_ACC[d]);
        drawText(fbTop, 11, 66, buf, rgb8(230, 245, 255));
        std::snprintf(buf, sizeof(buf), "SALVOS   : %s", BARR[d]);
        drawText(fbTop, 11, 79, buf, rgb8(205, 232, 250));
        std::snprintf(buf, sizeof(buf), "BONUS    : %s", BONUS[d]);
        drawText(fbTop, 11, 92, buf, (d == 3) ? rgb8(255, 115, 125) : rgb8(95, 245, 185));
        std::snprintf(buf, sizeof(buf), "AI TECH  : %s", AI_WP[d]);
        drawText(fbTop, 11, 105, buf, rgb8(255, 208, 112));
        std::snprintf(buf, sizeof(buf), "HAZARDS  : %s", MINES[d]);
        drawText(fbTop, 11, 118, buf, rgb8(190, 222, 242));
        fillRect(fbTop, 11, 130, 142, 1, rgb8(32, 74, 108));
        std::snprintf(buf, sizeof(buf), "REWARD   : %s", MULT[d]);
        drawText(fbTop, 11, 137, buf, DC15[d]);
        std::snprintf(buf, sizeof(buf), "SAVE SLOT: SLOT %d", M.pendingNewSlot + 1);
        drawText(fbTop, 11, 150, buf, rgb8(155, 215, 245));
        drawText(fbTop, 11, 162, "LOCKED TO THIS CAMPAIGN!", rgb8(255, 222, 110));
    } else if (M.page == MP_GUIDE) {
        drawText(fbTop, 11, 50, "COMMANDER FIELD TIPS", rgb8(95, 245, 185));
        drawText(fbTop, 11, 65, "1. DIRECT HITS GRANT +1", rgb8(225, 242, 255));
        drawText(fbTop, 11, 74, "   BONUS SHOT (UP TO 2).", rgb8(165, 210, 235));
        drawText(fbTop, 11, 88, "2. HIT STREAKS REFILL", rgb8(225, 242, 255));
        drawText(fbTop, 11, 97, "   SPECIAL WEAPONS!", rgb8(255, 224, 105));
        drawText(fbTop, 11, 111, "3. SONAR REVEALS HIDDEN", rgb8(225, 242, 255));
        drawText(fbTop, 11, 120, "   SEA MINES + SHIPS.", rgb8(95, 245, 185));
        drawText(fbTop, 11, 134, "4. SHOOT SUPPLY CRATES", rgb8(225, 242, 255));
        drawText(fbTop, 11, 143, "   TO REPAIR OR RELOAD!", rgb8(135, 225, 255));
        drawText(fbTop, 11, 158, "5. L+R DURING FOLLOW-CAM", rgb8(255, 215, 110));
        drawText(fbTop, 11, 166, "   SWITCHES CAMERA ANGLE.", rgb8(170, 210, 235));
    } else {
        int showSlot = (M.page == MP_SLOTS) ? (M.sel % SAVE_SLOTS) : gActiveSlot;
        const SaveSlot& s = gSlots[showSlot];
        std::snprintf(buf, sizeof(buf), "SLOT %d DOSSIER%s", showSlot + 1, (showSlot == gActiveSlot ? " (ACT)" : ""));
        drawText(fbTop, 11, 50, buf, rgb8(120, 232, 255));

        if (s.used) {
            static const u16 DC15[4] = { rgb8(85, 242, 175), rgb8(120, 228, 255), rgb8(255, 200, 78), rgb8(255, 92, 112) };
            int sd = s.difficulty & 3;
            std::snprintf(buf, sizeof(buf), "DIFFICULTY : %s", DIFF_NAME[sd]);
            drawText(fbTop, 11, 64, buf, DC15[sd]);
            std::snprintf(buf, sizeof(buf), "STAGE      : %d / 100 (M%d)", s.stage, s.maxStage);
            drawText(fbTop, 11, 75, buf, rgb8(255, 230, 105));
            std::snprintf(buf, sizeof(buf), "BEST SCORE : %d", s.bestScore);
            drawText(fbTop, 11, 86, buf, rgb8(140, 232, 255));
            std::snprintf(buf, sizeof(buf), "VICTORIES  : %d", s.totalWins);
            drawText(fbTop, 11, 97, buf, rgb8(215, 240, 255));
            std::snprintf(buf, sizeof(buf), "SHIPS SUNK : %d", s.totalSunk);
            drawText(fbTop, 11, 108, buf, rgb8(255, 140, 110));
            drawText(fbTop, 11, 122, "LAST THEATER:", rgb8(125, 178, 210));
            drawText(fbTop, 11, 132, THEATERS[s.lastTheater % MAX_THEATERS].name, rgb8(255, 224, 110));

            drawText(fbTop, 11, 152, "CAMPAIGN PROGRESS:", rgb8(140, 190, 220));
            fillRect(fbTop, 11, 161, 140, 7, rgb8(14, 34, 54));
            drawRect(fbTop, 11, 161, 140, 7, rgb8(50, 125, 170));
            int pw = (s.maxStage * 138) / 100;
            if (pw < 3) pw = 3;
            fillRect(fbTop, 12, 162, pw, 5, rgb8(70, 240, 178));
        } else {
            drawText(fbTop, 11, 74,  "EMPTY CAMPAIGN SLOT", rgb8(180, 208, 230));
            drawText(fbTop, 11, 90,  "READY FOR DEPLOYMENT!", rgb8(95, 245, 185));
            drawText(fbTop, 11, 108, "START A NEW CAMPAIGN", rgb8(165, 205, 235));
            drawText(fbTop, 11, 118, "FROM STAGE 1 ACROSS 65", rgb8(165, 205, 235));
            drawText(fbTop, 11, 128, "UNIQUE 3D SEA THEATERS.", rgb8(165, 205, 235));
            drawText(fbTop, 11, 148, "PROGRESS AUTO-SAVES TO", rgb8(255, 220, 110));
            drawText(fbTop, 11, 158, "THIS SLOT AUTOMATICALLY.", rgb8(255, 220, 110));
        }
    }

    fillRect(fbTop, 164, 46, 86, 128, rgb8(8, 22, 38));
    drawRect(fbTop, 164, 46, 86, 128, rgb8(40, 96, 140));
    int rcx = 207, rcy = 84, rr = 27;
    fillCircleA(fbTop, rcx, rcy, rr, rgb8(5, 34, 30), 31);
    drawCircleA(fbTop, rcx, rcy, rr, rgb8(52, 235, 172), 26);
    drawCircleA(fbTop, rcx, rcy, 18, rgb8(28, 125, 98), 20);
    drawCircleA(fbTop, rcx, rcy, 9,  rgb8(24, 96, 78), 18);
    drawLine(fbTop, rcx - rr, rcy, rcx + rr, rcy, rgb8(18, 78, 64), 16);
    drawLine(fbTop, rcx, rcy - rr, rcx, rcy + rr, rgb8(18, 78, 64), 16);
    float rad = G.radarDeg * 0.017453f;
    drawLine(fbTop, rcx, rcy, rcx + (int)(fastCos(rad) * rr), rcy + (int)(fastSin(rad) * rr), rgb8(95, 255, 200));
    fillCircleA(fbTop, rcx + 11, rcy - 9, 2, rgb8(255, 110, 110), 26);
    fillCircleA(fbTop, rcx - 12, rcy + 7, 2, rgb8(95, 255, 195), 26);

    fillRect(fbTop, 168, 117, 78, 1, rgb8(36, 80, 116));
    std::snprintf(buf, sizeof(buf), "SLOTS : %d/3", countUsedSlots());
    drawText(fbTop, 170, 123, buf, rgb8(140, 232, 255));
    std::snprintf(buf, sizeof(buf), "BIOMES: 22");
    drawText(fbTop, 170, 134, buf, rgb8(95, 245, 185));
    std::snprintf(buf, sizeof(buf), "SAVE  : %s", gFatOk ? "SD OK" : "RAM");
    drawText(fbTop, 170, 145, buf, gFatOk ? rgb8(85, 242, 180) : rgb8(245, 200, 95));
    drawText(fbTop, 174, 159, "A.R. GAMES", rgb8(115, 225, 240));

    fillRect(fbTop, 0, 179, SCR_W, 13, rgb8(10, 28, 48));
    fillRect(fbTop, 0, 179, SCR_W, 1, rgb8(48, 120, 170));
    const char* tip = "READY FOR ORDERS - SELECT AN OPERATION BELOW";
    if (M.page == MP_SLOTS) tip = "3 INDEPENDENT SAVE SLOTS WITH AUTO-SAVE TO SD";
    else if (M.page == MP_STAGE_SELECT) tip = "EXPLORE 65 THEATERS + 5 BRAND-NEW 3D BIOMES!";
    else if (M.page == MP_OPTIONS) tip = "CUSTOMIZE AUDIO, CAMERA ANGLE + FOLLOW-CAM";
    else if (M.page == MP_DIFFICULTY) tip = "CHOOSE DIFFICULTY: SCALES ENEMY AI, SALVOS & SCORE";
    else if (M.page == MP_GUIDE) tip = "MASTER ALL 6 WEAPONS ACROSS 100 NAVAL STAGES";
    drawText(fbTop, 6, 183, tip, rgb8(238, 246, 255));
}

static void handleMenuAction(int itemIdx) {
    if (M.page == MP_MAIN) {
        MainMenuAction acts[5];
        int visCnt = buildVisibleMainMenu(acts);
        if (itemIdx < 0 || itemIdx >= visCnt) return;
        MainMenuAction act = acts[itemIdx];
        playSynth(fbCrate, sizeof(fbCrate), 13400, 72);
        if (act == MMA_PLAY) {
            bool hasSave = (countUsedSlots() > 0);
            if (hasSave) {
                int st = gSlots[gActiveSlot].stage;
                launchBattleFromMenu(gActiveSlot, st, -1, false, false);
            } else {
                M.pendingNewSlot = 0;
                M.pickDiff = DIFF_NORMAL;
                M.page = MP_DIFFICULTY;
                M.sel = (int)DIFF_NORMAL;
            }
        } else if (act == MMA_SLOTS) {
            M.page = MP_SLOTS; M.sel = gActiveSlot; M.confirmDelSlot = -1;
        } else if (act == MMA_STAGE_BIOME) {
            if (!isStageBiomeSelectUnlocked()) return;
            M.page = MP_STAGE_SELECT; M.sel = 0;
            M.pickStage = gSavedStage;
            if (!M.freeSkirmish && M.pickStage > gMaxStage) M.pickStage = gMaxStage;
        } else if (act == MMA_OPTIONS) {
            M.page = MP_OPTIONS; M.sel = 0; M.fromPause = false;
        } else if (act == MMA_GUIDE) {
            M.page = MP_GUIDE; M.sel = 0;
        }
    } else if (M.page == MP_SLOTS) {
        int sIdx = itemIdx % SAVE_SLOTS;
        M.confirmDelSlot = -1;
        playSynth(fbCrate, sizeof(fbCrate), 13600, 78);
        if (gSlots[sIdx].used) {
            launchBattleFromMenu(sIdx, gSlots[sIdx].stage, -1, false, false);
        } else {
            M.pendingNewSlot = sIdx;
            M.pickDiff = DIFF_NORMAL;
            M.page = MP_DIFFICULTY;
            M.sel = (int)DIFF_NORMAL;
        }
    } else if (M.page == MP_DIFFICULTY) {
        playSynth(fbCrate, sizeof(fbCrate), 14000, 84);
        launchBattleFromMenu(M.pendingNewSlot, 1, -1, true, false, M.pickDiff);
    } else if (M.page == MP_STAGE_SELECT) {
        if (!isStageBiomeSelectUnlocked()) { M.page = MP_MAIN; M.sel = 0; return; }
        playSynth(fbCrate, sizeof(fbCrate), 13800, 80);
        if (itemIdx == 2) {
            launchBattleFromMenu(gActiveSlot, M.pickStage, M.pickTheater, !gSlots[gActiveSlot].used, M.freeSkirmish);
        } else if (itemIdx == 0) {
            M.freeSkirmish = !M.freeSkirmish;
            if (!M.freeSkirmish && M.pickStage > gMaxStage) M.pickStage = gMaxStage;
        } else if (itemIdx == 1) {
            int pvTh = (M.pickTheater >= 0) ? M.pickTheater : G.theaterOrder[(M.pickStage - 1) % MAX_THEATERS];
            G.initStage(M.pickStage, false, pvTh);
            gCam.targetZoom = 1.15f; gCam.zoom = 1.15f;
        }
    } else if (M.page == MP_OPTIONS) {
        playSynth(fbCrate, sizeof(fbCrate), 13000, 68);
        if (itemIdx == 0) {
            gAudioOn = !gAudioOn;
            updateAudioAmbience(SFX_NONE);
            writeAllSaveSlots(gAudioOn);
        } else if (itemIdx == 1) {
            gPref25D = !gPref25D;
            gCam.mode25D = gPref25D;
            writeAllSaveSlots(gAudioOn);
        } else if (itemIdx == 2) {
            gPrefFollowCam = !gPrefFollowCam;
            gCam.followEnabled = gPrefFollowCam;
            writeAllSaveSlots(gAudioOn);
        } else if (itemIdx == 3) {
            writeAllSaveSlots(gAudioOn);
            M.saveFlashFrames = 90;
        } else if (itemIdx == 4) {
            gWantReplayIntro = true;
        }
    }
}

static void stepMenuFrame(u32 kd, bool newTouch, int tx, int ty) {
    M.menuTime += 1.0f / 60.0f;
    if (M.saveFlashFrames > 0) M.saveFlashFrames--;

    if (!isStageBiomeSelectUnlocked()) {
        M.freeSkirmish = false;
        M.pickTheater = -1;
        if (M.page == MP_STAGE_SELECT) {
            M.page = MP_MAIN;
            M.sel = 0;
        }
    }

    gCam.panX = fastSin(M.menuTime * 0.24f) * 0.72f;
    gCam.panZ = fastCos(M.menuTime * 0.19f) * 0.52f;
    G.stepSim(1.0f / 60.0f);

    if (newTouch && M.page != MP_MAIN && tx >= 204 && ty <= 18) {
        playSynth(fbCrate, sizeof(fbCrate), 11200, 62);
        M.confirmDelSlot = -1;
        if (M.fromPause) { M.state = APP_PAUSE; M.fromPause = false; }
        else { M.page = MP_MAIN; M.sel = 0; }
        return;
    }

    if (kd & KEY_B) {
        if (M.page != MP_MAIN) {
            playSynth(fbCrate, sizeof(fbCrate), 11200, 62);
            M.confirmDelSlot = -1;
            if (M.fromPause) { M.state = APP_PAUSE; M.fromPause = false; }
            else { M.page = MP_MAIN; M.sel = 0; }
        }
        return;
    }

    if (M.page == MP_MAIN) {
        MainMenuAction acts[5];
        int visCnt = buildVisibleMainMenu(acts);
        if (M.sel >= visCnt) M.sel = visCnt - 1;
        if (kd & KEY_UP)   { M.sel = (M.sel + visCnt - 1) % visCnt; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & KEY_DOWN) { M.sel = (M.sel + 1) % visCnt; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & (KEY_A | KEY_START)) handleMenuAction(M.sel);
        if (newTouch && tx >= 18 && tx <= 238) {
            int startY = (visCnt == 4) ? 33 : 25;
            int stepY  = (visCnt == 4) ? 34 : 29;
            for (int i = 0; i < visCnt; ++i) {
                int by = startY + i * stepY;
                if (ty >= by && ty <= by + 24) {
                    M.sel = i;
                    handleMenuAction(i);
                    break;
                }
            }
        }
    } else if (M.page == MP_SLOTS) {
        if (kd & KEY_UP)   { M.sel = (M.sel + SAVE_SLOTS - 1) % SAVE_SLOTS; M.confirmDelSlot = -1; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & KEY_DOWN) { M.sel = (M.sel + 1) % SAVE_SLOTS; M.confirmDelSlot = -1; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & (KEY_A | KEY_START)) handleMenuAction(M.sel);
        if (kd & KEY_X) {
            if (gSlots[M.sel].used) {
                if (M.confirmDelSlot == M.sel) {
                    deleteSaveSlot(M.sel, gAudioOn);
                    M.confirmDelSlot = -1;
                    playSynth(fbHit, sizeof(fbHit), 12000, 80);
                } else {
                    M.confirmDelSlot = M.sel;
                    playSynth(fbCrate, sizeof(fbCrate), 10200, 62);
                }
            }
        }
        if (newTouch) {
            for (int i = 0; i < SAVE_SLOTS; ++i) {
                int cy = 24 + i * 48;
                if (ty >= cy && ty <= cy + 42) {
                    M.sel = i;
                    if (tx >= 202 && tx <= 250) {
                        if (gSlots[i].used) {
                            if (M.confirmDelSlot == i) {
                                deleteSaveSlot(i, gAudioOn);
                                M.confirmDelSlot = -1;
                                playSynth(fbHit, sizeof(fbHit), 12000, 80);
                            } else {
                                M.confirmDelSlot = i;
                                playSynth(fbCrate, sizeof(fbCrate), 10200, 62);
                            }
                        } else {
                            handleMenuAction(i);
                        }
                    } else if (tx >= 8 && tx <= 200) {
                        handleMenuAction(i);
                    }
                    break;
                }
            }
        }
    } else if (M.page == MP_STAGE_SELECT) {
        int maxLim = M.freeSkirmish ? 100 : gMaxStage;
        if (M.pickStage > maxLim) M.pickStage = maxLim;
        if (M.pickStage < 1) M.pickStage = 1;

        if (kd & KEY_UP)   { M.sel = (M.sel + 2) % 3; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & KEY_DOWN) { M.sel = (M.sel + 1) % 3; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & KEY_LEFT) {
            if (M.sel == 0) { M.pickStage = (M.pickStage > 1) ? (M.pickStage - 1) : maxLim; }
            else            { M.pickTheater = (M.pickTheater <= -1) ? (MAX_THEATERS - 1) : (M.pickTheater - 1); }
            playSynth(fbCrate, sizeof(fbCrate), 11800, 48);
        }
        if (kd & KEY_RIGHT) {
            if (M.sel == 0) { M.pickStage = (M.pickStage < maxLim) ? (M.pickStage + 1) : 1; }
            else            { M.pickTheater = (M.pickTheater >= MAX_THEATERS - 1) ? -1 : (M.pickTheater + 1); }
            playSynth(fbCrate, sizeof(fbCrate), 12600, 48);
        }
        if (kd & KEY_L) { M.pickTheater = (M.pickTheater <= -1) ? (MAX_THEATERS - 1) : (M.pickTheater - 1); playSynth(fbCrate, sizeof(fbCrate), 11800, 48); }
        if (kd & KEY_R) { M.pickTheater = (M.pickTheater >= MAX_THEATERS - 1) ? -1 : (M.pickTheater + 1); playSynth(fbCrate, sizeof(fbCrate), 12600, 48); }
        if (kd & KEY_START) handleMenuAction(2);
        else if (kd & KEY_A) handleMenuAction(M.sel);

        if (newTouch) {
            if (ty >= 27 && ty <= 48) {
                M.sel = 0;
                if (tx >= 14 && tx <= 44)       { M.pickStage = (M.pickStage > 10) ? (M.pickStage - 10) : 1; playSynth(fbCrate, sizeof(fbCrate), 11400, 52); }
                else if (tx >= 46 && tx <= 72)  { M.pickStage = (M.pickStage > 1) ? (M.pickStage - 1) : maxLim; playSynth(fbCrate, sizeof(fbCrate), 11800, 52); }
                else if (tx >= 184 && tx <= 210){ M.pickStage = (M.pickStage < maxLim) ? (M.pickStage + 1) : 1; playSynth(fbCrate, sizeof(fbCrate), 12600, 52); }
                else if (tx >= 212 && tx <= 242){ M.pickStage = (M.pickStage + 10 <= maxLim) ? (M.pickStage + 10) : maxLim; playSynth(fbCrate, sizeof(fbCrate), 13000, 52); }
            } else if (ty >= 49 && ty <= 66 && tx >= 14 && tx <= 242) {
                M.sel = 0;
                M.freeSkirmish = !M.freeSkirmish;
                if (!M.freeSkirmish && M.pickStage > gMaxStage) M.pickStage = gMaxStage;
                playSynth(fbCrate, sizeof(fbCrate), 13200, 58);
            } else if (ty >= 77 && ty <= 101) {
                M.sel = 1;
                if (tx >= 14 && tx <= 44)       { M.pickTheater = (M.pickTheater <= -1) ? (MAX_THEATERS - 1) : (M.pickTheater - 1); playSynth(fbCrate, sizeof(fbCrate), 11800, 52); }
                else if (tx >= 212 && tx <= 242){ M.pickTheater = (M.pickTheater >= MAX_THEATERS - 1) ? -1 : (M.pickTheater + 1); playSynth(fbCrate, sizeof(fbCrate), 12600, 52); }
            } else if (ty >= 104 && ty <= 124) {
                M.sel = 1;
                if (tx >= 14 && tx <= 70) {
                    M.pickTheater = -1;
                    playSynth(fbCrate, sizeof(fbCrate), 12000, 54);
                } else if (tx >= 72 && tx <= 158) {
                    if (M.pickTheater < 55 || M.pickTheater >= MAX_THEATERS - 1) M.pickTheater = 55;
                    else M.pickTheater++;
                    playSynth(fbCrate, sizeof(fbCrate), 14000, 58);
                } else if (tx >= 160 && tx <= 242) {
                    int pvTh = (M.pickTheater >= 0) ? M.pickTheater : G.theaterOrder[(M.pickStage - 1) % MAX_THEATERS];
                    G.initStage(M.pickStage, false, pvTh);
                    gCam.targetZoom = 1.15f; gCam.zoom = 1.15f;
                    playSynth(fbCrate, sizeof(fbCrate), 13600, 62);
                }
            } else if (ty >= 132 && ty <= 166 && tx >= 22 && tx <= 234) {
                M.sel = 2;
                handleMenuAction(2);
            }
        }
    } else if (M.page == MP_DIFFICULTY) {
        if (kd & (KEY_UP | KEY_LEFT)) {
            M.pickDiff = (Difficulty)(((int)M.pickDiff + 3) & 3);
            M.sel = (int)M.pickDiff;
            playSynth(fbCrate, sizeof(fbCrate), 12000, 50);
        }
        if (kd & (KEY_DOWN | KEY_RIGHT)) {
            M.pickDiff = (Difficulty)(((int)M.pickDiff + 1) & 3);
            M.sel = (int)M.pickDiff;
            playSynth(fbCrate, sizeof(fbCrate), 12800, 50);
        }
        if (kd & (KEY_A | KEY_START)) handleMenuAction((int)M.pickDiff);
        if (newTouch) {
            if (tx >= 24 && tx <= 232 && ty >= 142 && ty <= 170) {
                handleMenuAction((int)M.pickDiff);
            } else if (tx >= 10 && tx <= 246) {
                for (int i = 0; i < 4; ++i) {
                    int by = 24 + i * 29;
                    if (ty >= by && ty <= by + 25) {
                        if ((int)M.pickDiff == i) {
                            handleMenuAction(i);
                        } else {
                            M.pickDiff = (Difficulty)i;
                            M.sel = i;
                            playSynth(fbCrate, sizeof(fbCrate), 12600 + i * 400, 56);
                        }
                        break;
                    }
                }
            }
        }
    } else if (M.page == MP_OPTIONS) {
        if (kd & KEY_UP)   { M.sel = (M.sel + 4) % 5; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & KEY_DOWN) { M.sel = (M.sel + 1) % 5; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
        if (kd & (KEY_A | KEY_LEFT | KEY_RIGHT)) handleMenuAction(M.sel);
        if (newTouch && tx >= 14 && tx <= 242) {
            for (int i = 0; i < 5; ++i) {
                int by = 24 + i * 29;
                if (ty >= by && ty <= by + 24) {
                    M.sel = i;
                    handleMenuAction(i);
                    break;
                }
            }
        }
    }
}

static void executePauseAction(int idx) {
    playSynth(fbCrate, sizeof(fbCrate), 13200, 72);
    if (idx == 0) {
        M.state = APP_PLAYING;
    } else if (idx == 1) {
        M.state = APP_PLAYING;
        G.initStage(G.stage, false, G.theaterIdx);
    } else if (idx == 2) {
        M.state = APP_MENU;
        M.page = MP_OPTIONS;
        M.fromPause = true;
        M.sel = 0;
    } else if (idx == 3) {
        if (gSkirmishRun) writeAllSaveSlots(gAudioOn);
        else saveProgress(G.stage, gBestScore, gAudioOn, G.theaterIdx);
        enterMainMenu(false);
    }
}


// =========================================================================
// STUDIO BOOT SPLASH:
//   TOP SCREEN:    A.R. Games roaring ocean-lion logo
//   BOTTOM SCREEN: Stylized "All rights reserved. A.R. Games" + Ocean Waves audio
// =========================================================================
static void decodeSplashRle(const uint8_t* rle, int rleLen, uint8_t* dst, int dstCap) {
    int out = 0;
    for (int i = 0; i + 1 < rleLen && out < dstCap; i += 2) {
        int cnt = rle[i];
        uint8_t val = rle[i + 1];
        while (cnt-- > 0 && out < dstCap) dst[out++] = val;
    }
    while (out < dstCap) dst[out++] = 0;
}

static inline u16 scaleCol15(u16 c, int scale255) {
    if (scale255 <= 0) return (u16)BIT(15);
    if (scale255 >= 255) return c;
    int r = ((c & 31) * scale255) >> 8;
    int g = (((c >> 5) & 31) * scale255) >> 8;
    int b = (((c >> 10) & 31) * scale255) >> 8;
    return (u16)(BIT(15) | r | (g << 5) | (b << 10));
}

static void renderSplashTopLogo(u16* fb, int fade255) {
    fillRect(fb, 0, 0, SCR_W, SCR_H, col15(0, 0, 0));
    if (fade255 <= 0) return;

    u16 scaledPal[256];
    scaledPal[0] = (u16)BIT(15);
    for (int i = 1; i < 256; ++i) scaledPal[i] = scaleCol15(SPLASH_LOGO_PAL[i], fade255);

    int px = 0;
    const int totalPx = SPLASH_LOGO_W * SPLASH_LOGO_H;
    const int rleLen = (int)sizeof(SPLASH_LOGO_RLE);
    for (int i = 0; i + 1 < rleLen && px < totalPx; i += 2) {
        int cnt = SPLASH_LOGO_RLE[i];
        uint8_t val = SPLASH_LOGO_RLE[i + 1];
        if (val == 0) {
            px += cnt;
            continue;
        }
        u16 col = scaledPal[val];
        while (cnt-- > 0 && px < totalPx) {
            int lx = px % SPLASH_LOGO_W;
            int ly = px / SPLASH_LOGO_W;
            fb[(SPLASH_LOGO_OY + ly) * SCR_W + (SPLASH_LOGO_OX + lx)] = col;
            px++;
        }
    }
}

static int uploadSplashWarnTile(const uint8_t* rle, int rleLen, int w, int h, int szX, int szY) {
    int sz = w * h;
    decodeSplashRle(rle, rleLen, gTexStage, sz);
    std::memcpy(gPalStage, SPLASH_WARN_PAL, 256 * sizeof(u16));
    DC_FlushRange(gTexStage, (u32)sz);
    DC_FlushRange(gPalStage, 256 * sizeof(u16));
    int tid = -1;
    glGenTextures(1, &tid);
    if (tid >= 0) {
        glBindTexture(0, tid);
        glTexImage2D(0, 0, GL_RGB256, szX, szY, 0, TEXGEN_TEXCOORD, gTexStage);
        glColorTableEXT(0, 0, 256, 0, 0, gPalStage);
    }
    return tid;
}

static void drawSplashQuad2D(int tid, float px, float py, float pw, float ph, int tw, int th, u8 fade) {
    if (tid < 0) return;
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
    glBindTexture(0, tid);
    glColor3b(fade, fade, fade);
    v16 x0 = floattov16(px * (1.0f / 64.0f));
    v16 y0 = floattov16(py * (1.0f / 64.0f));
    v16 x1 = floattov16((px + pw) * (1.0f / 64.0f));
    v16 y1 = floattov16((py + ph) * (1.0f / 64.0f));
    v16 vz = floattov16(1.0f);
    t16 u1 = inttot16(tw);
    t16 v1 = inttot16(th);
    glBegin(GL_QUADS);
    glTexCoord2t16(0,  0);  glVertex3v16(x0, y0, vz);
    glTexCoord2t16(u1, 0);  glVertex3v16(x1, y0, vz);
    glTexCoord2t16(u1, v1); glVertex3v16(x1, y1, vz);
    glTexCoord2t16(0,  v1); glVertex3v16(x0, y1, vz);
    glEnd();
}

static void runBootSplash(u16* vramTop) {
    glResetTextures();
    int tileId[4];
    tileId[0] = uploadSplashWarnTile(SPLASH_WARN_TILE0_RLE, (int)sizeof(SPLASH_WARN_TILE0_RLE), 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
    tileId[1] = uploadSplashWarnTile(SPLASH_WARN_TILE1_RLE, (int)sizeof(SPLASH_WARN_TILE1_RLE), 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
    tileId[2] = uploadSplashWarnTile(SPLASH_WARN_TILE2_RLE, (int)sizeof(SPLASH_WARN_TILE2_RLE), 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);
    tileId[3] = uploadSplashWarnTile(SPLASH_WARN_TILE3_RLE, (int)sizeof(SPLASH_WARN_TILE3_RLE), 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);

    // Stream sea-waves background audio for the boot splash screen (freed cleanly before Main Menu!)
    int8_t* splashAudioBuf = nullptr;
    int splashAudioCh = -1;
    if (gAudioOn && gSfxFile) {
        SfxId sfxId = SFX_NONE;
        if ((uint32_t)SFX_SPLASH_SEA_WAVES < gSfxCount && gSfxTable[SFX_SPLASH_SEA_WAVES].flags && gSfxTable[SFX_SPLASH_SEA_WAVES].len >= 64) {
            sfxId = SFX_SPLASH_SEA_WAVES;
        } else if ((uint32_t)SFX_AMB_OCEAN_CALM < gSfxCount && gSfxTable[SFX_AMB_OCEAN_CALM].flags && gSfxTable[SFX_AMB_OCEAN_CALM].len >= 64) {
            sfxId = SFX_AMB_OCEAN_CALM;
        }
        if (sfxId != SFX_NONE) {
            const SfxPakEntry& e = gSfxTable[sfxId];
            uint32_t want = e.len & ~3u;
            if (want > 1048576u) want = 1048576u;
            while (want >= 65536u && !splashAudioBuf) {
                splashAudioBuf = (int8_t*)std::malloc(want);
                if (!splashAudioBuf) want = (want * 3u / 4u) & ~3u;
            }
            if (splashAudioBuf) {
                std::fseek(gSfxFile, (long)e.offset, SEEK_SET);
                uint32_t got = (uint32_t)std::fread(splashAudioBuf, 1, want, gSfxFile);
                got &= ~3u;
                if (got >= 64) {
                    DC_FlushRange(splashAudioBuf, got);
                    uint16_t rate = (e.rate > 0) ? e.rate : 11025;
                    splashAudioCh = soundPlaySample(splashAudioBuf, SoundFormat_8Bit, got, rate, 102, 64, true, 0);
                } else {
                    std::free(splashAudioBuf);
                    splashAudioBuf = nullptr;
                }
            }
        }
    }

    int frame = 0;
    int phase = 0; // 0 = fade-in, 1 = waiting for touch/button, 2 = fade-out
    int fadeOutFrame = 0;
    int lastTopFade = -1;

    while (1) {
        scanKeys();
        u32 kd = keysDown();

        int fade255 = 255;
        if (phase == 0) {
            fade255 = (frame * 255) / 34;
            if (fade255 >= 255) { fade255 = 255; phase = 1; }
        } else if (phase == 1) {
            fade255 = 255;
            if (frame >= 45 && (kd & (KEY_TOUCH | KEY_A | KEY_B | KEY_START | KEY_SELECT | KEY_X | KEY_Y))) {
                playSynth(fbCrate, sizeof(fbCrate), 13200, 82);
                phase = 2;
                fadeOutFrame = 0;
            }
        } else {
            fade255 = 255 - (fadeOutFrame * 255) / 24;
            if (fade255 <= 0) {
                renderSplashTopLogo(fbTop, 0);
                DC_FlushRange(fbTop, sizeof(fbTop));
                glClearColor(0, 0, 0, 31);
                glFlush(GL_TRANS_MANUALSORT);
                swiWaitForVBlank();
                dmaCopy(fbTop, vramTop, sizeof(fbTop));
                break;
            }
            fadeOutFrame++;
        }

        bool updateTop = (fade255 != lastTopFade);
        if (updateTop) {
            renderSplashTopLogo(fbTop, fade255);
            DC_FlushRange(fbTop, sizeof(fbTop));
            lastTopFade = fade255;
        }

        glClearColor(0, 0, 0, 31);
        glViewport(0, 0, 255, 191);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0.0f, 4.0f, 3.0f, 0.0f, -4.0f, 4.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        u8 fb = (u8)fade255;
        drawSplashQuad2D(tileId[0],   0.0f,   0.0f, 128.0f, 128.0f, 128, 128, fb);
        drawSplashQuad2D(tileId[1], 128.0f,   0.0f, 128.0f, 128.0f, 128, 128, fb);
        drawSplashQuad2D(tileId[2],   0.0f, 128.0f, 128.0f,  64.0f, 128,  64, fb);
        drawSplashQuad2D(tileId[3], 128.0f, 128.0f, 128.0f,  64.0f, 128,  64, fb);

        // Pulsing prompt strictly over "Touch the Touch Screen to continue." (preserves ornamental border!)
        if (phase == 1) {
            float pulse = 0.5f - 0.5f * fastCos((float)(frame - 34) * 0.075f);
            int maskA = (int)(pulse * 22.0f);
            if (maskA > 0) {
                hudRect(24.0f, 164.0f, 208.0f, 16.0f, 0, 0, 0, maskA, 25, 2.5f);
            }
        } else if (phase == 0) {
            hudRect(24.0f, 164.0f, 208.0f, 16.0f, 0, 0, 0, 31, 25, 2.5f);
        }

        glFlush(GL_TRANS_MANUALSORT);
        swiWaitForVBlank();
        if (updateTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
        frame++;
    }

    // Stop splash sea-waves cleanly and wait 3 VBlanks so ARM7 finishes DMA before freeing RAM
    if (splashAudioCh >= 0) {
        soundKill(splashAudioCh);
        splashAudioCh = -1;
        for (int v = 0; v < 3; ++v) swiWaitForVBlank();
    }
    if (splashAudioBuf) {
        std::free(splashAudioBuf);
        splashAudioBuf = nullptr;
    }
    glResetTextures();
}


// =========================================================================
// DARK WITCHER-3 STYLE MOTION-COMIC INTRO STORY SLIDESHOW (ENGLISH)
//   TOP SCREEN:    Dark parchment-ink chapter typography + drifting embers
//   BOTTOM SCREEN: Painted ink-wash scenes + 60 FPS partially moving cutouts
// =========================================================================
static void renderIntroTopPlate(u16* fb, int slideIdx, int fade255, int frame) {
    if (fade255 <= 0) {
        fillRect(fb, 0, 0, SCR_W, SCR_H, col15(0, 0, 0));
        return;
    }
    const IntroSlideDesc& sl = INTRO_SLIDES[slideIdx];
    u16 scaledPal[256];
    for (int i = 0; i < 256; ++i) scaledPal[i] = scaleCol15(sl.topPal[i], fade255);

    int px = 0;
    const int totalPx = SCR_W * SCR_H;
    for (int i = 0; i + 1 < sl.topRleLen && px < totalPx; i += 2) {
        int cnt = sl.topRle[i];
        uint8_t val = sl.topRle[i + 1];
        u16 col = scaledPal[val];
        while (cnt-- > 0 && px < totalPx) fb[px++] = col;
    }
    while (px < totalPx) fb[px++] = scaledPal[0];

    // Subtle floating Witcher-3 glowing amber/crimson embers drifting up the side margins
    if (fade255 > 40) {
        u16 emHi = scaleCol15(slideIdx == 1 ? rgb8(255, 118, 86) : rgb8(255, 198, 92), fade255);
        u16 emLo = scaleCol15(slideIdx == 1 ? rgb8(185, 52, 42)  : rgb8(195, 96, 36), fade255);
        for (int e = 0; e < 12; ++e) {
            int sideX = (e & 1) ? (234 + ((e * 7) % 16)) : (6 + ((e * 9) % 16));
            int ex = sideX + (int)(fastSin((float)frame * 0.045f + (float)e * 1.3f) * 3.0f);
            int ey = 186 - (((frame * (2 + (e & 1)) / 2) + e * 29) % 178);
            putPxA(fb, ex, ey, emHi, 24);
            putPxA(fb, ex, ey + 1, emLo, 14);
        }
    }
}

static int uploadIntroBgTile(const uint8_t* rle, int rleLen, const u16* pal, int w, int h, int szX, int szY) {
    int sz = w * h;
    decodeSplashRle(rle, rleLen, gTexStage, sz);
    std::memcpy(gPalStage, pal, 256 * sizeof(u16));
    DC_FlushRange(gTexStage, (u32)sz);
    DC_FlushRange(gPalStage, 256 * sizeof(u16));
    int tid = -1;
    glGenTextures(1, &tid);
    if (tid >= 0) {
        glBindTexture(0, tid);
        glTexImage2D(0, 0, GL_RGB256, szX, szY, 0, TEXGEN_TEXCOORD, gTexStage);
        glColorTableEXT(0, 0, 256, 0, 0, gPalStage);
    }
    return tid;
}

static int uploadIntroCutout(const IntroCutoutDesc& d) {
    int sz = d.w * d.h;
    decodeSplashRle(d.rle, d.rleLen, gTexStage, sz);
    std::memcpy(gPalStage, d.pal, 32 * sizeof(u16));
    DC_FlushRange(gTexStage, (u32)sz);
    DC_FlushRange(gPalStage, 32 * sizeof(u16));
    int tid = -1;
    glGenTextures(1, &tid);
    if (tid >= 0) {
        glBindTexture(0, tid);
        glTexImage2D(0, 0, GL_RGB32_A3, d.szX, d.szY, 0, TEXGEN_TEXCOORD, gTexStage);
        glColorTableEXT(0, 0, 32, 0, 0, gPalStage);
    }
    return tid;
}

static void drawIntroBgQuad(int tid, float px, float py, float pw, float ph, int tw, int th, u8 fade, float z) {
    if (tid < 0) return;
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
    glBindTexture(0, tid);
    glColor3b(fade, fade, fade);
    v16 x0 = floattov16(px * (1.0f / 64.0f));
    v16 y0 = floattov16(py * (1.0f / 64.0f));
    v16 x1 = floattov16((px + pw) * (1.0f / 64.0f));
    v16 y1 = floattov16((py + ph) * (1.0f / 64.0f));
    v16 vz = floattov16(z);
    t16 u1 = inttot16(tw);
    t16 v1 = inttot16(th);
    glBegin(GL_QUADS);
    glTexCoord2t16(0,  0);  glVertex3v16(x0, y0, vz);
    glTexCoord2t16(u1, 0);  glVertex3v16(x1, y0, vz);
    glTexCoord2t16(u1, v1); glVertex3v16(x1, y1, vz);
    glTexCoord2t16(0,  v1); glVertex3v16(x0, y1, vz);
    glEnd();
}

static void drawIntroCutout2D(int tid, int tw, int th,
                              float cx, float cy, float pw, float ph, float rotDeg,
                              u8 r, u8 g, u8 b, int alpha, int pid, float z, bool flipX = false) {
    if (tid < 0 || alpha <= 0) return;
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(pid));
    glBindTexture(0, tid);
    glColor3b(r, g, b);
    t16 u0 = 0, v0 = 0;
    t16 u1 = inttot16(tw), v1 = inttot16(th);
    if (flipX) { t16 tmp = u0; u0 = u1; u1 = tmp; }
    v16 hw = floattov16(pw * (0.5f / 64.0f));
    v16 hh = floattov16(ph * (0.5f / 64.0f));
    glPushMatrix();
    glTranslatef(cx * (1.0f / 64.0f), cy * (1.0f / 64.0f), z);
    if (rotDeg != 0.0f) glRotatef(rotDeg, 0.0f, 0.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2t16(u0, v0); glVertex3v16(-hw, -hh, 0);
    glTexCoord2t16(u1, v0); glVertex3v16( hw, -hh, 0);
    glTexCoord2t16(u1, v1); glVertex3v16( hw,  hh, 0);
    glTexCoord2t16(u0, v1); glVertex3v16(-hw,  hh, 0);
    glEnd();
    glPopMatrix(1);
}

static void runIntroStory(u16* vramTop) {
    // Stream dark atmospheric ocean/abyss ambience during the Witcher-3 storybook intro
    int8_t* introAmbBuf = nullptr;
    int introAmbCh = -1;
    if (gAudioOn && gSfxFile) {
        SfxId ambId = SFX_NONE;
        if ((uint32_t)SFX_AMB_ABYSS_DEEP < gSfxCount && gSfxTable[SFX_AMB_ABYSS_DEEP].flags && gSfxTable[SFX_AMB_ABYSS_DEEP].len >= 64) {
            ambId = SFX_AMB_ABYSS_DEEP;
        } else if ((uint32_t)SFX_AMB_STORM_RAIN < gSfxCount && gSfxTable[SFX_AMB_STORM_RAIN].flags && gSfxTable[SFX_AMB_STORM_RAIN].len >= 64) {
            ambId = SFX_AMB_STORM_RAIN;
        } else if ((uint32_t)SFX_AMB_NIGHT_SEA < gSfxCount && gSfxTable[SFX_AMB_NIGHT_SEA].flags && gSfxTable[SFX_AMB_NIGHT_SEA].len >= 64) {
            ambId = SFX_AMB_NIGHT_SEA;
        }
        if (ambId != SFX_NONE) {
            const SfxPakEntry& e = gSfxTable[ambId];
            uint32_t want = e.len & ~3u;
            if (want > 96000u) want = 96000u;
            introAmbBuf = (int8_t*)std::malloc(want);
            if (introAmbBuf) {
                std::fseek(gSfxFile, (long)e.offset, SEEK_SET);
                uint32_t got = (uint32_t)std::fread(introAmbBuf, 1, want, gSfxFile);
                got &= ~3u;
                if (got >= 64) {
                    DC_FlushRange(introAmbBuf, got);
                    uint16_t rate = (e.rate > 0) ? e.rate : 11025;
                    introAmbCh = soundPlaySample(introAmbBuf, SoundFormat_8Bit, got, rate, 68, 64, true, 0);
                } else {
                    std::free(introAmbBuf);
                    introAmbBuf = nullptr;
                }
            }
        }
    }

    static const SfxId SLIDE_SFX[INTRO_SLIDE_COUNT] = {
        SFX_ENV_SHIP_FOGHORN,
        SFX_ENV_UNDERWATER_SONAR_ECHO,
        SFX_ENV_DISTANT_ARTILLERY_RUMBLE
    };

    bool skippedAll = false;
    for (int slideIdx = 0; slideIdx < INTRO_SLIDE_COUNT && !skippedAll; ++slideIdx) {
        glResetTextures();
        int cutId[ICUT_COUNT];
        for (int c = 0; c < ICUT_COUNT; ++c) cutId[c] = uploadIntroCutout(INTRO_CUTOUTS[c]);

        const IntroSlideDesc& sl = INTRO_SLIDES[slideIdx];
        int bgTile[4];
        bgTile[0] = uploadIntroBgTile(sl.botRle[0], sl.botRleLen[0], sl.botPal, 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
        bgTile[1] = uploadIntroBgTile(sl.botRle[1], sl.botRleLen[1], sl.botPal, 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
        bgTile[2] = uploadIntroBgTile(sl.botRle[2], sl.botRleLen[2], sl.botPal, 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);
        bgTile[3] = uploadIntroBgTile(sl.botRle[3], sl.botRleLen[3], sl.botPal, 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);

        playSfxId(SLIDE_SFX[slideIdx], 84);

        int frame = 0;
        int phase = 0; // 0 = fade-in, 1 = active motion-comic, 2 = fade-out
        int fadeOutFrame = 0;
        const int autoHoldFrames = 470; // ~7.8s per slide (or instant tap/A to advance)

        while (1) {
            scanKeys();
            u32 kd = keysDown();

            int fade255 = 255;
            if (phase == 0) {
                fade255 = (frame * 255) / 28;
                if (fade255 >= 255) { fade255 = 255; phase = 1; }
                if (frame >= 10 && (kd & (KEY_B | KEY_START))) {
                    skippedAll = true;
                    phase = 2;
                    fadeOutFrame = 0;
                }
            } else if (phase == 1) {
                fade255 = 255;
                if (kd & (KEY_B | KEY_START)) {
                    skippedAll = true;
                    phase = 2;
                    fadeOutFrame = 0;
                } else if ((frame >= 40 && (kd & (KEY_TOUCH | KEY_A | KEY_RIGHT))) || frame >= autoHoldFrames) {
                    if (kd & (KEY_TOUCH | KEY_A | KEY_RIGHT)) playSynth(fbCrate, sizeof(fbCrate), 12400, 62);
                    phase = 2;
                    fadeOutFrame = 0;
                }
            } else {
                int fadeDur = skippedAll ? 14 : 22;
                fade255 = 255 - (fadeOutFrame * 255) / fadeDur;
                if (fade255 <= 0) {
                    renderIntroTopPlate(fbTop, slideIdx, 0, frame);
                    DC_FlushRange(fbTop, sizeof(fbTop));
                    glClearColor(0, 0, 0, 31);
                    glFlush(GL_TRANS_MANUALSORT);
                    swiWaitForVBlank();
                    dmaCopy(fbTop, vramTop, sizeof(fbTop));
                    break;
                }
                fadeOutFrame++;
            }

            bool doTop = (phase != 1) || ((frame & 1) == 0);
            if (doTop) {
                renderIntroTopPlate(fbTop, slideIdx, fade255, frame);
                DC_FlushRange(fbTop, sizeof(fbTop));
            }

            // Bottom Screen: Witcher-3 Dark Motion-Comic 2.5D Parallax Canvas @ 60 FPS!
            glClearColor(0, 0, 0, 31);
            glViewport(0, 0, 255, 191);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glOrtho(0.0f, 4.0f, 3.0f, 0.0f, -4.0f, 4.0f);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();

            float tSec = (float)frame * (1.0f / 60.0f);
            float tNorm = clampf(tSec / 7.8f, 0.0f, 1.0f);
            u8 fCol = (u8)fade255;
            auto scCol = [&](u8 v) -> u8 { return (u8)(((int)v * fade255) >> 8); };

            // Subtle Ken Burns push-in & pan on the painted dark ink-wash background
            float kbScale = 1.00f + tNorm * 0.085f;
            float kbPanX  = (slideIdx == 0) ? (tNorm * 8.0f - 4.0f) : ((slideIdx == 1) ? (-tNorm * 6.0f + 3.0f) : (-tNorm * 9.0f + 4.0f));
            float kbPanY  = (slideIdx == 2) ? (-tNorm * 4.0f + 2.0f) : (fastSin(tSec * 0.45f) * 1.5f);
            float bgW1 = 128.0f * kbScale;
            float bgH1 = 128.0f * kbScale;
            float bgH2 =  64.0f * kbScale;
            float bgX0 = 128.0f - bgW1 + kbPanX;
            float bgY0 =  96.0f - 96.0f * kbScale + kbPanY;

            drawIntroBgQuad(bgTile[0], bgX0,        bgY0,        bgW1, bgH1, 128, 128, fCol, 0.20f);
            drawIntroBgQuad(bgTile[1], bgX0 + bgW1, bgY0,        bgW1, bgH1, 128, 128, fCol, 0.20f);
            drawIntroBgQuad(bgTile[2], bgX0,        bgY0 + bgH1, bgW1, bgH2, 128,  64, fCol, 0.20f);
            drawIntroBgQuad(bgTile[3], bgX0 + bgW1, bgY0 + bgH1, bgW1, bgH2, 128,  64, fCol, 0.20f);

            // PARTIALLY MOVING PARALLAX OBJECTS (Witcher 3 Storybook Cutscene Style!)
            if (slideIdx == 0) {
                // 1. Drifting dark storm clouds across the blood-amber moon
                drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32, 210.0f - tSec * 7.2f, 44.0f, 118.0f, 52.0f, 0.0f,
                                  scCol(230), scCol(185), scCol(155), 21, 1, 0.55f);
                drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32,  58.0f + tSec * 5.4f, 62.0f, 112.0f, 48.0f, 0.0f,
                                  scCol(205), scCol(168), scCol(150), 19, 2, 0.60f, true);

                // 2. Dark seabird/raven silhouettes gliding slowly across the upper sky
                for (int r = 0; r < 3; ++r) {
                    float rx = 258.0f - tSec * (16.5f + r * 3.8f) + r * 36.0f;
                    float ry = 34.0f + r * 11.0f + fastSin(tSec * 2.4f + r * 1.9f) * 3.2f;
                    float flap = 0.72f + 0.28f * fastSin(tSec * 6.8f + r * 2.1f);
                    drawIntroCutout2D(cutId[ICUT_RAVEN], 32, 32, rx, ry, 20.0f - r * 3.0f, (18.0f - r * 2.5f) * flap,
                                      -6.0f + r * 3.0f, fCol, fCol, fCol, 28, 3 + r, 0.85f);
                }

                // 3. Phantom enemy armada silhouettes creeping slowly along the misty horizon
                drawIntroCutout2D(cutId[ICUT_ARMADA], 64, 32, 212.0f - tSec * 5.8f, 108.0f + fastSin(tSec * 1.6f) * 1.1f,
                                  74.0f, 34.0f, fastSin(tSec * 1.3f) * 1.0f, scCol(235), scCol(190), scCol(175), 27, 6, 1.15f, true);
                drawIntroCutout2D(cutId[ICUT_ARMADA], 64, 32, 162.0f - tSec * 4.2f, 106.0f + fastSin(tSec * 1.4f + 1.2f) * 0.9f,
                                  54.0f, 25.0f, 0.0f, scCol(190), scCol(150), scCol(145), 22, 7, 1.10f, true);

                // 4. Foreground dark dreadnought prow creeping steadily from left with slow swell pitch
                float shipX = 48.0f + tNorm * 54.0f;
                float shipY = 136.0f + fastSin(tSec * 1.7f) * 2.2f;
                float shipSc = 1.0f + tNorm * 0.14f;
                drawIntroCutout2D(cutId[ICUT_SHIP_PROW], 64, 32, shipX, shipY, 126.0f * shipSc, 60.0f * shipSc,
                                  fastSin(tSec * 1.35f) * 2.1f, fCol, fCol, fCol, 31, 8, 1.55f);

                // 5. Rolling dark foreground wave crests
                for (int w = 0; w < 3; ++w) {
                    float wx = -20.0f + wrap01(tSec * 0.06f + w * 0.34f) * 300.0f;
                    drawIntroCutout2D(cutId[ICUT_WAVE], 64, 32, wx, 168.0f + (w & 1) * 5.0f, 140.0f, 44.0f, 0.0f,
                                      scCol(235), scCol(200), scCol(175), 27, 9 + w, 1.95f, (w & 1) != 0);
                }

                // 6. Pale drifting amber ash motes
                for (int e = 0; e < 8; ++e) {
                    float ex = wrap01(0.12f * e + tSec * (0.045f + (e & 3) * 0.012f)) * 256.0f;
                    float ey = 176.0f - wrap01(0.17f * e + tSec * (0.07f + (e & 1) * 0.03f)) * 155.0f;
                    drawIntroCutout2D(cutId[ICUT_EMBER], 16, 16, ex, ey, 7.0f + (e & 3), 7.0f + (e & 3), 0.0f,
                                      scCol(255), scCol(186), scCol(102), 20, 13 + (e & 3), 2.30f);
                }
            } else if (slideIdx == 1) {
                // 1. Rotating & pulsing crimson tactical sonar/radar ring over the dark sea
                float rPulse = 1.0f + 0.08f * fastSin(tSec * 2.8f);
                drawIntroCutout2D(cutId[ICUT_RADAR], 64, 64, 134.0f, 114.0f, 136.0f * rPulse, 136.0f * rPulse,
                                  tSec * 42.0f, scCol(255), scCol(125), scCol(110), 17, 1, 0.55f);

                // 2. Heavy storm clouds rolling across the crimson sky
                drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32, 60.0f + tSec * 9.0f, 46.0f, 128.0f, 54.0f, 0.0f,
                                  scCol(220), scCol(145), scCol(148), 22, 2, 0.75f);
                drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32, 214.0f - tSec * 8.0f, 56.0f, 124.0f, 52.0f, 0.0f,
                                  scCol(195), scCol(135), scCol(145), 20, 3, 0.80f, true);

                // 3. Allied warship & escort steaming steadily through the storm
                drawIntroCutout2D(cutId[ICUT_ARMADA], 64, 32, 166.0f + tSec * 5.2f, 108.0f + fastSin(tSec * 2.1f) * 1.4f,
                                  68.0f, 32.0f, fastSin(tSec * 1.8f) * 1.5f, scCol(215), scCol(220), scCol(240), 26, 4, 1.15f);
                drawIntroCutout2D(cutId[ICUT_SHIP_PROW], 64, 32, 56.0f + tSec * 9.5f, 128.0f + fastSin(tSec * 2.0f + 0.8f) * 2.3f,
                                  112.0f, 54.0f, fastSin(tSec * 1.7f) * 2.4f, scCol(235), scCol(225), scCol(235), 31, 5, 1.45f);

                // 4. Two dark stealth fighter jets banking swiftly across the storm clouds
                float jt = wrap01(tSec * 0.24f);
                float jx = -36.0f + jt * 336.0f;
                float jy =  82.0f - jt * 56.0f;
                drawIntroCutout2D(cutId[ICUT_JET], 64, 32, jx, jy, 64.0f, 30.0f, -12.0f, fCol, fCol, fCol, 30, 6, 1.65f);
                drawIntroCutout2D(cutId[ICUT_JET], 64, 32, jx - 42.0f, jy + 16.0f, 52.0f, 24.0f, -12.0f,
                                  scCol(225), scCol(210), scCol(220), 27, 7, 1.60f);

                // 5. Two spiked iron sea mines bobbing ominously in the foreground water
                float mGlow = 0.72f + 0.28f * fastSin(tSec * 6.5f);
                drawIntroCutout2D(cutId[ICUT_MINE], 32, 32, 42.0f + tNorm * 10.0f, 152.0f + fastSin(tSec * 2.2f) * 4.5f,
                                  36.0f, 36.0f, fastSin(tSec * 1.2f) * 8.0f,
                                  scCol((u8)(255 * mGlow)), scCol(210), scCol(210), 31, 8, 1.90f);
                drawIntroCutout2D(cutId[ICUT_MINE], 32, 32, 214.0f - tNorm * 12.0f, 148.0f + fastSin(tSec * 2.0f + 2.2f) * 4.0f,
                                  30.0f, 30.0f, -fastSin(tSec * 1.1f) * 7.0f,
                                  scCol((u8)(255 * mGlow)), scCol(210), scCol(210), 30, 9, 1.85f);

                // 6. Dark foreground waves + brief distant storm lightning flash
                for (int w = 0; w < 3; ++w) {
                    float wx = -20.0f + wrap01(tSec * 0.08f + w * 0.33f) * 300.0f;
                    drawIntroCutout2D(cutId[ICUT_WAVE], 64, 32, wx, 171.0f + (w & 1) * 4.0f, 138.0f, 42.0f, 0.0f,
                                      scCol(205), scCol(165), scCol(178), 26, 10 + w, 2.05f, (w & 1) != 0);
                }
                if ((frame >= 155 && frame <= 162) || (frame >= 330 && frame <= 335)) {
                    hudRect(0.0f, 14.0f, 256.0f, 164.0f, scCol(235), scCol(195), scCol(205), 11, 15, 2.40f);
                }
            } else {
                // Slide 2: LINE OF FIRE — Apocalyptic Witcher-3 battle tableau with slow-motion missile!
                // 1. Billowing dark ink smoke pillars rising from the burning horizon
                for (int s = 0; s < 3; ++s) {
                    float st = wrap01(tSec * 0.14f + s * 0.33f);
                    float sx = 184.0f - st * 18.0f + fastSin(tSec + s) * 4.0f;
                    float sy = 110.0f - st * 78.0f;
                    float sc = 0.65f + st * 0.95f;
                    int sa = (int)((1.0f - st * 0.72f) * 23.0f);
                    drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32, sx, sy, 98.0f * sc, 52.0f * sc, 0.0f,
                                      scCol(195), scCol(125), scCol(85), sa, 1 + s, 0.60f, (s & 1) != 0);
                }

                // 2. Shattered enemy battleship slowly tilting & sinking on the right horizon
                float sinkDeg = 4.0f + tNorm * 19.0f;
                float sinkY   = 112.0f + tNorm * 14.0f;
                drawIntroCutout2D(cutId[ICUT_ARMADA], 64, 32, 186.0f, sinkY, 108.0f, 52.0f, sinkDeg,
                                  scCol(255), scCol(175), scCol(125), 30, 5, 1.05f, true);

                // 3. Dramatic foreground cruise missile gliding in Witcher-3 bullet-time parallax!
                float mx = 22.0f + tNorm * 124.0f;
                float my = 52.0f + tNorm * 46.0f + fastSin(tSec * 22.0f) * 0.55f;
                float mSc = 1.04f + tNorm * 0.24f;
                // Smoke trail puffs left behind the missile tail
                for (int tp = 0; tp < 3; ++tp) {
                    float off = 36.0f + tp * 26.0f;
                    drawIntroCutout2D(cutId[ICUT_CLOUD], 64, 32, mx - off * 0.93f, my - off * 0.35f,
                                      44.0f + tp * 14.0f, 24.0f + tp * 7.0f, 18.0f,
                                      scCol(235), scCol(155), scCol(95), 18 - tp * 4, 6 + tp, 1.40f);
                }
                drawIntroCutout2D(cutId[ICUT_MISSILE], 64, 32, mx, my, 122.0f * mSc, 58.0f * mSc, 20.0f,
                                  fCol, fCol, fCol, 31, 9, 1.65f);

                // 4. Churning foreground waves lit by molten amber firelight
                for (int w = 0; w < 3; ++w) {
                    float wx = -20.0f + wrap01(tSec * 0.09f + w * 0.33f) * 300.0f;
                    drawIntroCutout2D(cutId[ICUT_WAVE], 64, 32, wx, 170.0f + (w & 1) * 4.0f, 142.0f, 44.0f, 0.0f,
                                      scCol(255), scCol(178), scCol(120), 28, 10 + w, 1.95f, (w & 1) != 0);
                }

                // 5. Swirling molten ember sparks drifting diagonally across the entire frame
                for (int e = 0; e < 12; ++e) {
                    float ex = wrap01(0.09f * e + tSec * (0.08f + (e & 3) * 0.02f)) * 256.0f;
                    float ey = 182.0f - wrap01(0.13f * e + tSec * (0.11f + (e & 1) * 0.04f)) * 168.0f;
                    float esz = 7.0f + (float)(e & 3) * 2.2f;
                    drawIntroCutout2D(cutId[ICUT_EMBER], 16, 16, ex, ey, esz, esz, 0.0f,
                                      scCol(255), scCol(185), scCol(88), 24, 14 + (e & 3), 2.35f);
                }
            }

            // Cinema Letterbox Bars (14px top & bottom) + Weathered Bronze Hairline
            hudRect(0.0f,   0.0f, 256.0f, 14.0f, 0, 0, 0, 31, 24, 3.10f);
            hudRect(0.0f, 178.0f, 256.0f, 14.0f, 0, 0, 0, 31, 24, 3.10f);
            u8 brR = scCol(slideIdx == 1 ? 185 : 196);
            u8 brG = scCol(slideIdx == 1 ?  68 : 132);
            u8 brB = scCol(slideIdx == 1 ?  56 :  62);
            hudRect(0.0f,  14.0f, 256.0f,  1.0f, brR, brG, brB, 28, 25, 3.15f);
            hudRect(0.0f, 177.0f, 256.0f,  1.0f, brR, brG, brB, 28, 25, 3.15f);

            // Subtle progress bar along the bottom cinema edge
            float pW = clampf((float)frame / (float)autoHoldFrames, 0.0f, 1.0f) * 256.0f;
            hudRect(0.0f, 190.0f, pW, 2.0f, brR, brG, brB, 26, 26, 3.20f);

            glFlush(GL_TRANS_MANUALSORT);
            swiWaitForVBlank();
            if (doTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
            frame++;
        }
    }

    // Cleanly stop intro ambience & wait 3 VBlanks so ARM7 finishes DMA before freeing RAM
    if (introAmbCh >= 0) {
        soundKill(introAmbCh);
        introAmbCh = -1;
        for (int v = 0; v < 3; ++v) swiWaitForVBlank();
    }
    if (introAmbBuf) {
        std::free(introAmbBuf);
        introAmbBuf = nullptr;
    }
    glResetTextures();
}


// =========================================================================
// STYLIZED DUAL-SCREEN LOADING SCREEN (36 CURATED PAIRS = 72 HD IMAGES!)
//   TOP SCREEN:    Full-bleed HD biome/arsenal/tip diorama + intel header
//   BOTTOM SCREEN: Stylized naval briefing card + live 60 FPS progress dock
//   CONTROLS:      L/R flip tips live | A/START/TAP quick-deploy
// =========================================================================
static void streamRleFromFile(FILE* f, uint32_t offset, uint32_t rleLen, uint8_t* dst, int dstCap) {
    if (!f || !dst || dstCap <= 0) return;
    std::fseek(f, (long)offset, SEEK_SET);
    uint8_t chunk[512]; // Even size: always reads whole (count, val) pairs!
    uint32_t rem = rleLen;
    int out = 0;
    while (rem >= 2u && out < dstCap) {
        uint32_t want = (rem < (uint32_t)sizeof(chunk)) ? (rem & ~1u) : (uint32_t)sizeof(chunk);
        if (want < 2u) break;
        uint32_t got = (uint32_t)std::fread(chunk, 1, want, f);
        got &= ~1u;
        if (got < 2u) break;
        rem -= got;
        for (uint32_t i = 0; i < got && out < dstCap; i += 2u) {
            int cnt = chunk[i];
            uint8_t val = chunk[i + 1u];
            while (cnt-- > 0 && out < dstCap) dst[out++] = val;
        }
    }
    while (out < dstCap) dst[out++] = 0;
}

static int uploadLoadingBgTileFromFile(uint32_t rleOff, uint32_t rleLen, const u16* pal256, int w, int h, int szX, int szY) {
    int sz = w * h;
    streamRleFromFile(gLoadFile, rleOff, rleLen, gTexStage, sz);
    std::memcpy(gPalStage, pal256, 256 * sizeof(u16));
    DC_FlushRange(gTexStage, (u32)sz);
    DC_FlushRange(gPalStage, 256 * sizeof(u16));
    int tid = -1;
    glGenTextures(1, &tid);
    if (tid >= 0) {
        glBindTexture(0, tid);
        glTexImage2D(0, 0, GL_RGB256, szX, szY, 0, TEXGEN_TEXCOORD, gTexStage);
        glColorTableEXT(0, 0, 256, 0, 0, gPalStage);
    }
    return tid;
}

static bool loadLoadingPairAssets(int pairIdx, uint8_t* topIdxBuf, u16 topPal[256], int botTile[4]) {
    for (int i = 0; i < 4; ++i) botTile[i] = -1;
    glResetTextures();
    uploadFontAtlas3D();
    if (!gLoadFile || gLoadCount == 0 || pairIdx < 0 || (uint32_t)pairIdx >= gLoadCount) return false;

    const LoadingPairEntry& e = gLoadTable[pairIdx];
    std::fseek(gLoadFile, (long)e.topPalOff, SEEK_SET);
    if (std::fread(topPal, 2, 256, gLoadFile) != 256) return false;
    if (topIdxBuf) {
        streamRleFromFile(gLoadFile, e.topRleOff, e.topRleLen, topIdxBuf, SCR_W * SCR_H);
    }

    u16 botPal[256];
    std::fseek(gLoadFile, (long)e.botPalOff, SEEK_SET);
    if (std::fread(botPal, 2, 256, gLoadFile) != 256) return false;

    botTile[0] = uploadLoadingBgTileFromFile(e.botTileOff[0], e.botTileLen[0], botPal, 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
    botTile[1] = uploadLoadingBgTileFromFile(e.botTileOff[1], e.botTileLen[1], botPal, 128, 128, TEXTURE_SIZE_128, TEXTURE_SIZE_128);
    botTile[2] = uploadLoadingBgTileFromFile(e.botTileOff[2], e.botTileLen[2], botPal, 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);
    botTile[3] = uploadLoadingBgTileFromFile(e.botTileOff[3], e.botTileLen[3], botPal, 128,  64, TEXTURE_SIZE_128, TEXTURE_SIZE_64);
    return true;
}

static void renderLoadingTopImage(u16* fb, const uint8_t* topIdxBuf, const u16 topPal[256],
                                  int fade255, int targetStage, const TheaterDef& th) {
    if (fade255 <= 0) {
        fillRect(fb, 0, 0, SCR_W, SCR_H, col15(0, 0, 0));
        return;
    }
    if (topIdxBuf) {
        u16 scaledPal[256];
        for (int i = 0; i < 256; ++i) scaledPal[i] = scaleCol15(topPal[i], fade255);
        const int totalPx = SCR_W * SCR_H;
        for (int px = 0; px < totalPx; ++px) fb[px] = scaledPal[topIdxBuf[px]];
        return;
    }

    // Fallback stylized tactical card if loading.pak was not packed yet
    fillRect(fb, 0, 0, SCR_W, SCR_H, scaleCol15(rgb8(6, 16, 30), fade255));
    {
        u16 lpal[256];
        for (int i = 0; i < 256; ++i) lpal[i] = scaleCol15(GAME_LOGO_PAL[i], fade255);
        int px = 0;
        const int totalPx = GAME_LOGO_W * GAME_LOGO_H;
        const int rleLen = (int)sizeof(GAME_LOGO_RLE);
        for (int i = 0; i + 1 < rleLen && px < totalPx; i += 2) {
            int cnt = GAME_LOGO_RLE[i];
            u16 col = lpal[GAME_LOGO_RLE[i + 1]];
            while (cnt-- > 0 && px < totalPx) {
                fb[(12 + (px / GAME_LOGO_W)) * SCR_W + (px % GAME_LOGO_W)] = col;
                px++;
            }
        }
    }
    drawRect(fb, 8, 62, SCR_W - 16, SCR_H - 70, scaleCol15(rgb8(76, 198, 240), fade255));
    char l1[40], l2[40];
    std::snprintf(l1, sizeof(l1), "DEPLOYING STAGE %d", targetStage);
    std::snprintf(l2, sizeof(l2), "THEATER: %s", th.name);
    drawText(fb, 68, 92, l1, scaleCol15(rgb8(255, 224, 102), fade255), 1);
    drawText(fb, 46, 108, l2, scaleCol15(rgb8(185, 232, 255), fade255), 1);
}

static int pickSmartLoadingPair(BiomeRegion reg) {
    if (gLoadCount == 0) return -1;
    // 45% chance to showcase the exact biome location intel card if available
    if (rndInt(100) < 45) {
        for (uint32_t i = 0; i < gLoadCount; ++i) {
            if (gLoadTable[i].regionId == (int32_t)reg && (int)i != gLastLoadingPair) {
                gLastLoadingPair = (int)i;
                return (int)i;
            }
        }
    }
    int pick = rndInt((int)gLoadCount);
    if (gLoadCount > 1 && pick == gLastLoadingPair) {
        pick = (pick + 1 + rndInt((int)gLoadCount - 1)) % (int)gLoadCount;
    }
    gLastLoadingPair = pick;
    return pick;
}

static void runLoadingScreen(u16* vramTop, int targetStage, int targetTheater, bool isSkirmish) {
    // Ensure Menu BGM buffer is cleanly freed before allocating the 48KB loading buffer
    stopMenuBgm();
    for (int v = 0; v < 3; ++v) swiWaitForVBlank();
    tickMenuBgmMem();

    int effTh = (targetTheater >= 0 && targetTheater < MAX_THEATERS)
                ? targetTheater
                : G.theaterOrder[(targetStage > 0 ? (targetStage - 1) : 0) % MAX_THEATERS];
    const TheaterDef& th = THEATERS[effTh];

    uint8_t* topIdxBuf = (gLoadCount > 0) ? (uint8_t*)std::malloc(SCR_W * SCR_H) : nullptr;
    u16 topPal[256];
    std::memset(topPal, 0, sizeof(topPal));
    int botTile[4] = {-1, -1, -1, -1};

    int pairIdx = pickSmartLoadingPair(th.region);
    bool hasPakArt = loadLoadingPairAssets(pairIdx, topIdxBuf, topPal, botTile);

    playSfxId(SFX_COMMS_MORSE_BRIDGE, 42);

    int frame = 0;
    int phase = 0; // 0 = fade-in, 1 = loading bar fill, 2 = ready hold / browsing, 3 = fade-out
    int fadeOutFrame = 0;
    int readyHold = 0;
    int lastTopFade = -1;
    bool browsingTips = false;
    const int loadFillFrames = 148; // ~2.45s smooth stylized loading transition

    while (1) {
        scanKeys();
        u32 kd = keysDown();

        // Allow flipping through all 36 loading cards live with L / R!
        if (hasPakArt && gLoadCount > 1 && phase < 3 && (kd & (KEY_L | KEY_R))) {
            int dir = (kd & KEY_R) ? 1 : -1;
            pairIdx = (pairIdx + dir + (int)gLoadCount) % (int)gLoadCount;
            gLastLoadingPair = pairIdx;
            loadLoadingPairAssets(pairIdx, topIdxBuf, topPal, botTile);
            lastTopFade = -1; // Force immediate top screen redraw
            browsingTips = true;
            readyHold = 0;
            playSynth(fbCrate, sizeof(fbCrate), (dir > 0) ? 13400 : 11600, 56);
        }

        int fade255 = 255;
        if (phase == 0) {
            fade255 = (frame * 255) / 18;
            if (fade255 >= 255) { fade255 = 255; phase = 1; }
        } else if (phase == 1) {
            fade255 = 255;
            if (frame >= 38 && (kd & (KEY_A | KEY_START | KEY_TOUCH))) {
                playSynth(fbCrate, sizeof(fbCrate), 14000, 66);
                phase = 3;
                fadeOutFrame = 0;
            } else if (frame >= loadFillFrames) {
                phase = 2;
                readyHold = 0;
            }
        } else if (phase == 2) {
            fade255 = 255;
            readyHold++;
            if (kd & (KEY_A | KEY_START | KEY_B | KEY_TOUCH)) {
                playSynth(fbCrate, sizeof(fbCrate), 14000, 66);
                phase = 3;
                fadeOutFrame = 0;
            } else if (!browsingTips && readyHold >= 38) {
                phase = 3;
                fadeOutFrame = 0;
            }
        } else {
            fade255 = 255 - (fadeOutFrame * 255) / 14;
            if (fade255 <= 0) {
                renderLoadingTopImage(fbTop, topIdxBuf, topPal, 0, targetStage, th);
                DC_FlushRange(fbTop, sizeof(fbTop));
                glClearColor(0, 0, 0, 31);
                glFlush(GL_TRANS_MANUALSORT);
                swiWaitForVBlank();
                dmaCopy(fbTop, vramTop, sizeof(fbTop));
                break;
            }
            fadeOutFrame++;
        }

        bool updateTop = (fade255 != lastTopFade);
        if (updateTop) {
            renderLoadingTopImage(fbTop, hasPakArt ? topIdxBuf : nullptr, topPal, fade255, targetStage, th);
            DC_FlushRange(fbTop, sizeof(fbTop));
            lastTopFade = fade255;
        }

        glClearColor(0, 0, 0, 31);
        glViewport(0, 0, 255, 191);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0.0f, 4.0f, 3.0f, 0.0f, -4.0f, 4.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        u8 fb = (u8)fade255;
        auto sc = [&](u8 v) -> u8 { return (u8)(((int)v * fade255) >> 8); };

        if (hasPakArt) {
            drawIntroBgQuad(botTile[0],   0.0f,   0.0f, 128.0f, 128.0f, 128, 128, fb, 0.20f);
            drawIntroBgQuad(botTile[1], 128.0f,   0.0f, 128.0f, 128.0f, 128, 128, fb, 0.20f);
            drawIntroBgQuad(botTile[2],   0.0f, 128.0f, 128.0f,  64.0f, 128,  64, fb, 0.20f);
            drawIntroBgQuad(botTile[3], 128.0f, 128.0f, 128.0f,  64.0f, 128,  64, fb, 0.20f);
        } else {
            hudRect(0.0f, 0.0f, 256.0f, 192.0f, sc(7), sc(18), sc(32), 31, 0, 0.20f);
            hudBorder(8.0f, 8.0f, 240.0f, 176.0f, sc(80), sc(200), sc(245), 0.40f);
            hudText(20.0f, 64.0f, "PREPARING NAVAL BATTLEFIELD...", sc(220), sc(242), sc(255), 1.0f, 1.50f);
            hudRect(8.0f, 151.0f, 240.0f, 34.0f, sc(4), sc(11), sc(20), 31, 1, 0.50f);
            hudBorder(8.0f, 151.0f, 240.0f, 34.0f, sc(75), sc(190), sc(235), 0.60f);
        }

        // LIVE 60 FPS STYLIZED LOADING DOCK (y = 152..187)
        float pctF = (phase >= 2) ? 1.0f : clampf((float)frame / (float)loadFillFrames, 0.0f, 1.0f);
        // Smooth ease-out curve for authentic loading bar feel
        float eased = 1.0f - (1.0f - pctF) * (1.0f - pctF) * (1.0f - pctF * 0.4f);
        if (phase >= 2) eased = 1.0f;
        int pctInt = (int)(eased * 100.0f + 0.5f);
        if (pctInt > 100) pctInt = 100;

        char statusLine[56];
        if (phase >= 2) {
            std::snprintf(statusLine, sizeof(statusLine), "%s S%d READY - %s",
                          isSkirmish ? "SKIRMISH" : "STAGE", targetStage, th.name);
        } else if (pctInt < 28) {
            std::snprintf(statusLine, sizeof(statusLine), "STG %d: CHARTING %s...", targetStage, th.name);
        } else if (pctInt < 60) {
            std::snprintf(statusLine, sizeof(statusLine), "STG %d: DEPLOYING WARSHIPS (%s)...",
                          targetStage, DIFF_SHORT[(int)gDifficulty & 3]);
        } else if (pctInt < 88) {
            std::snprintf(statusLine, sizeof(statusLine), "STG %d: CALIBRATING SONAR & RADAR...", targetStage);
        } else {
            std::snprintf(statusLine, sizeof(statusLine), "STG %d: STREAMING 3D OCEAN WORLD...", targetStage);
        }
        statusLine[44] = '\0';

        // Animated radar indicator dot on left of status line
        bool pulseOn = (((frame >> 3) & 1) == 0);
        hudRect(14.0f, 156.0f, 4.0f, 4.0f,
                sc(phase >= 2 ? 85 : (pulseOn ? 90 : 40)),
                sc(phase >= 2 ? 250 : (pulseOn ? 235 : 135)),
                sc(phase >= 2 ? 175 : (pulseOn ? 255 : 175)), 31, 10, 2.50f);
        hudText(22.0f, 156.0f, statusLine,
                sc(phase >= 2 ? 105 : 215), sc(phase >= 2 ? 252 : 240), sc(phase >= 2 ? 190 : 255), 1.0f, 2.75f);

        // Progress bar track + glowing fill + sweeping specular glint
        const float barX = 14.0f, barY = 165.0f, barW = 202.0f, barH = 8.0f;
        hudRect(barX, barY, barW, barH, sc(12), sc(26), sc(42), 31, 11, 2.40f);
        hudBorder(barX, barY, barW, barH, sc(68), sc(168), sc(215), 2.48f);
        float fillW = eased * (barW - 2.0f);
        if (fillW >= 1.0f) {
            hudRect(barX + 1.0f, barY + 1.0f, fillW, barH - 2.0f,
                    sc(phase >= 2 ? 62 : 48), sc(phase >= 2 ? 235 : 196), sc(phase >= 2 ? 172 : 245), 31, 12, 2.52f);
            // Bright top highlight strip inside progress bar
            hudRect(barX + 1.0f, barY + 1.0f, fillW, 2.0f,
                    sc(175), sc(250), sc(255), 26, 13, 2.56f);
            // Animated moving specular sheen gliding across the bar
            float sweepX = barX + 1.0f + wrap01((float)frame * 0.028f) * (fillW + 18.0f) - 18.0f;
            float s0 = fmaxf(barX + 1.0f, sweepX);
            float s1 = fminf(barX + 1.0f + fillW, sweepX + 18.0f);
            if (s1 > s0 + 1.0f) {
                hudRect(s0, barY + 1.0f, s1 - s0, barH - 2.0f, sc(245), sc(255), sc(255), 18, 14, 2.60f);
            }
        }

        char pctTxt[8];
        std::snprintf(pctTxt, sizeof(pctTxt), "%3d%%", pctInt);
        hudText(221.0f, 167.0f, pctTxt, sc(255), sc(232), sc(115), 1.0f, 2.75f);

        // Bottom control hint strip inside dock
        const char* hintStr = browsingTips
            ? "L/R: BROWSE TIPS   TAP / A: DEPLOY NOW"
            : (phase >= 2 ? "TAP / A: DEPLOY    L/R: MORE INTEL"
                          : "L/R: SWITCH TIP    A / TAP: SKIP");
        hudText(24.0f, 177.0f, hintStr, sc(168), sc(212), sc(238), 1.0f, 2.75f);

        glFlush(GL_TRANS_MANUALSORT);
        swiWaitForVBlank();
        if (updateTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
        frame++;
    }

    if (topIdxBuf) {
        std::free(topIdxBuf);
        topIdxBuf = nullptr;
    }
    glResetTextures();
}

int main() {
    lcdMainOnBottom();
    videoSetMode(MODE_0_3D);
    videoSetModeSub(MODE_5_2D);

    vramSetBankA(VRAM_A_TEXTURE_SLOT0);
    vramSetBankB(VRAM_B_TEXTURE_SLOT1);
    vramSetBankD(VRAM_D_TEXTURE_SLOT2);
    vramSetBankE(VRAM_E_TEX_PALETTE);
    vramSetBankC(VRAM_C_SUB_BG);

    int bgTop = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    u16* vramTop = bgGetGfxPtr(bgTop);
    gVramTopPtr = vramTop;

    glInit();
    glEnable(GL_TEXTURE_2D | GL_BLEND | GL_ANTIALIAS);
    glClearColor(1, 6, 12, 31);
    glClearPolyID(63);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);

    // Start cleanly on pure black before boot splash fades in
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, col15(0, 0, 0));
    DC_FlushRange(fbTop, sizeof(fbTop));
    glClearColor(0, 0, 0, 31);
    glFlush(GL_TRANS_MANUALSORT);
    swiWaitForVBlank();
    dmaCopy(fbTop, vramTop, sizeof(fbTop));

    initTrigLut();
    soundEnable();
    swiWaitForVBlank();
    buildFallbackSfx();
    initSaveStorage();
    bool loadedSave = loadProgress(gAudioOn);
    initNitroPacks();
    G.shuffleSessionTheaters();

    // Show Top Screen A.R. Games Logo + Bottom Screen Stylized Copyright
    runBootSplash(vramTop);

    // Show Dark Witcher-3 Style Motion-Comic Intro Story Slideshow (English)
    runIntroStory(vramTop);

    (void)loadedSave;
    // Boot directly into the Live 3D Dual-Screen Main Menu!
    enterMainMenu(true);

    touchPosition touch;
    bool touchActive = false;
    bool touchConsumedByHud = false;
    bool touchDragged = false;
    int  touchStartX = 0, touchStartY = 0;
    int  touchPrevX = 0,  touchPrevY = 0;
    uint32_t frameNum = 0;

    while (1) {
        gInMenuMode = (M.state == APP_MENU && !M.fromPause);
        scanKeys();
        u32 kd = keysDown();
        u32 kh = keysHeld();
        bool forceTop = (kd != 0);

        if (M.state == APP_MENU) {
            bool newTap = false;
            int tapX = 0, tapY = 0;
            if (kh & KEY_TOUCH) {
                touchRead(&touch);
                if (touch.px != 0 || touch.py != 0) {
                    if (!touchActive) {
                        touchActive = true;
                        newTap = true;
                        tapX = touch.px;
                        tapY = touch.py;
                        forceTop = true;
                    }
                }
            } else {
                touchActive = false;
            }

            stepMenuFrame(kd, newTap, tapX, tapY);
            if (gWantReplayIntro) {
                gWantReplayIntro = false;
                stopMenuBgm();
                for (int v = 0; v < 3; ++v) swiWaitForVBlank();
                tickMenuBgmMem();
                runIntroStory(vramTop);
                enterMainMenu(true);
                continue;
            }

            render3DBottomScreen();
            bool doTop = forceTop || ((frameNum & 1u) == 0u);
            if (doTop) {
                renderTopMenuScreen();
                DC_FlushRange(fbTop, sizeof(fbTop));
            }
            glFlush(GL_TRANS_MANUALSORT);
            swiWaitForVBlank();
            if (doTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
            frameNum++;
            continue;
        }

        if (M.state == APP_PAUSE) {
            if (kd & KEY_UP)   { M.pauseSel = (M.pauseSel + 3) % 4; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
            if (kd & KEY_DOWN) { M.pauseSel = (M.pauseSel + 1) % 4; playSynth(fbCrate, sizeof(fbCrate), 12200, 48); }
            if (kd & (KEY_B | KEY_START)) { M.state = APP_PLAYING; playSynth(fbCrate, sizeof(fbCrate), 11400, 58); }
            else if (kd & KEY_A) { executePauseAction(M.pauseSel); }

            if (kh & KEY_TOUCH) {
                touchRead(&touch);
                if ((touch.px != 0 || touch.py != 0) && !touchActive) {
                    touchActive = true;
                    forceTop = true;
                    if (touch.px >= 46 && touch.px <= 210) {
                        for (int i = 0; i < 4; ++i) {
                            int by = 56 + i * 26;
                            if (touch.py >= by && touch.py <= by + 21) {
                                M.pauseSel = i;
                                executePauseAction(i);
                                break;
                            }
                        }
                    } else {
                        M.state = APP_PLAYING;
                        playSynth(fbCrate, sizeof(fbCrate), 11400, 58);
                    }
                }
            } else {
                touchActive = false;
            }

            render3DBottomScreen();
            bool doTop = forceTop || ((frameNum & 1u) == 0u);
            if (doTop) {
                renderTopScreen();
                DC_FlushRange(fbTop, sizeof(fbTop));
            }
            glFlush(GL_TRANS_MANUALSORT);
            swiWaitForVBlank();
            if (doTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
            frameNum++;
            continue;
        }

        // APP_PLAYING
        if (kd & KEY_UP) {
            if (--G.cursorR < 0) G.cursorR = G.gridN - 1;
            if (gCam.zoom > 1.05f) gCam.panZ = G.gridToWorldZ(G.cursorR + 0.5f) * 0.7f;
        }
        if (kd & KEY_DOWN) {
            if (++G.cursorR >= G.gridN) G.cursorR = 0;
            if (gCam.zoom > 1.05f) gCam.panZ = G.gridToWorldZ(G.cursorR + 0.5f) * 0.7f;
        }
        if (kd & KEY_LEFT) {
            if (--G.cursorC < 0) G.cursorC = G.gridN - 1;
            if (gCam.zoom > 1.05f) gCam.panX = G.gridToWorldX(G.cursorC + 0.5f) * 0.7f;
        }
        if (kd & KEY_RIGHT) {
            if (++G.cursorC >= G.gridN) G.cursorC = 0;
            if (gCam.zoom > 1.05f) gCam.panX = G.gridToWorldX(G.cursorC + 0.5f) * 0.7f;
        }
        if (kd & KEY_A) { G.fireAtCell(G.cursorC, G.cursorR); }
        if (kd & KEY_B) {
            if (G.status != 0 && G.statusLockFrames <= 0) {
                enterMainMenu(false);
            } else if (gCam.mode != CAM_TACTICAL) {
                gCam.cancelCinematic();
            } else {
                gCam.mode25D = !gCam.mode25D;
                gPref25D = gCam.mode25D;
                writeAllSaveSlots(gAudioOn);
                G.setTicker(gCam.mode25D ? "CAMERA: 2.5D DEPTH VIEW" : "CAMERA: TOP-DOWN VIEW");
            }
        }
        if (kd & KEY_X) { G.showPlayerOnBot = !G.showPlayerOnBot; G.repelAllUnderwaterFromSunkenShips(); }
        if (kd & KEY_Y) { gAudioOn = !gAudioOn; updateAudioAmbience(SFX_NONE); writeAllSaveSlots(gAudioOn); }
        if (kd & KEY_START) {
            if ((kh & KEY_L) && (kh & KEY_R)) {
                resetProgress(gAudioOn);
                G.initStage(1, false);
                G.setTicker("ACTIVE SLOT RESET TO STAGE 1!");
            } else if (G.status == 0 && gCam.mode == CAM_TACTICAL) {
                M.state = APP_PAUSE;
                M.pauseSel = 0;
                playSynth(fbCrate, sizeof(fbCrate), 13200, 62);
            } else {
                G.initStage(G.stage, false);
            }
        }
        if (kd & KEY_SELECT) {
            if ((kh & KEY_L) && (kh & KEY_R)) {
                G.initStage(G.stage + 1);
            } else {
                int w = (int)G.activeWeapon;
                for (int step = 0; step < 5; ++step) {
                    w = (w + 1) % 5;
                    if (w == 0 || (G.weaponUnlocked(w) && G.charges[w] > 0)) { G.activeWeapon = (WeaponType)w; break; }
                }
            }
        }

        if (gCam.mode == CAM_TACTICAL && !(kh & KEY_SELECT) && !(kh & KEY_START)) {
            if (kh & KEY_R) gCam.adjustZoom(0.038f);
            if (kh & KEY_L) gCam.adjustZoom(-0.038f);
        } else if ((gCam.mode == CAM_MISSILE_FOLLOW || gCam.mode == CAM_IMPACT_SLOWMO) && !(kh & KEY_SELECT) && !(kh & KEY_START)) {
            if (kd & KEY_R) { gCam.cycleZoomAngle(1);  playSynth(fbCrate, sizeof(fbCrate), 13500, 50); }
            if (kd & KEY_L) { gCam.cycleZoomAngle(-1); playSynth(fbCrate, sizeof(fbCrate), 12000, 50); }
        }

        if (kh & KEY_TOUCH) {
            touchRead(&touch);
            if (touch.px != 0 || touch.py != 0) {
                if (!touchActive) {
                    touchActive = true;
                    touchDragged = false;
                    touchStartX = touchPrevX = touch.px;
                    touchStartY = touchPrevY = touch.py;
                    forceTop = true;
                    if (G.status != 0) {
                        if (G.statusLockFrames <= 0) G.initStage(G.status == 1 ? G.stage + 1 : G.stage, !gSkirmishRun, gSkirmishRun ? G.theaterIdx : -1);
                        touchConsumedByHud = true;
                    } else if (gCam.mode == CAM_MISSILE_FOLLOW || gCam.mode == CAM_IMPACT_SLOWMO) {
                        if (touch.px >= 196 && touch.py <= 22) {
                            gCam.cycleZoomAngle(1);
                            playSynth(fbCrate, sizeof(fbCrate), 13500, 50);
                        } else {
                            gCam.cancelCinematic();
                        }
                        touchConsumedByHud = true;
                    } else {
                        touchConsumedByHud = handleHudTouch(touch.px, touch.py);
                    }
                } else if (!touchConsumedByHud && gCam.mode == CAM_TACTICAL) {
                    int dx = touch.px - touchPrevX;
                    int dy = touch.py - touchPrevY;
                    int totalD = std::abs(touch.px - touchStartX) + std::abs(touch.py - touchStartY);
                    if (totalD >= 8 && gCam.zoom > 1.05f) {
                        touchDragged = true;
                        float panSpd = 0.036f / gCam.zoom;
                        gCam.panX -= (float)dx * panSpd;
                        gCam.panZ -= (float)dy * panSpd;
                    }
                    touchPrevX = touch.px;
                    touchPrevY = touch.py;
                }
            }
        } else if (touchActive) {
            if (!touchConsumedByHud && !touchDragged && G.status == 0 && gCam.mode == CAM_TACTICAL) {
                int c = -1, r = -1;
                if (pickGridCell3D(touchStartX, touchStartY, c, r)) {
                    G.cursorC = c; G.cursorR = r;
                    G.fireAtCell(c, r);
                    forceTop = true;
                }
            }
            touchActive = false;
            touchConsumedByHud = false;
            touchDragged = false;
        }

        G.stepSim(1.0f / 60.0f);

        render3DBottomScreen();
        bool doTop = forceTop || ((frameNum & 1u) == 0u);
        if (doTop) {
            renderTopScreen();
            DC_FlushRange(fbTop, sizeof(fbTop));
        }

        glFlush(GL_TRANS_MANUALSORT);
        swiWaitForVBlank();
        if (doTop) dmaCopy(fbTop, vramTop, sizeof(fbTop));
        frameNum++;
    }
    return 0;
}
