#include <nds.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "assets_data.h"

static constexpr int SCR_W = 256;
static constexpr int SCR_H = 192;
static constexpr int MAX_GRID = 9;
static constexpr int MAX_SHIPS = 7;
static constexpr int MAX_FEATURES = 8;
static constexpr int MAX_MISSILES = 12;
static constexpr int MAX_TORPS = 4;
static constexpr int MAX_JETS = 2;
static constexpr int MAX_FX = 28;
static constexpr int MAX_MARINE = 10;
static constexpr int MAX_BIRDS = 4;
static constexpr int MAX_DROPS = 36;

static u16 fbTop[SCR_W * SCR_H];
static u16 fbBot[SCR_W * SCR_H];

static uint32_t gRng = 0x12345678u;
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

static inline u16 rgb8(int r, int g, int b) {
    return col15(r >> 3, g >> 3, b >> 3);
}

// Fast 2-op 50/50 RGB555 blend for 60 FPS ocean water compositing on ARM9
static inline u16 fastBlend50(u16 a, u16 b) {
    return (u16)(BIT(15) | (((a & 0x7BDEu) + (b & 0x7BDEu)) >> 1));
}

static inline u16 fastAddClamped(u16 a, u16 b) {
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
    if (a >= 31) return src;
    int dr = dst & 31, dg = (dst >> 5) & 31, db = (dst >> 10) & 31;
    int sr = src & 31, sg = (src >> 5) & 31, sb = (src >> 10) & 31;
    int ia = 31 - a;
    return (u16)(BIT(15) | ((dr * ia + sr * a) >> 5) | (((dg * ia + sg * a) >> 5) << 5) | (((db * ia + sb * a) >> 5) << 10));
}

static inline void putPx(u16* fb, int x, int y, u16 c) {
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) fb[y * SCR_W + x] = c;
}

static inline void putPxA(u16* fb, int x, int y, u16 c, int a) {
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) {
        u16& p = fb[y * SCR_W + x];
        p = blend15(p, c, a);
    }
}

static void fillRect(u16* fb, int x, int y, int w, int h, u16 c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (int j = y; j < y + h; ++j) {
        u16* row = fb + j * SCR_W + x;
        for (int i = 0; i < w; ++i) row[i] = c;
    }
}

static void fillRectA(u16* fb, int x, int y, int w, int h, u16 c, int a) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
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
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r2) putPxA(fb, cx + dx, yy, c, a);
        }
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

// Fast scaled/rotated/flipped RGB555 sprite blitter for real HD naval assets
static void blitSprite(u16* fb, const NdsSprite& spr, int dstX, int dstY, int dstW, int dstH,
                       bool rot90 = false, bool flipX = false, int alpha = 31,
                       int clipX0 = 0, int clipY0 = 0, int clipX1 = SCR_W, int clipY1 = SCR_H) {
    if (!spr.valid || !spr.data || dstW <= 0 || dstH <= 0 || alpha <= 0) return;
    int x0 = (dstX < clipX0) ? clipX0 : dstX;
    int y0 = (dstY < clipY0) ? clipY0 : dstY;
    int x1 = (dstX + dstW > clipX1) ? clipX1 : (dstX + dstW);
    int y1 = (dstY + dstH > clipY1) ? clipY1 : (dstY + dstH);
    if (x0 >= x1 || y0 >= y1) return;

    int sw = spr.w, sh = spr.h;
    for (int y = y0; y < y1; ++y) {
        int dy = y - dstY;
        u16* outRow = fb + y * SCR_W;
        for (int x = x0; x < x1; ++x) {
            int dx = x - dstX;
            int sx, sy;
            if (!rot90) {
                sx = (dx * sw) / dstW;
                sy = (dy * sh) / dstH;
                if (flipX) sx = sw - 1 - sx;
            } else {
                sx = (dy * sw) / dstH;
                sy = (dx * sh) / dstW;
                if (flipX) sy = sh - 1 - sy;
            }
            u16 px = spr.data[sy * sw + sx];
            if (px == 0) continue;
            if (alpha >= 31) outRow[x] = px;
            else outRow[x] = blend15(outRow[x], px, alpha);
        }
    }
}

// Compact 3x5 uppercase bitmap font for sharp DS HUD labels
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
    for (unsigned i = 0; i < sizeof(FONT_TABLE) / sizeof(FONT_TABLE[0]); ++i) {
        if (FONT_TABLE[i].ch == c) return FONT_TABLE[i].bits;
    }
    return 0;
}

static void drawText(u16* fb, int x, int y, const char* s, u16 c, int scale = 1) {
    int cx = x;
    while (*s) {
        uint16_t b = lookupGlyph(*s++);
        for (int r = 0; r < 5; ++r) {
            for (int col = 0; col < 3; ++col) {
                int bit = 14 - (r * 3 + col);
                if (b & (1u << bit)) {
                    if (scale == 1) putPx(fb, cx + col, y + r, c);
                    else fillRect(fb, cx + col * scale, y + r * scale, scale, scale, c);
                }
            }
        }
        cx += 4 * scale;
    }
}

// =========================================================================
// HYBRID REAL + PROCEDURAL HARDWARE AUDIO ENGINE (16-CH DS SOUND + VHF RADIO)
// =========================================================================
static int8_t fbCannon[3072];
static int8_t fbHit[4096];
static int8_t fbTorp[4096];
static int8_t fbCrate[2048];
static int8_t fbOcean[8192];

static bool gAudioOn = true;
static int gOceanCh = -1;
static int gStormCh = -1;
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
    for (int i = 0; i < (int)sizeof(fbOcean); ++i) {
        float sw = 0.55f + 0.45f * sinf(6.28318f * (float)i / (float)sizeof(fbOcean));
        lp = lp * 0.88f + noise() * 0.12f;
        fbOcean[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, lp * sw)) * 85.0f);
    }
    for (int i = 0; i < (int)sizeof(fbCannon); ++i) {
        float t = (float)i / 11025.0f;
        float env = expf(-t * 15.0f);
        float th = sinf(6.28318f * (155.0f - 110.0f * (t / 0.28f)) * t);
        fbCannon[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (th * 0.75f + noise() * 0.45f) * env)) * 120.0f);
    }
    lp = 0.0f;
    for (int i = 0; i < (int)sizeof(fbHit); ++i) {
        float t = (float)i / 11025.0f;
        float env = expf(-t * 7.2f);
        lp = lp * 0.72f + noise() * 0.28f;
        float boom = sinf(6.28318f * (95.0f - 50.0f * t) * t) * 0.55f;
        fbHit[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (boom + lp * 0.95f) * env)) * 124.0f);
    }
    lp = 0.0f;
    for (int i = 0; i < (int)sizeof(fbTorp); ++i) {
        float t = (float)i / 11025.0f;
        float env = expf(-t * 4.8f);
        lp = lp * 0.80f + noise() * 0.20f;
        float bub = sinf(6.28318f * (320.0f + 160.0f * sinf(t * 40.0f)) * t) * 0.35f;
        fbTorp[i] = (int8_t)(fmaxf(-1.0f, fminf(1.0f, (lp * 0.85f + bub) * env)) * 112.0f);
    }
    for (int i = 0; i < (int)sizeof(fbCrate); ++i) {
        float t = (float)i / 11025.0f;
        float freq = (t < 0.09f) ? 660.0f : 990.0f;
        fbCrate[i] = (int8_t)(sinf(6.28318f * freq * t) * expf(-t * 8.0f) * 105.0f);
    }
    DC_FlushRange(fbOcean, sizeof(fbOcean));
    DC_FlushRange(fbCannon, sizeof(fbCannon));
    DC_FlushRange(fbHit, sizeof(fbHit));
    DC_FlushRange(fbTorp, sizeof(fbTorp));
    DC_FlushRange(fbCrate, sizeof(fbCrate));
}

static void playRawSfx(const int8_t* buf, u32 len, u16 rate, u8 vol = 100) {
    if (!gAudioOn || !buf || len == 0) return;
    soundPlaySample(buf, SoundFormat_8Bit, len, rate, vol, 64, false, 0);
}

static void playAssetSfx(const NdsSound& snd, u8 vol = 108, const int8_t* fallback = nullptr, u32 fbLen = 0, u16 fbRate = 11025) {
    if (!gAudioOn) return;
    if (snd.valid && snd.data && snd.len > 0) {
        soundPlaySample(snd.data, SoundFormat_8Bit, snd.len, snd.rate, vol, 64, false, 0);
    } else if (fallback && fbLen > 0) {
        soundPlaySample(fallback, SoundFormat_8Bit, fbLen, fbRate, vol, 64, false, 0);
    }
}

// Half-Duplex VHF Naval Radio Voice Channel (higher priority interrupts lower; never garbles!)
static void playRadio(const NdsSound& voice, int priority = 2, u8 vol = 122) {
    if (!gAudioOn || !voice.valid || !voice.data || voice.len == 0) return;
    if (gRadioFramesLeft > 0 && priority < gRadioCurPrio) return;
    if (gRadioCh >= 0) {
        soundKill(gRadioCh);
        gRadioCh = -1;
    }
    gRadioCh = soundPlaySample(voice.data, SoundFormat_8Bit, voice.len, voice.rate, vol, 64, false, 0);
    if (gRadioCh >= 0) {
        gRadioCurPrio = priority;
        gRadioFramesLeft = (int)((voice.len * 60u) / (voice.rate > 0 ? voice.rate : 7500u)) + 12;
    }
}

static void syncAmbience(bool stormy) {
    if (!gAudioOn) {
        if (gOceanCh >= 0) { soundKill(gOceanCh); gOceanCh = -1; }
        if (gStormCh >= 0) { soundKill(gStormCh); gStormCh = -1; }
        if (gRadioCh >= 0) { soundKill(gRadioCh); gRadioCh = -1; gRadioFramesLeft = 0; }
        return;
    }
    if (gOceanCh < 0) {
        if (sfx_amb_ocean.valid)
            gOceanCh = soundPlaySample(sfx_amb_ocean.data, SoundFormat_8Bit, sfx_amb_ocean.len, sfx_amb_ocean.rate, 36, 64, true, 0);
        else
            gOceanCh = soundPlaySample(fbOcean, SoundFormat_8Bit, sizeof(fbOcean), 6000, 32, 64, true, 0);
    }
    if (stormy && sfx_amb_storm.valid) {
        if (gStormCh < 0)
            gStormCh = soundPlaySample(sfx_amb_storm.data, SoundFormat_8Bit, sfx_amb_storm.len, sfx_amb_storm.rate, 40, 64, true, 0);
    } else if (gStormCh >= 0) {
        soundKill(gStormCh);
        gStormCh = -1;
    }
}

// =========================================================================
// BIOMES, WEATHER, SHIPS, WEAPONS, ECOSYSTEM & BAYESIAN HEATMAP ENEMY AI
// =========================================================================
enum ShipClass { SH_CARRIER = 0, SH_BATTLESHIP, SH_DESTROYER, SH_SUBMARINE, SH_CORVETTE, SH_GUNBOAT };
enum WeaponType { W_CANNON = 0, W_SONAR, W_TORPEDO, W_SALVO, W_JETS, W_SAT };
enum WeatherType { WX_CLEAR = 0, WX_SUNSET, WX_MIST, WX_STORM, WX_NIGHT, WX_SNOW, WX_AURORA };

struct BiomeDef {
    const char* name;
    u16 deepCol;
    u16 midCol;
    u16 foamCol;
    int islandKind; // 0=tropical, 1=iceberg, 2=volcano, 3=cliff, 4=atoll
    bool isBiolum;
    const NdsSprite* seabed;
    WeatherType wxCycle[4];
};

static const BiomeDef BIOMES[10] = {
    {"TROPICAL LAGOON", rgb8(5,88,108),  rgb8(10,136,154), rgb8(190,245,255), 0, false, &tex_sb_tropical, {WX_CLEAR,WX_SUNSET,WX_STORM,WX_NIGHT}},
    {"ANTARCTIC ICE",   rgb8(12,56,94),  rgb8(24,96,138),  rgb8(224,248,255), 1, false, &tex_sb_arctic,   {WX_SNOW,WX_CLEAR,WX_AURORA,WX_MIST}},
    {"MEDITERRANEAN",   rgb8(8,76,118),  rgb8(18,118,162), rgb8(210,242,255), 0, false, &tex_sb_medit,    {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_MIST}},
    {"EMERALD FJORD",   rgb8(8,66,68),   rgb8(18,106,104), rgb8(185,235,230), 3, false, &tex_sb_fjord,    {WX_MIST,WX_CLEAR,WX_STORM,WX_NIGHT}},
    {"RED SEA COAST",   rgb8(16,82,98),  rgb8(28,126,138), rgb8(225,244,230), 4, false, &tex_sb_desert,   {WX_CLEAR,WX_SUNSET,WX_NIGHT,WX_CLEAR}},
    {"MAGMA ARCHIPEL",  rgb8(42,26,38),  rgb8(68,40,48),   rgb8(255,168,110), 2, false, &tex_sb_volcanic, {WX_SUNSET,WX_NIGHT,WX_STORM,WX_MIST}},
    {"BIOLUM ABYSS",    rgb8(4,30,58),   rgb8(10,56,98),   rgb8(80,240,255),  3, true,  &tex_sb_biolum,   {WX_NIGHT,WX_AURORA,WX_MIST,WX_STORM}},
    {"BARRIER REEF",    rgb8(6,112,132), rgb8(16,160,174), rgb8(220,252,255), 4, false, &tex_sb_reef,     {WX_CLEAR,WX_CLEAR,WX_SUNSET,WX_NIGHT}},
    {"SUNKEN ATLANTIS", rgb8(10,74,116), rgb8(22,118,158), rgb8(140,242,255), 3, true,  &tex_sb_atlantis, {WX_CLEAR,WX_SUNSET,WX_AURORA,WX_NIGHT}},
    {"NORTH ATLANTIC",  rgb8(10,42,68),  rgb8(22,68,98),   rgb8(180,214,232), 3, false, &tex_sb_atlantic, {WX_MIST,WX_STORM,WX_NIGHT,WX_CLEAR}}
};

static const char* WEATHER_NAME[7] = {"CLEAR","SUNSET","MIST","STORM","NIGHT","SNOW","AURORA"};

static const NdsSprite* shipSpriteFor(ShipClass cls, bool enemy, bool sunk) {
    if (!enemy) {
        switch (cls) {
            case SH_CARRIER:    return sunk ? &spr_p_carrier_sunk : &spr_p_carrier;
            case SH_BATTLESHIP: return sunk ? &spr_p_battleship_s : &spr_p_battleship;
            case SH_DESTROYER:  return sunk ? &spr_p_destroyer_s  : &spr_p_destroyer;
            case SH_SUBMARINE:  return sunk ? &spr_p_submarine_s  : &spr_p_submarine;
            case SH_CORVETTE:   return sunk ? &spr_p_corvette_s   : &spr_p_corvette;
            default:            return sunk ? &spr_p_gunboat_s    : &spr_p_gunboat;
        }
    } else {
        switch (cls) {
            case SH_CARRIER:    return sunk ? &spr_e_carrier_sunk : &spr_e_carrier;
            case SH_BATTLESHIP: return sunk ? &spr_e_battleship_s : &spr_e_battleship;
            case SH_DESTROYER:  return sunk ? &spr_e_destroyer_s  : &spr_e_destroyer;
            case SH_SUBMARINE:  return sunk ? &spr_e_submarine_s  : &spr_e_submarine;
            case SH_CORVETTE:   return sunk ? &spr_e_corvette_s   : &spr_e_corvette;
            default:            return sunk ? &spr_e_gunboat_s    : &spr_e_gunboat;
        }
    }
}

static const NdsSprite* islandSpriteFor(int kind) {
    switch (kind) {
        case 1: return &spr_isl_iceberg;
        case 2: return &spr_isl_volcano;
        case 3: return &spr_isl_cliff;
        case 4: return &spr_isl_atoll;
        default: return &spr_isl_tropical;
    }
}

struct Ship {
    int id;
    ShipClass cls;
    const char* name;
    int len;
    int c0, r0;
    bool horiz;
    float sinkAnim;
};

struct SeaFeature {
    int c, r;
    int kind; // 0 = Sea Mine, 1 = Supply Crate
    bool triggered;
    bool revealed;
    int turnsLeft;
};

struct Missile {
    bool active, enemy, salvo;
    float sx, sy, tx, ty;
    int tc, tr;
    float prog, dur;
};

struct Torpedo {
    bool active, enemy;
    int col;
    float gy;
    int stopRow;
    bool hitTarget;
};

struct JetFlight {
    bool active, enemy;
    int row;
    int pendingCols[4];
    int pendingCount;
    float prog;
};

struct SatSweep {
    bool active, enemy, doneReveal;
    float prog;
};

struct VisualFx {
    bool active, onPlayerBoard;
    int kind; // 0=Explosion, 1=Splash, 2=SonarWave
    float gx, gy, prog, scale;
    bool enemyTint;
};

struct MarineCritter {
    float x, y, ang, spd;
    int kind; // 0=Whale, 1=Shark, 2=Manta, 3=Dolphin, 4=Fish
    float phase;
};

struct SkyBird {
    float x, y, ang, spd, wing;
};

struct WeatherDrop {
    float x, y, spd;
};

struct NavalGame {
    int stage = 1;
    int biomeIdx = 0;
    int gridN = 7;

    Ship enemyShips[MAX_SHIPS];
    int enemyShipCount = 0;
    Ship playerShips[MAX_SHIPS];
    int playerShipCount = 0;

    SeaFeature features[MAX_FEATURES];
    int featureCount = 0;

    uint8_t enemyFog[MAX_GRID][MAX_GRID];
    uint8_t playerHits[MAX_GRID][MAX_GRID];

    int charges[6];
    int enemyCharges[6];
    int enemySpecialCd = 1;
    WeaponType activeWeapon = W_CANNON;

    bool showPlayerOnBot = false;
    bool autoReturnEnemy = false;
    bool playerTurn = true;
    int status = 0; // 0=PLAYING, 1=VICTORY, 2=DEFEAT
    int enemyDelayFrames = 0;
    int returnDelayFrames = 0;

    int cursorC = 3, cursorR = 3;
    int hitStreak = 0, turnHits = 0, enemyTurnNum = 0;
    int shotsFired = 0, totalHits = 0, score = 0;

    float timeSec = 0.0f;
    float wxPhase = 0.0f;
    float radarDeg = 0.0f;
    float shakeMag = 0.0f;
    float alertFlash = 0.0f;
    float lightningFlash = 0.0f;
    float nextLightning = 5.0f;
    float nextWildlifeSfx = 9.0f;

    char ticker[48];

    Missile missiles[MAX_MISSILES];
    Torpedo torps[MAX_TORPS];
    JetFlight jets[MAX_JETS];
    SatSweep sat;
    VisualFx fx[MAX_FX];
    MarineCritter marine[MAX_MARINE];
    SkyBird birds[MAX_BIRDS];
    WeatherDrop drops[MAX_DROPS];

    int gridForStage(int st) const {
        if (st <= 4) return 7;
        if (st <= 14) return 8;
        return 9;
    }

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
            specs[nSpec++] = {SH_DESTROYER, "DESTROYER", 4};
            specs[nSpec++] = {SH_SUBMARINE, "SUBMARINE", 3};
            specs[nSpec++] = {SH_CORVETTE,  "CORVETTE",  2};
            specs[nSpec++] = {SH_GUNBOAT,   "GUNBOAT",   1};
        } else if (stage <= 10) {
            specs[nSpec++] = {SH_CARRIER,   "CARRIER",   4};
            specs[nSpec++] = {SH_DESTROYER, "DESTROYER", 3};
            specs[nSpec++] = {SH_SUBMARINE, "SUBMARINE", 3};
            specs[nSpec++] = {SH_CORVETTE,  "CORVETTE",  2};
            specs[nSpec++] = {SH_GUNBOAT,   "GUNBOAT",   1};
        } else {
            specs[nSpec++] = {SH_CARRIER,    "CARRIER",    5};
            specs[nSpec++] = {SH_BATTLESHIP, "BATTLESHIP", 4};
            specs[nSpec++] = {SH_DESTROYER,  "DESTROYER",  3};
            specs[nSpec++] = {SH_SUBMARINE,  "SUBMARINE",  3};
            specs[nSpec++] = {SH_CORVETTE,   "CORVETTE",   2};
            specs[nSpec++] = {SH_GUNBOAT,    "GUNBOAT",    1};
        }

        for (int retry = 0; retry < 30; ++retry) {
            bool occ[MAX_GRID][MAX_GRID] = {};
            outCnt = 0;
            bool okAll = true;
            for (int i = 0; i < nSpec; ++i) {
                bool placed = false;
                for (int att = 0; att < 140; ++att) {
                    bool h = (rndInt(2) == 0);
                    int maxC = h ? (gridN - specs[i].len + 1) : gridN;
                    int maxR = h ? gridN : (gridN - specs[i].len + 1);
                    int c0 = rndInt(maxC);
                    int r0 = rndInt(maxR);
                    bool ok = true;
                    for (int k = 0; k < specs[i].len && ok; ++k) {
                        int cc = h ? (c0 + k) : c0;
                        int rr = h ? r0 : (r0 + k);
                        for (int dr = -1; dr <= 1 && ok; ++dr) {
                            for (int dc = -1; dc <= 1; ++dc) {
                                int nc = cc + dc, nr = rr + dr;
                                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && occ[nr][nc]) { ok = false; break; }
                            }
                        }
                    }
                    if (ok) {
                        for (int k = 0; k < specs[i].len; ++k) {
                            int cc = h ? (c0 + k) : c0;
                            int rr = h ? r0 : (r0 + k);
                            occ[rr][cc] = true;
                        }
                        outArr[outCnt++] = {i, specs[i].cls, specs[i].nm, specs[i].len, c0, r0, h, 0.0f};
                        placed = true;
                        break;
                    }
                }
                if (!placed) { okAll = false; break; }
            }
            if (okAll) return;
        }
        outCnt = 0;
        for (int i = 0; i < nSpec; ++i) {
            int r = (i * 2 < gridN) ? (i * 2) : (gridN - 1);
            outArr[outCnt++] = {i, specs[i].cls, specs[i].nm, specs[i].len, 0, r, true, 0.0f};
        }
    }

    void tryRotatePlayerShip(int c, int r) {
        if (shotsFired > 0 || status != 0) return;
        int idx = -1;
        for (int i = 0; i < playerShipCount; ++i) {
            if (shipContains(playerShips[i], c, r)) { idx = i; break; }
        }
        if (idx < 0) return;
        Ship& s = playerShips[idx];
        if (s.len <= 1) { s.horiz = !s.horiz; playRawSfx(fbCrate, sizeof(fbCrate), 11025, 70); return; }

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
            int cc = nh ? (nc0 + k) : nc0;
            int rr = nh ? nr0 : (nr0 + k);
            for (int dr = -1; dr <= 1 && ok; ++dr) {
                for (int dc = -1; dc <= 1; ++dc) {
                    int tc = cc + dc, tr = rr + dr;
                    if (tc >= 0 && tc < gridN && tr >= 0 && tr < gridN && occ[tr][tc]) { ok = false; break; }
                }
            }
        }
        if (ok) {
            s.c0 = nc0; s.r0 = nr0; s.horiz = nh;
            playRawSfx(fbCrate, sizeof(fbCrate), 11025, 75);
            setTicker("SHIP ROTATED!");
        }
    }

    void spawnFx(bool onPlayer, int kind, float gx, float gy, float scale = 1.0f, bool enemyTint = false) {
        for (int i = 0; i < MAX_FX; ++i) {
            if (!fx[i].active) {
                fx[i] = {true, onPlayer, kind, gx, gy, 0.0f, scale, enemyTint};
                return;
            }
        }
    }

    void initStage(int newStage) {
        stage = newStage;
        if (stage < 1) stage = 1;
        biomeIdx = (stage - 1) % 10;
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

        featureCount = 0;
        int minesToPlace = (stage >= 2) ? 2 : 1;
        int cratesToPlace = 1;
        for (int tries = 0; tries < 80 && (minesToPlace > 0 || cratesToPlace > 0) && featureCount < MAX_FEATURES; ++tries) {
            int c = rndInt(gridN), r = rndInt(gridN);
            bool busy = false;
            for (int i = 0; i < enemyShipCount; ++i) if (shipContains(enemyShips[i], c, r)) busy = true;
            for (int i = 0; i < featureCount; ++i) if (features[i].c == c && features[i].r == r) busy = true;
            if (busy) continue;
            if (minesToPlace > 0) { features[featureCount++] = {c, r, 0, false, false, 99}; minesToPlace--; }
            else if (cratesToPlace > 0) { features[featureCount++] = {c, r, 1, false, true, 9}; cratesToPlace--; }
        }

        charges[W_CANNON]  = 99;
        charges[W_SONAR]   = 1;
        charges[W_TORPEDO] = 1;
        charges[W_SALVO]   = (stage >= 2) ? 1 : 0;
        charges[W_JETS]    = (stage >= 3) ? 1 : 0;
        charges[W_SAT]     = (stage >= 4) ? 1 : 0;
        activeWeapon = W_CANNON;

        enemyCharges[W_SONAR]   = (stage >= 3) ? 1 : 0;
        enemyCharges[W_TORPEDO] = (stage >= 4) ? 1 : 0;
        enemyCharges[W_SALVO]   = (stage >= 5) ? 1 : 0;
        enemyCharges[W_JETS]    = (stage >= 6) ? 1 : 0;
        enemyCharges[W_SAT]     = (stage >= 7) ? 1 : 0;
        enemySpecialCd = 2;

        showPlayerOnBot = false;
        autoReturnEnemy = false;
        playerTurn = true;
        status = 0;
        enemyDelayFrames = 0;
        returnDelayFrames = 0;
        cursorC = gridN / 2; cursorR = gridN / 2;
        hitStreak = 0; turnHits = 0; enemyTurnNum = 0;
        shotsFired = 0; totalHits = 0; score = 0;
        alertFlash = 0.0f; shakeMag = 0.0f;

        for (int i = 0; i < MAX_MARINE; ++i) {
            marine[i] = {rndF(), rndF(), rndF() * 6.28f, 0.014f + rndF() * 0.020f, i % 5, rndF() * 6.28f};
        }
        for (int i = 0; i < MAX_BIRDS; ++i) {
            birds[i] = {rndF(), rndF(), rndF() * 6.28f, 0.042f + rndF() * 0.022f, rndF() * 6.28f};
        }
        for (int i = 0; i < MAX_DROPS; ++i) {
            drops[i] = {rndF(), rndF(), 0.28f + rndF() * 0.35f};
        }
        setTicker("BATTLE STATIONS - TAP GRID TO FIRE!");
        playRadio(sfx_rad_start, 2, 118);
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
                missiles[i] = {true, enemy, salvo, sx, sy, tc + 0.5f, tr + 0.5f, tc, tr, 0.0f, salvo ? 0.58f : 0.48f};
                return;
            }
        }
    }

    void resolvePlayerImpacts(const int* cols, const int* rows, int count, bool fromSpecial) {
        int qC[MAX_GRID * MAX_GRID], qR[MAX_GRID * MAX_GRID];
        bool vis[MAX_GRID][MAX_GRID] = {};
        int qHead = 0, qTail = 0;
        for (int i = 0; i < count; ++i) {
            if (cols[i] >= 0 && cols[i] < gridN && rows[i] >= 0 && rows[i] < gridN) {
                qC[qTail] = cols[i]; qR[qTail] = rows[i]; qTail++;
            }
        }

        for (int i = 0; i < featureCount; ++i) {
            if (!features[i].triggered && features[i].kind == 1) {
                if (--features[i].turnsLeft <= 0) features[i].triggered = true;
            }
        }

        bool anyHit = false, anyMine = false, anyCrate = false, sunkAny = false;
        const char* sunkName = nullptr;

        while (qHead < qTail) {
            int tc = qC[qHead], tr = qR[qHead]; qHead++;
            if (vis[tr][tc]) continue;
            vis[tr][tc] = true;

            for (int f = 0; f < featureCount; ++f) {
                if (!features[f].triggered && features[f].c == tc && features[f].r == tr) {
                    features[f].triggered = true;
                    if (features[f].kind == 0) {
                        anyMine = true;
                        spawnFx(false, 0, tc + 0.5f, tr + 0.5f, 1.4f);
                        for (int dr = -1; dr <= 1; ++dr) {
                            for (int dc = -1; dc <= 1; ++dc) {
                                int nc = tc + dc, nr = tr + dr;
                                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && !vis[nr][nc]) {
                                    qC[qTail] = nc; qR[qTail] = nr; qTail++;
                                }
                            }
                        }
                    } else {
                        anyCrate = true;
                        score += 300;
                        playRawSfx(fbCrate, sizeof(fbCrate), 11025, 110);
                        bool repaired = false;
                        for (int s = 0; s < playerShipCount && !repaired; ++s) {
                            if (isShipSunk(playerShips[s], playerHits)) continue;
                            for (int k = 0; k < playerShips[s].len; ++k) {
                                int pc = playerShips[s].horiz ? (playerShips[s].c0 + k) : playerShips[s].c0;
                                int pr = playerShips[s].horiz ? playerShips[s].r0 : (playerShips[s].r0 + k);
                                if (playerHits[pr][pc] == 2) {
                                    playerHits[pr][pc] = 0;
                                    repaired = true;
                                    setTicker("CRATE: HULL REPAIRED!");
                                    break;
                                }
                            }
                        }
                        if (!repaired) {
                            int wPick = 1 + rndInt(5);
                            if (charges[wPick] < 2) charges[wPick]++;
                            setTicker("CRATE: +1 SPECIAL WEAPON!");
                        }
                    }
                }
            }

            int hitIdx = -1;
            for (int s = 0; s < enemyShipCount; ++s) {
                if (shipContains(enemyShips[s], tc, tr)) { hitIdx = s; break; }
            }
            if (hitIdx >= 0) {
                if (enemyFog[tr][tc] != 2) totalHits++;
                enemyFog[tr][tc] = 2;
                anyHit = true;
                bool sunk = isShipSunk(enemyShips[hitIdx], enemyFog);
                if (sunk) {
                    sunkAny = true;
                    sunkName = enemyShips[hitIdx].name;
                    if (enemyShips[hitIdx].sinkAnim == 0.0f) enemyShips[hitIdx].sinkAnim = 0.01f;
                }
                score += (sunk ? 250 : 100) * (1 + (hitStreak < 3 ? hitStreak : 3));
                spawnFx(false, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.45f : 1.0f);
                shakeMag = sunk ? 5.5f : 3.0f;
            } else {
                if (enemyFog[tr][tc] != 2) enemyFog[tr][tc] = 1;
                spawnFx(false, 1, tc + 0.5f, tr + 0.5f, 1.0f);
            }
        }

        bool allDead = true;
        for (int s = 0; s < enemyShipCount; ++s) {
            if (!isShipSunk(enemyShips[s], enemyFog)) { allDead = false; break; }
        }
        if (allDead) {
            status = 1;
            score += stage * 50;
            playAssetSfx(sfx_win, 118, fbCrate, sizeof(fbCrate), 11025);
            playRadio(sfx_rad_sunk, 4, 124);
            setTicker("VICTORY! TAP OR PRESS A FOR NEXT STAGE");
            return;
        }

        if (anyHit || anyMine || anyCrate) {
            if (anyHit) {
                hitStreak++;
                turnHits++;
                if (hitStreak == 3 && charges[W_SONAR] < 2) charges[W_SONAR]++;
                if (hitStreak == 4 && charges[W_SALVO] < 2) charges[W_SALVO]++;
                if (hitStreak == 5 && charges[W_JETS] < 2) charges[W_JETS]++;
                if (hitStreak == 6 && charges[W_SAT] < 2) charges[W_SAT]++;
                if (sunkAny && charges[W_TORPEDO] < 2) charges[W_TORPEDO]++;
            }
            if (sunkAny || anyMine) {
                playRawSfx(fbHit, sizeof(fbHit), 9500, 118);
                playAssetSfx(sfx_sink_groan, 112);
                playRadio(anyMine ? sfx_rad_mine : sfx_rad_sunk, 3, 124);
            } else if (anyHit) {
                playRawSfx(fbHit, sizeof(fbHit), 11025, 114);
                if (hitStreak >= 2) playRadio(sfx_rad_streak, 2, 120);
                else playRadio((rndInt(2) == 0) ? sfx_rad_hit1 : sfx_rad_hit2, 2, 118);
            } else if (anyCrate) {
                playRadio(sfx_rad_crate, 2, 116);
            }

            if (anyMine) {
                setTicker("SEA MINE 3X3 BLAST! ENEMY RETURNS FIRE");
                startEnemyTurn();
            } else if (fromSpecial) {
                setTicker(sunkAny ? "SPECIAL SINK! ENEMY TURN..." : "STRIKE COMPLETE! ENEMY TURN...");
                startEnemyTurn();
            } else if (anyHit && turnHits < 2) {
                char buf[48];
                if (sunkAny && sunkName) std::snprintf(buf, sizeof(buf), "SUNK %s! +1 BONUS SHOT", sunkName);
                else std::snprintf(buf, sizeof(buf), "DIRECT HIT! STREAK X%d - BONUS SHOT", hitStreak);
                setTicker(buf);
            } else {
                setTicker("DOUBLE HIT! ENEMY RETURNING FIRE...");
                startEnemyTurn();
            }
        } else {
            hitStreak = 0;
            turnHits = 0;
            playAssetSfx(sfx_splash, 102);
            if (rndInt(100) < 55) playRadio(sfx_rad_miss, 1, 108);
            setTicker("SPLASH MISS! ENEMY RETURNING FIRE...");
            startEnemyTurn();
        }
    }

    void resolveEnemyImpacts(const int* cols, const int* rows, int count, bool finishTurn) {
        alertFlash = 1.0f;
        bool anyHit = false, sunkAny = false;
        for (int i = 0; i < count; ++i) {
            int tc = cols[i], tr = rows[i];
            if (tc < 0 || tc >= gridN || tr < 0 || tr >= gridN) continue;
            int hitIdx = -1;
            for (int s = 0; s < playerShipCount; ++s) {
                if (shipContains(playerShips[s], tc, tr)) { hitIdx = s; break; }
            }
            if (hitIdx >= 0) {
                playerHits[tr][tc] = 2;
                anyHit = true;
                bool sunk = isShipSunk(playerShips[hitIdx], playerHits);
                if (sunk) {
                    sunkAny = true;
                    if (playerShips[hitIdx].sinkAnim == 0.0f) playerShips[hitIdx].sinkAnim = 0.01f;
                }
                spawnFx(true, 0, tc + 0.5f, tr + 0.5f, sunk ? 1.45f : 1.0f);
                shakeMag = sunk ? 5.5f : 3.2f;
            } else {
                if (playerHits[tr][tc] == 0 || playerHits[tr][tc] == 3) playerHits[tr][tc] = 1;
                spawnFx(true, 1, tc + 0.5f, tr + 0.5f, 1.0f);
            }
        }
        if (anyHit) {
            playRawSfx(fbHit, sizeof(fbHit), sunkAny ? 9000 : 10800, 118);
            if (sunkAny) playAssetSfx(sfx_sink_groan, 114);
            playRadio(sunkAny ? sfx_rad_panic_sunk : sfx_rad_panic_hit, sunkAny ? 4 : 3, 126);
            setTicker(sunkAny ? "MAYDAY! ENEMY SUNK YOUR WARSHIP!" : "WARNING! YOUR FLEET TOOK A HIT!");
            bool allLost = true;
            for (int s = 0; s < playerShipCount; ++s) {
                if (!isShipSunk(playerShips[s], playerHits)) { allLost = false; break; }
            }
            if (allLost) {
                status = 2;
                playAssetSfx(sfx_lose, 118);
                setTicker("DEFEAT! TAP OR PRESS A TO RETRY");
                return;
            }
        } else {
            playAssetSfx(sfx_splash, 92);
            setTicker("ENEMY MISSED! YOUR TURN TO FIRE");
        }
        if (finishTurn) {
            turnHits = 0;
            if (autoReturnEnemy) returnDelayFrames = 32;
            else playerTurn = true;
        }
    }

    void startEnemyTurn() {
        playerTurn = false;
        enemyDelayFrames = 26;
    }

    void executeEnemyTurn() {
        if (status != 0) return;
        enemyTurnNum++;
        if (enemySpecialCd > 0) enemySpecialCd--;

        bool forbidden[MAX_GRID][MAX_GRID] = {};
        bool sunkCell[MAX_GRID][MAX_GRID] = {};
        int remLens[MAX_SHIPS], remCnt = 0;

        for (int s = 0; s < playerShipCount; ++s) {
            if (isShipSunk(playerShips[s], playerHits)) {
                for (int k = 0; k < playerShips[s].len; ++k) {
                    int sc = playerShips[s].horiz ? (playerShips[s].c0 + k) : playerShips[s].c0;
                    int sr = playerShips[s].horiz ? playerShips[s].r0 : (playerShips[s].r0 + k);
                    sunkCell[sr][sc] = true;
                    for (int dr = -1; dr <= 1; ++dr) {
                        for (int dc = -1; dc <= 1; ++dc) {
                            int nc = sc + dc, nr = sr + dr;
                            if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN) forbidden[nr][nc] = true;
                        }
                    }
                }
            } else {
                remLens[remCnt++] = playerShips[s].len;
            }
        }
        for (int r = 0; r < gridN; ++r)
            for (int c = 0; c < gridN; ++c)
                if (playerHits[r][c] == 1) forbidden[r][c] = true;

        int heat[MAX_GRID][MAX_GRID] = {};
        int activeHits = 0;
        for (int r = 0; r < gridN; ++r)
            for (int c = 0; c < gridN; ++c)
                if (playerHits[r][c] == 2 && !sunkCell[r][c]) activeHits++;

        for (int li = 0; li < remCnt; ++li) {
            int len = remLens[li];
            for (int r = 0; r < gridN; ++r) {
                for (int c0 = 0; c0 <= gridN - len; ++c0) {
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
            }
            if (len <= 1) continue;
            for (int c = 0; c < gridN; ++c) {
                for (int r0 = 0; r0 <= gridN - len; ++r0) {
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
        }
        for (int r = 0; r < gridN; ++r) {
            for (int c = 0; c < gridN; ++c) {
                if (playerHits[r][c] == 3) heat[r][c] += 220;
                else if (playerHits[r][c] == 0 && activeHits == 0 && ((c + r) & 1) == 0) heat[r][c] += 3;
            }
        }

        if (enemySpecialCd <= 0 && enemyTurnNum >= 2 && rndInt(100) < 42) {
            if (enemyCharges[W_SONAR] > 0 && activeHits == 0) {
                enemyCharges[W_SONAR]--; enemySpecialCd = 3;
                int bc = gridN / 2, br = gridN / 2, bsum = -1;
                for (int r = 1; r < gridN - 1; ++r) for (int c = 1; c < gridN - 1; ++c) {
                    int sm = 0;
                    for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) sm += heat[r + dr][c + dc];
                    if (sm > bsum) { bsum = sm; bc = c; br = r; }
                }
                spawnFx(true, 2, bc + 0.5f, br + 0.5f, 1.2f, true);
                playAssetSfx(sfx_sonar_echo, 108);
                playRadio(sfx_rad_alert, 3, 120);
                for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                    int nc = bc + dc, nr = br + dr;
                    if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && playerHits[nr][nc] == 0) {
                        bool hasS = false;
                        for (int s = 0; s < playerShipCount; ++s) if (shipContains(playerShips[s], nc, nr)) hasS = true;
                        playerHits[nr][nc] = hasS ? 3 : 1;
                    }
                }
                setTicker("ALERT! ENEMY SONAR SCANNED YOUR FLEET!");
                turnHits = 0; playerTurn = true;
                return;
            }
            if (enemyCharges[W_TORPEDO] > 0) {
                enemyCharges[W_TORPEDO]--; enemySpecialCd = 3;
                int bc = 0, bsc = -1;
                for (int c = 0; c < gridN; ++c) {
                    int sm = 0; for (int r = 0; r < gridN; ++r) sm += heat[r][c];
                    if (sm > bsc) { bsc = sm; bc = c; }
                }
                int hitRow = -1;
                for (int r = 0; r < gridN; ++r) {
                    if (playerHits[r][bc] != 2) {
                        for (int s = 0; s < playerShipCount; ++s) if (shipContains(playerShips[s], bc, r)) { hitRow = r; break; }
                    }
                    if (hitRow >= 0) break;
                }
                torps[0] = {true, true, bc, -0.2f, (hitRow >= 0) ? hitRow : (gridN - 1), (hitRow >= 0)};
                playRawSfx(fbTorp, sizeof(fbTorp), 9800, 110);
                playRadio(sfx_rad_alert, 3, 120);
                setTicker("ALERT! ENEMY TORPEDO INBOUND!");
                return;
            }
            if (enemyCharges[W_JETS] > 0) {
                enemyCharges[W_JETS]--; enemySpecialCd = 3;
                int br = 0, bsc = -1;
                for (int r = 0; r < gridN; ++r) {
                    int sm = 0; for (int c = 0; c < gridN; ++c) sm += heat[r][c];
                    if (sm > bsc) { bsc = sm; br = r; }
                }
                JetFlight jf = {true, true, br, {}, 0, 0.0f};
                for (int c = gridN - 1; c >= 0 && jf.pendingCount < 4; --c) {
                    if (playerHits[br][c] == 0 || playerHits[br][c] == 3) jf.pendingCols[jf.pendingCount++] = c;
                }
                if (jf.pendingCount > 0) {
                    jets[0] = jf;
                    playAssetSfx(sfx_jet_fly, 115);
                    playRadio(sfx_rad_alert, 3, 122);
                    setTicker("AIR RAID! ENEMY STEALTH JETS!");
                    return;
                }
            }
        }

        int shotCnt = (stage >= 6 && (enemyTurnNum % 3 == 0)) ? 2 : 1;
        bool picked[MAX_GRID][MAX_GRID] = {};
        int launched = 0;
        for (int sh = 0; sh < shotCnt; ++sh) {
            int bestV = -1, bc = -1, br = -1, ties = 0;
            for (int r = 0; r < gridN; ++r) {
                for (int c = 0; c < gridN; ++c) {
                    if (picked[r][c] || (playerHits[r][c] != 0 && playerHits[r][c] != 3)) continue;
                    int v = heat[r][c];
                    if (v > bestV) { bestV = v; bc = c; br = r; ties = 1; }
                    else if (v == bestV && rndInt(++ties) == 0) { bc = c; br = r; }
                }
            }
            if (bc >= 0) {
                picked[br][bc] = true;
                spawnMissile(gridN * (0.35f + sh * 0.30f), -0.5f, bc, br, true, shotCnt > 1);
                launched++;
            }
        }
        if (launched > 0) {
            playRawSfx(fbCannon, sizeof(fbCannon), 10200, 96);
            if (shotCnt > 1) playRadio(sfx_rad_alert, 2, 118);
            alertFlash = 0.8f;
        } else {
            playerTurn = true;
        }
    }

    void fireAtCell(int c, int r) {
        if (status != 0) { initStage(status == 1 ? stage + 1 : stage); return; }
        if (showPlayerOnBot) { tryRotatePlayerShip(c, r); return; }
        if (!playerTurn || hasActiveProjectiles()) return;
        if (c < 0 || c >= gridN || r < 0 || r >= gridN) return;

        if (activeWeapon == W_SONAR && charges[W_SONAR] > 0) {
            charges[W_SONAR]--; activeWeapon = W_CANNON;
            spawnFx(false, 2, c + 0.5f, r + 0.5f, 1.3f);
            playAssetSfx(sfx_sonar_echo, 114);
            playRadio(sfx_rad_recon, 2, 118);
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
            char buf[48]; std::snprintf(buf, sizeof(buf), "SONAR: %d CONTACTS + MINES REVEALED", found);
            setTicker(buf);
            return;
        }
        if (activeWeapon == W_TORPEDO && charges[W_TORPEDO] > 0) {
            charges[W_TORPEDO]--; activeWeapon = W_CANNON; shotsFired++;
            int hitRow = -1;
            for (int rr = gridN - 1; rr >= 0; --rr) {
                if (enemyFog[rr][c] != 2) {
                    for (int s = 0; s < enemyShipCount; ++s) if (shipContains(enemyShips[s], c, rr)) { hitRow = rr; break; }
                }
                if (hitRow >= 0) break;
            }
            torps[0] = {true, false, c, (float)gridN, (hitRow >= 0) ? hitRow : 0, (hitRow >= 0)};
            playRawSfx(fbTorp, sizeof(fbTorp), 11025, 114);
            playRadio(sfx_rad_torp, 2, 118);
            setTicker("TORPEDO AWAY IN COLUMN!");
            return;
        }
        if (activeWeapon == W_SALVO && charges[W_SALVO] > 0) {
            const int dcs[5] = {0, -1, 1, 0, 0};
            const int drs[5] = {0, 0, 0, -1, 1};
            int cnt = 0;
            for (int k = 0; k < 5; ++k) {
                int nc = c + dcs[k], nr = r + drs[k];
                if (nc >= 0 && nc < gridN && nr >= 0 && nr < gridN && (enemyFog[nr][nc] == 0 || enemyFog[nr][nc] == 3)) {
                    spawnMissile(gridN * (0.20f + cnt * 0.15f), gridN + 0.5f, nc, nr, false, true);
                    cnt++;
                }
            }
            if (cnt > 0) {
                charges[W_SALVO]--; activeWeapon = W_CANNON; shotsFired++;
                playRawSfx(fbCannon, sizeof(fbCannon), 11800, 115);
                playRadio(sfx_rad_salvo, 2, 120);
                setTicker("5-ROCKET CROSS SALVO LAUNCHED!");
            }
            return;
        }
        if (activeWeapon == W_JETS && charges[W_JETS] > 0) {
            JetFlight jf = {true, false, r, {}, 0, 0.0f};
            for (int cc = 0; cc < gridN && jf.pendingCount < 4; ++cc) {
                if (enemyFog[r][cc] == 0 || enemyFog[r][cc] == 3) jf.pendingCols[jf.pendingCount++] = cc;
            }
            if (jf.pendingCount > 0) {
                charges[W_JETS]--; activeWeapon = W_CANNON; shotsFired++;
                jets[0] = jf;
                playAssetSfx(sfx_jet_fly, 118);
                playRadio(sfx_rad_jets, 2, 120);
                setTicker("TWIN FIGHTER JETS INBOUND!");
            }
            return;
        }

        if (enemyFog[r][c] == 1 || enemyFog[r][c] == 2) return;
        shotsFired++;
        playRawSfx(fbCannon, sizeof(fbCannon), 11025, 105);
        if (rndInt(100) < 40) playRadio(sfx_rad_launch, 1, 108);
        spawnMissile(gridN * 0.5f, gridN + 0.5f, c, r, false, false);
    }

    void triggerSatellite() {
        if (status != 0 || !playerTurn || charges[W_SAT] <= 0 || sat.active) return;
        charges[W_SAT]--;
        activeWeapon = W_CANNON;
        showPlayerOnBot = false;
        sat = {true, false, false, 0.0f};
        playAssetSfx(sfx_sonar_echo, 114);
        playRadio(sfx_rad_recon, 2, 118);
        setTicker("ORBITAL SATELLITE SCANNING...");
    }

    void stepSim(float dt) {
        timeSec += dt;
        wxPhase += dt * 0.032f;
        radarDeg = fmodf(radarDeg + dt * 95.0f, 360.0f);
        if (shakeMag > 0.05f) shakeMag *= 0.86f; else shakeMag = 0.0f;
        if (alertFlash > 0.0f) alertFlash = fmaxf(0.0f, alertFlash - dt * 1.8f);
        if (lightningFlash > 0.0f) lightningFlash = fmaxf(0.0f, lightningFlash - dt * 3.5f);
        if (gRadioFramesLeft > 0) {
            if (--gRadioFramesLeft == 0) gRadioCurPrio = 0;
        }

        WeatherType curWx = BIOMES[biomeIdx].wxCycle[((int)wxPhase) & 3];
        syncAmbience(curWx == WX_STORM);

        if (curWx == WX_STORM) {
            nextLightning -= dt;
            if (nextLightning <= 0.0f) {
                lightningFlash = 1.0f;
                nextLightning = 4.0f + rndF() * 6.0f;
            }
        }
        nextWildlifeSfx -= dt;
        if (nextWildlifeSfx <= 0.0f) {
            nextWildlifeSfx = 11.0f + rndF() * 9.0f;
            if (rndInt(2) == 0) playAssetSfx(sfx_seagull, 52);
            else playAssetSfx(sfx_whale, 56);
        }

        if (enemyDelayFrames > 0) {
            if (--enemyDelayFrames == 0) executeEnemyTurn();
        }
        if (returnDelayFrames > 0) {
            if (--returnDelayFrames == 0) {
                showPlayerOnBot = false; autoReturnEnemy = false; playerTurn = true;
            }
        }

        for (int i = 0; i < enemyShipCount; ++i)
            if (enemyShips[i].sinkAnim > 0.0f && enemyShips[i].sinkAnim < 1.0f)
                enemyShips[i].sinkAnim = fminf(1.0f, enemyShips[i].sinkAnim + dt * 0.45f);
        for (int i = 0; i < playerShipCount; ++i)
            if (playerShips[i].sinkAnim > 0.0f && playerShips[i].sinkAnim < 1.0f)
                playerShips[i].sinkAnim = fminf(1.0f, playerShips[i].sinkAnim + dt * 0.45f);

        int pCols[MAX_MISSILES], pRows[MAX_MISSILES], pCnt = 0;
        bool pSalvo = false;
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
                torps[i].gy -= dt * 7.5f;
                if (torps[i].gy <= torps[i].stopRow + 0.5f) {
                    torps[i].active = false;
                    int tc = torps[i].col, tr = torps[i].stopRow;
                    resolvePlayerImpacts(&tc, &tr, 1, true);
                }
            } else {
                torps[i].gy += dt * 7.5f;
                if (torps[i].gy >= torps[i].stopRow + 0.5f) {
                    torps[i].active = false;
                    int tc = torps[i].col, tr = torps[i].stopRow;
                    resolveEnemyImpacts(&tc, &tr, 1, true);
                }
            }
        }

        for (int i = 0; i < MAX_JETS; ++i) {
            if (!jets[i].active) continue;
            jets[i].prog += dt * 0.95f;
            float jetX = jets[i].enemy ? ((1.0f - jets[i].prog) * (gridN + 2.0f) - 1.0f) : (jets[i].prog * (gridN + 2.0f) - 1.0f);
            for (int k = 0; k < jets[i].pendingCount; ++k) {
                int col = jets[i].pendingCols[k];
                if (col < 0) continue;
                bool pass = jets[i].enemy ? (jetX <= col + 0.5f) : (jetX >= col + 0.5f);
                if (pass) {
                    jets[i].pendingCols[k] = -1;
                    int tr = jets[i].row;
                    if (jets[i].enemy) resolveEnemyImpacts(&col, &tr, 1, false);
                    else {
                        bool hasS = false;
                        for (int s = 0; s < enemyShipCount; ++s) if (shipContains(enemyShips[s], col, tr)) hasS = true;
                        if (hasS) {
                            if (enemyFog[tr][col] != 2) totalHits++;
                            enemyFog[tr][col] = 2; score += 120;
                            spawnFx(false, 0, col + 0.5f, tr + 0.5f, 1.15f);
                            playRawSfx(fbHit, sizeof(fbHit), 11025, 110);
                        } else {
                            if (enemyFog[tr][col] != 2) enemyFog[tr][col] = 1;
                            spawnFx(false, 1, col + 0.5f, tr + 0.5f, 0.95f);
                        }
                    }
                }
            }
            if (jets[i].prog >= 1.0f) {
                bool wasEnemy = jets[i].enemy;
                jets[i].active = false;
                if (wasEnemy) { turnHits = 0; playerTurn = true; }
                else {
                    bool allDead = true;
                    for (int s = 0; s < enemyShipCount; ++s) {
                        if (isShipSunk(enemyShips[s], enemyFog) && enemyShips[s].sinkAnim == 0.0f) enemyShips[s].sinkAnim = 0.01f;
                        if (!isShipSunk(enemyShips[s], enemyFog)) allDead = false;
                    }
                    if (allDead) {
                        status = 1; playAssetSfx(sfx_win, 118); playRadio(sfx_rad_sunk, 4, 124);
                        setTicker("VICTORY! TAP OR PRESS A FOR NEXT STAGE");
                    } else startEnemyTurn();
                }
            }
        }

        if (sat.active) {
            sat.prog += dt * 0.72f;
            if (!sat.doneReveal && sat.prog >= 0.52f) {
                sat.doneReveal = true;
                int revealed = 0;
                for (int s = 0; s < enemyShipCount && revealed < 2; ++s) {
                    for (int k = 0; k < enemyShips[s].len && revealed < 2; ++k) {
                        int sc = enemyShips[s].horiz ? (enemyShips[s].c0 + k) : enemyShips[s].c0;
                        int sr = enemyShips[s].horiz ? enemyShips[s].r0 : (enemyShips[s].r0 + k);
                        if (enemyFog[sr][sc] == 0) {
                            enemyFog[sr][sc] = 3;
                            spawnFx(false, 2, sc + 0.5f, sr + 0.5f, 0.85f);
                            revealed++;
                        }
                    }
                }
                setTicker("SATELLITE LOCKED 2 ENEMY TARGETS!");
            }
            if (sat.prog >= 1.0f) sat.active = false;
        }

        for (int i = 0; i < MAX_FX; ++i) {
            if (!fx[i].active) continue;
            fx[i].prog += dt * (fx[i].kind == 2 ? 0.85f : 1.55f);
            if (fx[i].prog >= 1.0f) fx[i].active = false;
        }

        for (int i = 0; i < MAX_MARINE; ++i) {
            marine[i].ang += sinf(timeSec * 0.7f + marine[i].phase) * 0.28f * dt;
            marine[i].x += cosf(marine[i].ang) * marine[i].spd * dt;
            marine[i].y += sinf(marine[i].ang) * marine[i].spd * dt;
            if (marine[i].x < 0.05f || marine[i].x > 0.95f) marine[i].ang = 3.14159f - marine[i].ang;
            if (marine[i].y < 0.05f || marine[i].y > 0.95f) marine[i].ang = -marine[i].ang;
        }
        for (int i = 0; i < MAX_BIRDS; ++i) {
            birds[i].wing += dt * 10.5f;
            birds[i].ang += sinf(timeSec * 0.5f + i) * 0.35f * dt;
            birds[i].x = fmodf(birds[i].x + cosf(birds[i].ang) * birds[i].spd * dt + 1.0f, 1.0f);
            birds[i].y = fmodf(birds[i].y + sinf(birds[i].ang) * birds[i].spd * dt + 1.0f, 1.0f);
        }
        for (int i = 0; i < MAX_DROPS; ++i) {
            drops[i].y = fmodf(drops[i].y + drops[i].spd * dt, 1.0f);
            drops[i].x = fmodf(drops[i].x + drops[i].spd * 0.22f * dt, 1.0f);
        }
    }
};

static NavalGame G;

// =========================================================================
// DUAL-SCREEN HD SPRITE + LIVING SEABED RENDERER (60 FPS)
// =========================================================================
static void drawOceanBoard(u16* fb, int bx, int by, int bw, int bh, bool isPlayerBoard, bool interactive) {
    const BiomeDef& bm = BIOMES[G.biomeIdx];
    WeatherType wx = bm.wxCycle[((int)G.wxPhase) & 3];
    int n = G.gridN;
    int cell = (bw < bh ? bw : bh) / n;
    int span = cell * n;
    int gx0 = bx + (bw - span) / 2;
    int gy0 = by + (bh - span) / 2;
    if (G.shakeMag > 0.2f) {
        gx0 += (int)(sinf(G.timeSec * 55.0f) * G.shakeMag);
        gy0 += (int)(cosf(G.timeSec * 47.0f) * G.shakeMag);
    }

    // 1. Real 64x64 Biome Seabed + Scrolling Ocean Surface + Sunlit Caustics!
    const NdsSprite* sb = bm.seabed;
    bool hasRealOcean = (sb && sb->valid && tex_ocean_deep.valid);
    bool showCaustics = (tex_caustics.valid && (wx == WX_CLEAR || wx == WX_SUNSET));
    int ox = (int)(G.timeSec * 12.0f);
    int oy = (int)(G.timeSec * 8.0f);
    int cxOff = (int)(G.timeSec * 16.0f);
    int cyOff = (int)(G.timeSec * 11.0f);

    if (hasRealOcean) {
        const u16* sbData = sb->data;
        const u16* ocData = tex_ocean_deep.data;
        const u16* caData = tex_caustics.data;
        for (int y = by; y < by + bh; ++y) {
            u16* row = fb + y * SCR_W;
            const u16* sbRow = sbData + ((y & 63) << 6);
            const u16* ocRow = ocData + (((y + oy) & 63) << 6);
            const u16* caRow = caData + (((y + cyOff) & 63) << 6);
            for (int x = bx; x < bx + bw; ++x) {
                u16 water = fastBlend50(sbRow[x & 63], ocRow[(x + ox) & 63]);
                if (showCaustics) water = fastAddClamped(water, caRow[(x + cxOff) & 63]);
                row[x] = water;
            }
        }
    } else {
        int tShift = ox;
        for (int y = by; y < by + bh; ++y) {
            int wb = ((y + tShift) >> 3) & 7;
            u16 baseRow = blend15(bm.deepCol, bm.midCol, (wb < 4) ? (wb * 6) : ((7 - wb) * 6));
            u16* row = fb + y * SCR_W;
            for (int x = bx; x < bx + bw; ++x) row[x] = baseRow;
        }
    }

    // 2. Real Underwater Marine Wildlife (Whales, Sharks, Mantas, Dolphins, Fish)
    int anim2 = ((int)(G.timeSec * 4.5f)) & 1;
    for (int i = 0; i < MAX_MARINE; ++i) {
        int mx = bx + (int)(G.marine[i].x * bw);
        int my = by + (int)(G.marine[i].y * bh);
        bool flip = (cosf(G.marine[i].ang) < 0.0f);
        const NdsSprite* ms = nullptr;
        switch (G.marine[i].kind) {
            case 0: ms = anim2 ? &spr_whale_1   : &spr_whale_0;   break;
            case 1: ms = anim2 ? &spr_shark_1   : &spr_shark_0;   break;
            case 2: ms = anim2 ? &spr_manta_1   : &spr_manta_0;   break;
            case 3: ms = anim2 ? &spr_dolphin_1 : &spr_dolphin_0; break;
            default: ms = &spr_fish; break;
        }
        if (ms && ms->valid) {
            blitSprite(fb, *ms, mx - ms->w / 2, my - ms->h / 2, ms->w, ms->h, false, flip, 21, bx, by, bx + bw, by + bh);
        }
    }

    // 3. Real Biome Corner Islands / Icebergs / Volcanoes
    const NdsSprite* isl = islandSpriteFor(bm.islandKind);
    if (isl && isl->valid) {
        blitSprite(fb, *isl, bx - 4, by - 4, 28, 28, false, false, 31, bx, by, bx + bw, by + bh);
        blitSprite(fb, *isl, bx + bw - 24, by + bh - 24, 26, 26, false, true, 31, bx, by, bx + bw, by + bh);
    }

    // 4. Tactical Grid Lines
    u16 gridCol = isPlayerBoard ? rgb8(85, 195, 235) : rgb8(110, 215, 250);
    for (int i = 0; i <= n; ++i) {
        fillRectA(fb, gx0 + i * cell, gy0, 1, span, gridCol, 9);
        fillRectA(fb, gx0, gy0 + i * cell, span, 1, gridCol, 9);
    }

    // 5. Real HD Warship Models (Intact & Sunk)
    const Ship* ships = isPlayerBoard ? G.playerShips : G.enemyShips;
    int sCnt = isPlayerBoard ? G.playerShipCount : G.enemyShipCount;
    const uint8_t (*board)[MAX_GRID] = isPlayerBoard ? G.playerHits : G.enemyFog;

    for (int i = 0; i < sCnt; ++i) {
        bool sunk = G.isShipSunk(ships[i], board);
        if (isPlayerBoard || sunk || G.status != 0) {
            int sx = gx0 + ships[i].c0 * cell;
            int sy = gy0 + ships[i].r0 * cell;
            int sw = ships[i].horiz ? (ships[i].len * cell) : cell;
            int sh = ships[i].horiz ? cell : (ships[i].len * cell);
            int alpha = sunk ? (int)(31.0f * (1.0f - ships[i].sinkAnim * 0.35f)) : 31;
            const NdsSprite* sp = shipSpriteFor(ships[i].cls, !isPlayerBoard, sunk);
            if (sp && sp->valid) {
                blitSprite(fb, *sp, sx + 1, sy + 1, sw - 2, sh - 2, !ships[i].horiz, false, alpha, bx, by, bx + bw, by + bh);
            } else {
                fillRectA(fb, sx + 2, sy + 2, sw - 4, sh - 4, isPlayerBoard ? rgb8(120, 150, 175) : rgb8(165, 68, 72), alpha);
            }
        }
    }

    // 6. Real Sea Mines & Supply Crates (Enemy board)
    if (!isPlayerBoard) {
        for (int i = 0; i < G.featureCount; ++i) {
            if (G.features[i].triggered) continue;
            if (!G.features[i].revealed && G.status == 0) continue;
            int fx = gx0 + G.features[i].c * cell + 1;
            int fy = gy0 + G.features[i].r * cell + 1;
            const NdsSprite& fsp = (G.features[i].kind == 0) ? spr_mine : spr_crate;
            if (fsp.valid) {
                blitSprite(fb, fsp, fx, fy, cell - 2, cell - 2, false, false, 31, bx, by, bx + bw, by + bh);
            }
        }
    }

    // 7. Cell States: Real Water Miss Rings, 4-Frame Animated Oil Fire & Sonar Locks
    static const NdsSprite* FIRE_FRAMES[4] = { &spr_fire_0, &spr_fire_1, &spr_fire_2, &spr_fire_3 };
    int fireIdx = ((int)(G.timeSec * 10.0f)) & 3;
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            uint8_t st = board[r][c];
            int cx = gx0 + c * cell;
            int cy = gy0 + r * cell;
            if (st == 1) {
                if (spr_miss_ring.valid)
                    blitSprite(fb, spr_miss_ring, cx + 2, cy + 2, cell - 4, cell - 4, false, false, 22, bx, by, bx + bw, by + bh);
                else
                    drawCircleA(fb, cx + cell / 2, cy + cell / 2, cell / 4, rgb8(190, 238, 255), 18);
            } else if (st == 2) {
                const NdsSprite* ff = FIRE_FRAMES[(fireIdx + c + r) & 3];
                if (ff->valid)
                    blitSprite(fb, *ff, cx + 1, cy + 1, cell - 2, cell - 2, false, false, 29, bx, by, bx + bw, by + bh);
                else
                    fillCircleA(fb, cx + cell / 2, cy + cell / 2, cell / 3, rgb8(255, 110, 24), 28);
            } else if (st == 3) {
                u16 lc = isPlayerBoard ? rgb8(255, 70, 90) : rgb8(46, 240, 170);
                drawRect(fb, cx + 2, cy + 2, cell - 4, cell - 4, lc);
                fillCircleA(fb, cx + cell / 2, cy + cell / 2, 2, lc, 28);
            }
        }
    }

    // 8. Real Projectiles: Cruise Missiles, Underwater Torpedoes, Fighter Jets & Orbital Satellite
    for (int i = 0; i < MAX_MISSILES; ++i) {
        if (!G.missiles[i].active || G.missiles[i].enemy != isPlayerBoard) continue;
        float p = G.missiles[i].prog;
        float mgx = G.missiles[i].sx + (G.missiles[i].tx - G.missiles[i].sx) * p;
        float mgy = G.missiles[i].sy + (G.missiles[i].ty - G.missiles[i].sy) * p;
        float arc = sinf(p * 3.14159f) * 20.0f;
        int sx = gx0 + (int)(mgx * cell);
        int sy = gy0 + (int)(mgy * cell - arc);
        fillCircleA(fb, sx, sy + (int)arc, 3, rgb8(4, 14, 24), 14);
        const NdsSprite& msp = G.missiles[i].enemy ? spr_missile_e : spr_missile_p;
        if (msp.valid)
            blitSprite(fb, msp, sx - 4, sy - 8, 8, 16, true, G.missiles[i].enemy, 31, bx, by, bx + bw, by + bh);
        else
            fillCircleA(fb, sx, sy, 3, rgb8(255, 210, 70), 31);
    }
    for (int i = 0; i < MAX_TORPS; ++i) {
        if (!G.torps[i].active || G.torps[i].enemy != isPlayerBoard) continue;
        int tx = gx0 + (int)((G.torps[i].col + 0.5f) * cell);
        int ty = gy0 + (int)(G.torps[i].gy * cell);
        fillRectA(fb, tx - 1, ty + (G.torps[i].enemy ? -12 : 4), 3, 10, rgb8(210, 250, 255), 18);
        const NdsSprite& tsp = G.torps[i].enemy ? spr_torp_e : spr_torp_p;
        if (tsp.valid)
            blitSprite(fb, tsp, tx - 3, ty - 8, 6, 16, true, G.torps[i].enemy, 31, bx, by, bx + bw, by + bh);
    }
    for (int i = 0; i < MAX_JETS; ++i) {
        if (!G.jets[i].active || G.jets[i].enemy != isPlayerBoard) continue;
        float jx = G.jets[i].enemy ? ((1.0f - G.jets[i].prog) * (n + 2) - 1) : (G.jets[i].prog * (n + 2) - 1);
        int px = gx0 + (int)(jx * cell);
        int py = gy0 + (int)((G.jets[i].row + 0.5f) * cell);
        const NdsSprite& jsp = G.jets[i].enemy ? spr_jet_e : spr_jet_p;
        if (jsp.valid)
            blitSprite(fb, jsp, px - jsp.w / 2, py - jsp.h / 2, jsp.w, jsp.h, false, G.jets[i].enemy, 31, bx, by, bx + bw, by + bh);
    }
    if (G.sat.active && !isPlayerBoard) {
        int beamY = gy0 + (int)(G.sat.prog * span);
        fillRectA(fb, gx0, beamY - 3, span, 6, rgb8(180, 120, 255), 16);
        fillRect(fb, gx0, beamY, span, 1, rgb8(235, 220, 255));
        if (spr_satellite.valid)
            blitSprite(fb, spr_satellite, gx0 + span / 2 - 10, beamY - 6, 20, 12, false, false, 31, bx, by, bx + bw, by + bh);
    }

    // 9. Real 4-Frame Animated Explosions, Water Splashes & Sonar Rings
    static const NdsSprite* EXP_FRAMES[4] = { &spr_exp_0, &spr_exp_1, &spr_exp_2, &spr_exp_3 };
    static const NdsSprite* SPL_FRAMES[4] = { &spr_splash_0, &spr_splash_1, &spr_splash_2, &spr_splash_3 };
    for (int i = 0; i < MAX_FX; ++i) {
        if (!G.fx[i].active || G.fx[i].onPlayerBoard != isPlayerBoard) continue;
        int px = gx0 + (int)(G.fx[i].gx * cell);
        int py = gy0 + (int)(G.fx[i].gy * cell);
        float p = G.fx[i].prog;
        int fIdx = (int)(p * 3.99f);
        if (fIdx < 0) fIdx = 0; else if (fIdx > 3) fIdx = 3;
        int a = (int)((1.0f - p * 0.55f) * 31.0f);
        if (G.fx[i].kind == 0) {
            const NdsSprite* ef = EXP_FRAMES[fIdx];
            int sz = (int)((float)cell * 1.45f * G.fx[i].scale);
            if (ef->valid) blitSprite(fb, *ef, px - sz / 2, py - sz / 2, sz, sz, false, false, a, bx, by, bx + bw, by + bh);
            else fillCircleA(fb, px, py, sz / 2, rgb8(255, 130, 30), a);
        } else if (G.fx[i].kind == 1) {
            const NdsSprite* sf = SPL_FRAMES[fIdx];
            int sz = (int)((float)cell * 1.25f);
            if (sf->valid) blitSprite(fb, *sf, px - sz / 2, py - sz / 2, sz, sz, false, false, a, bx, by, bx + bw, by + bh);
            else drawCircleA(fb, px, py, sz / 2, rgb8(220, 248, 255), a);
        } else if (G.fx[i].kind == 2) {
            int rad = (int)(4.0f + p * cell * 2.2f);
            u16 sc = G.fx[i].enemyTint ? rgb8(255, 75, 95) : rgb8(46, 240, 175);
            drawCircleA(fb, px, py, rad, sc, (int)((1.0f - p) * 31.0f));
        }
    }

    // 10. Real Animated Flapping Seagulls & Weather Overlays
    for (int i = 0; i < MAX_BIRDS; ++i) {
        int px = bx + (int)(G.birds[i].x * bw);
        int py = by + (int)(G.birds[i].y * bh);
        const NdsSprite& bsp = (sinf(G.birds[i].wing) > 0.0f) ? spr_seagull_0 : spr_seagull_1;
        bool flip = (cosf(G.birds[i].ang) < 0.0f);
        if (bsp.valid)
            blitSprite(fb, bsp, px - bsp.w / 2, py - bsp.h / 2, bsp.w, bsp.h, false, flip, 30, bx, by, bx + bw, by + bh);
    }

    if (wx == WX_NIGHT) fillRectA(fb, bx, by, bw, bh, rgb8(4, 12, 30), 11);
    else if (wx == WX_SUNSET) fillRectA(fb, bx, by, bw, bh, rgb8(140, 62, 54), 7);
    else if (wx == WX_MIST) fillRectA(fb, bx, by, bw, bh, rgb8(150, 175, 190), 6);
    else if (wx == WX_AURORA) fillRectA(fb, bx, by, bw, bh / 2, rgb8(46, 230, 166), 6);

    if (wx == WX_STORM || wx == WX_SNOW) {
        for (int i = 0; i < MAX_DROPS; ++i) {
            int dx = bx + (int)(G.drops[i].x * bw);
            int dy = by + (int)(G.drops[i].y * bh);
            if (wx == WX_STORM) drawLine(fb, dx, dy, dx - 2, dy + 5, rgb8(180, 210, 235), 16);
            else putPxA(fb, dx, dy, rgb8(245, 252, 255), 24);
        }
    }
    if (G.lightningFlash > 0.05f) fillRectA(fb, bx, by, bw, bh, rgb8(230, 244, 255), (int)(G.lightningFlash * 16.0f));

    // 11. Interactive Aim Reticle & Weapon Preview
    if (interactive && G.status == 0) {
        int rx = gx0 + G.cursorC * cell;
        int ry = gy0 + G.cursorR * cell;
        u16 rc = rgb8(255, 230, 80);
        if (G.activeWeapon == W_SONAR) {
            rc = rgb8(46, 240, 170);
            drawRect(fb, gx0 + (G.cursorC - 1) * cell, gy0 + (G.cursorR - 1) * cell, cell * 3, cell * 3, rc);
        } else if (G.activeWeapon == W_TORPEDO) {
            rc = rgb8(56, 200, 255);
            fillRectA(fb, rx, gy0, cell, span, rc, 6);
        } else if (G.activeWeapon == W_JETS) {
            rc = rgb8(255, 175, 64);
            fillRectA(fb, gx0, ry, span, cell, rc, 6);
        } else if (G.activeWeapon == W_SALVO) {
            rc = rgb8(255, 86, 134);
            fillRectA(fb, rx - cell, ry, cell * 3, cell, rc, 6);
            fillRectA(fb, rx, ry - cell, cell, cell * 3, rc, 6);
        }
        drawRect(fb, rx, ry, cell, cell, rc);
    }
}

static void renderTopScreen() {
    fillRect(fbTop, 0, 0, SCR_W, SCR_H, rgb8(6, 16, 28));
    drawOceanBoard(fbTop, 4, 14, 166, 166, !G.showPlayerOnBot, false);
    drawRect(fbTop, 4, 14, 166, 166, (!G.showPlayerOnBot && G.alertFlash > 0.1f) ? rgb8(255, 65, 85) : rgb8(42, 92, 132));

    fillRect(fbTop, 0, 0, SCR_W, 12, rgb8(10, 28, 48));
    drawText(fbTop, 6, 3, G.showPlayerOnBot ? "ENEMY WATERS (LIVE)" : "YOUR FLEET (LIVE)", rgb8(120, 224, 255));
    char stBuf[24];
    std::snprintf(stBuf, sizeof(stBuf), "STG %d  %s", G.stage, WEATHER_NAME[BIOMES[G.biomeIdx].wxCycle[((int)G.wxPhase) & 3]]);
    drawText(fbTop, 168, 3, stBuf, rgb8(255, 220, 110));

    fillRect(fbTop, 174, 14, 78, 166, rgb8(10, 24, 40));
    drawRect(fbTop, 174, 14, 78, 166, rgb8(36, 78, 114));
    drawText(fbTop, 178, 19, BIOMES[G.biomeIdx].name, rgb8(140, 232, 255));

    int rcx = 213, rcy = 50, rr = 20;
    fillCircleA(fbTop, rcx, rcy, rr, rgb8(6, 36, 32), 31);
    drawCircleA(fbTop, rcx, rcy, rr, rgb8(46, 230, 166), 24);
    drawCircleA(fbTop, rcx, rcy, rr / 2, rgb8(30, 130, 100), 18);
    float rad = G.radarDeg * 0.017453f;
    drawLine(fbTop, rcx, rcy, rcx + (int)(cosf(rad) * rr), rcy + (int)(sinf(rad) * rr), rgb8(80, 255, 190));

    int eAlive = 0, pAlive = 0;
    for (int i = 0; i < G.enemyShipCount; ++i) if (!G.isShipSunk(G.enemyShips[i], G.enemyFog)) eAlive++;
    for (int i = 0; i < G.playerShipCount; ++i) if (!G.isShipSunk(G.playerShips[i], G.playerHits)) pAlive++;

    char line[24];
    std::snprintf(line, sizeof(line), "SCORE:%d", G.score);
    drawText(fbTop, 178, 78, line, rgb8(255, 224, 96));
    std::snprintf(line, sizeof(line), "STREAK:X%d", G.hitStreak);
    drawText(fbTop, 178, 88, line, rgb8(255, 148, 64));
    int acc = (G.shotsFired > 0) ? ((G.totalHits * 100) / G.shotsFired) : 100;
    std::snprintf(line, sizeof(line), "ACC:%d%%", acc);
    drawText(fbTop, 178, 98, line, rgb8(180, 225, 255));

    fillRect(fbTop, 178, 109, 70, 1, rgb8(36, 78, 114));
    std::snprintf(line, sizeof(line), "YOU:%d/%d", pAlive, G.playerShipCount);
    drawText(fbTop, 178, 115, line, rgb8(80, 235, 175));
    std::snprintf(line, sizeof(line), "FOE:%d/%d", eAlive, G.enemyShipCount);
    drawText(fbTop, 178, 125, line, rgb8(255, 102, 118));

    fillRect(fbTop, 178, 136, 70, 1, rgb8(36, 78, 114));
    drawText(fbTop, 178, 142, "X:SWAP BOARD", rgb8(150, 180, 205));
    drawText(fbTop, 178, 151, "L/R:WEAPONS", rgb8(150, 180, 205));
    drawText(fbTop, 178, 160, gAudioOn ? "Y:SFX ON" : "Y:SFX OFF", gAudioOn ? rgb8(90, 235, 170) : rgb8(220, 90, 90));
    drawText(fbTop, 178, 169, "SEL:NEXT STG", rgb8(150, 180, 205));

    fillRect(fbTop, 0, 181, SCR_W, 11, G.alertFlash > 0.1f ? rgb8(120, 24, 34) : rgb8(12, 30, 50));
    drawText(fbTop, 5, 184, G.ticker, rgb8(245, 248, 255));
}

static void renderBottomScreen() {
    fillRect(fbBot, 0, 0, SCR_W, SCR_H, rgb8(5, 14, 24));
    drawOceanBoard(fbBot, 0, 0, SCR_W, 168, G.showPlayerOnBot, true);

    drawText(fbBot, 4, 4, G.showPlayerOnBot ? "MY FLEET" : "ATTACK!", G.showPlayerOnBot ? rgb8(80, 240, 180) : rgb8(255, 130, 90));
    if (G.showPlayerOnBot && G.shotsFired == 0) drawText(fbBot, 4, 13, "TAP:ROT", rgb8(255, 225, 110));

    fillRect(fbBot, 0, 168, SCR_W, 24, rgb8(8, 20, 34));
    fillRect(fbBot, 0, 168, SCR_W, 1, rgb8(50, 115, 160));

    const char* labels[7] = {"CAN", "SNR", "TRP", "SLV", "JET", "SAT", "FLT"};
    const u16 cols[7] = {
        rgb8(90, 195, 255), rgb8(46, 230, 166), rgb8(56, 189, 248),
        rgb8(255, 92, 138), rgb8(255, 196, 64), rgb8(192, 132, 252), rgb8(148, 196, 230)
    };
    int btnW = 35;
    for (int i = 0; i < 7; ++i) {
        int bx = 3 + i * 36;
        bool sel = (i < 6 && G.activeWeapon == i) || (i == 6 && G.showPlayerOnBot);
        bool avail = (i == 0 || i == 6) || (G.charges[i] > 0);
        u16 bg = sel ? rgb8(24, 72, 108) : (avail ? rgb8(14, 34, 54) : rgb8(12, 18, 26));
        u16 bd = sel ? cols[i] : (avail ? rgb8(44, 88, 122) : rgb8(30, 38, 48));
        fillRect(fbBot, bx, 170, btnW, 20, bg);
        drawRect(fbBot, bx, 170, btnW, 20, bd);
        drawText(fbBot, bx + 4, 173, labels[i], avail ? cols[i] : rgb8(85, 95, 105));
        if (i >= 1 && i <= 5) {
            char q[8]; std::snprintf(q, sizeof(q), "X%d", G.charges[i]);
            drawText(fbBot, bx + 11, 181, q, avail ? rgb8(245, 250, 255) : rgb8(75, 85, 95));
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
        drawText(fbBot, 48, 92, G.status == 1 ? "TAP OR PRESS A: NEXT STAGE" : "TAP OR PRESS A: RETRY", rgb8(220, 242, 255));
    }
}

static void handleTouch(int tx, int ty) {
    if (G.status != 0) {
        G.initStage(G.status == 1 ? G.stage + 1 : G.stage);
        return;
    }
    if (ty >= 168) {
        int idx = (tx - 3) / 36;
        if (idx < 0 || idx > 6) return;
        if (idx == 6) {
            G.showPlayerOnBot = !G.showPlayerOnBot;
            playRawSfx(fbCrate, sizeof(fbCrate), 13000, 60);
        } else if (idx == 5) {
            G.triggerSatellite();
        } else if (idx == 0 || G.charges[idx] > 0) {
            G.activeWeapon = (G.activeWeapon == idx) ? W_CANNON : (WeaponType)idx;
            G.showPlayerOnBot = false;
            playRawSfx(fbCrate, sizeof(fbCrate), 12000, 65);
        }
        return;
    }
    int cell = 168 / G.gridN;
    int span = cell * G.gridN;
    int gx0 = (SCR_W - span) / 2;
    int gy0 = (168 - span) / 2;
    int c = (tx - gx0) / cell;
    int r = (ty - gy0) / cell;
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

    soundEnable();
    buildFallbackSfx();
    syncAmbience(false);
    G.initStage(1);

    touchPosition touch;
    bool prevTouch = false;

    while (pmMainLoop()) {
        scanKeys();
        u32 kd = keysDown();
        u32 kh = keysHeld();

        if (kd & KEY_UP)    { if (--G.cursorR < 0) G.cursorR = G.gridN - 1; }
        if (kd & KEY_DOWN)  { if (++G.cursorR >= G.gridN) G.cursorR = 0; }
        if (kd & KEY_LEFT)  { if (--G.cursorC < 0) G.cursorC = G.gridN - 1; }
        if (kd & KEY_RIGHT) { if (++G.cursorC >= G.gridN) G.cursorC = 0; }
        if (kd & KEY_A)     { G.fireAtCell(G.cursorC, G.cursorR); }
        if (kd & KEY_X)     { G.showPlayerOnBot = !G.showPlayerOnBot; }
        if (kd & KEY_Y)     { gAudioOn = !gAudioOn; syncAmbience(false); }
        if (kd & KEY_START) { G.initStage(G.stage); }
        if (kd & KEY_SELECT){ G.initStage(G.stage + 1); }
        if (kd & (KEY_L | KEY_R)) {
            int dir = (kd & KEY_R) ? 1 : -1;
            int w = (int)G.activeWeapon;
            for (int step = 0; step < 5; ++step) {
                w = (w + dir + 5) % 5;
                if (w == 0 || G.charges[w] > 0) { G.activeWeapon = (WeaponType)w; break; }
            }
        }

        if (kh & KEY_TOUCH) {
            touchRead(&touch);
            if (!prevTouch) handleTouch(touch.px, touch.py);
            prevTouch = true;
        } else {
            prevTouch = false;
        }

        G.stepSim(1.0f / 60.0f);
        renderTopScreen();
        renderBottomScreen();

        DC_FlushRange(fbTop, sizeof(fbTop));
        DC_FlushRange(fbBot, sizeof(fbBot));
        swiWaitForVBlank();
        dmaCopy(fbTop, vramTop, sizeof(fbTop));
        dmaCopy(fbBot, vramBot, sizeof(fbBot));
    }
    return 0;
}
