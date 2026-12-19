#!/usr/bin/env python3
"""
Automatic Nintendo DS Asset Converter for Naval Battleship HD.
Finds any .zip (e.g. מודלים ושמע.zip) or naval_hd/ + naval_audio/ folders in repo root,
converts real HD sprites/seabeds into DS RGB555 C arrays and real WAV/MP3 SFX + radio voices
into 8-bit signed PCM C arrays -> source/assets_data.h + source/assets_data.c.
"""
import os, sys, glob, io, wave, struct, math, shutil, subprocess, zipfile
from PIL import Image

OUT_H = os.path.join("source", "assets_data.h")
OUT_C = os.path.join("source", "assets_data.c")

class AssetSource:
    def __init__(self):
        self.zf = None
        self.zip_map = {}
        # Auto-discover any zip containing naval_hd or naval_audio
        zips = sorted(glob.glob("*.zip"))
        for zp in zips:
            try:
                zf = zipfile.ZipFile(zp, "r")
                names = zf.namelist()
                if any("naval_hd/" in n or "naval_audio/" in n for n in names):
                    self.zf = zf
                    for n in names:
                        norm = n.replace("\\", "/")
                        idx_hd = norm.find("naval_hd/")
                        idx_au = norm.find("naval_audio/")
                        if idx_hd >= 0:
                            self.zip_map[norm[idx_hd:]] = n
                        elif idx_au >= 0:
                            self.zip_map[norm[idx_au:]] = n
                    print(f"[pack_assets] Using ZIP archive: {zp} ({len(self.zip_map)} entries)")
                    break
                else:
                    zf.close()
            except Exception as e:
                print(f"[pack_assets] Skipping {zp}: {e}")

    def read(self, rel_path):
        rel = rel_path.replace("\\", "/")
        if os.path.isfile(rel):
            with open(rel, "rb") as f:
                return f.read()
        if self.zf and rel in self.zip_map:
            return self.zf.read(self.zip_map[rel])
        # Try .webp <-> .png fallback automatically
        if rel.endswith(".png"):
            alt = rel[:-4] + ".webp"
            if os.path.isfile(alt):
                with open(alt, "rb") as f: return f.read()
            if self.zf and alt in self.zip_map:
                return self.zf.read(self.zip_map[alt])
        elif rel.endswith(".webp"):
            alt = rel[:-5] + ".png"
            if os.path.isfile(alt):
                with open(alt, "rb") as f: return f.read()
            if self.zf and alt in self.zip_map:
                return self.zf.read(self.zip_map[alt])
        return None

    def close(self):
        if self.zf:
            self.zf.close()

def rgb8_to_nds15(r, g, b):
    return 0x8000 | ((r >> 3) & 31) | (((g >> 3) & 31) << 5) | (((b >> 3) & 31) << 10)

def convert_sprite(raw_bytes, dst_w, dst_h, crop_bbox=True, opaque_tile=False, alpha_thresh=96):
    if raw_bytes is None:
        return [0] * (dst_w * dst_h), False
    im = Image.open(io.BytesIO(raw_bytes)).convert("RGBA")
    if crop_bbox and not opaque_tile:
        bbox = im.getbbox()
        if bbox:
            im = im.crop(bbox)
    im = im.resize((dst_w, dst_h), Image.Resampling.LANCZOS)
    px = list(im.getdata())
    out = []
    for (r, g, b, a) in px:
        if not opaque_tile and a < alpha_thresh:
            out.append(0)
        else:
            out.append(rgb8_to_nds15(r, g, b))
    return out, True

def decode_wav_to_pcm8(raw_bytes, target_hz, max_sec):
    try:
        with wave.open(io.BytesIO(raw_bytes), "rb") as wf:
            ch = wf.getnchannels()
            sw = wf.getsampwidth()
            sr = wf.getframerate()
            frames = wf.readframes(wf.getnframes())
    except Exception:
        return None
    if sw == 2:
        total = len(frames) // (2 * ch)
        samples = struct.unpack(f"<{total * ch}h", frames)
        mono = [samples[i * ch] / 32768.0 for i in range(total)]
    elif sw == 1:
        total = len(frames) // ch
        mono = [((frames[i * ch] - 128) / 128.0) for i in range(total)]
    else:
        return None
    if not mono:
        return None
    max_in = int(min(len(mono), sr * max_sec))
    mono = mono[:max_in]
    out_len = max(64, int(len(mono) * target_hz / float(sr)))
    # Resample with linear interpolation + peak normalization for crisp DS playback
    out_f = []
    step = (len(mono) - 1) / float(max(1, out_len - 1))
    peak = 0.001
    for i in range(out_len):
        pos = i * step
        i0 = int(pos)
        i1 = min(len(mono) - 1, i0 + 1)
        frac = pos - i0
        v = mono[i0] * (1.0 - frac) + mono[i1] * frac
        av = abs(v)
        if av > peak: peak = av
        out_f.append(v)
    gain = min(1.8, 0.92 / peak)
    return [max(-127, min(127, int(round(v * gain * 124.0)))) for v in out_f]

def decode_audio_any(src, rel_paths, target_hz, max_sec):
    ffmpeg = shutil.which("ffmpeg")
    for rp in rel_paths:
        raw = src.read(rp)
        if raw is None:
            continue
        if rp.lower().endswith(".wav"):
            pcm = decode_wav_to_pcm8(raw, target_hz, max_sec)
            if pcm:
                return pcm, rp
        elif rp.lower().endswith(".mp3") and ffmpeg:
            try:
                cmd = [
                    ffmpeg, "-hide_banner", "-loglevel", "error",
                    "-i", "pipe:0", "-t", f"{max_sec:.2f}",
                    "-ac", "1", "-ar", str(target_hz), "-f", "s8", "pipe:1"
                ]
                res = subprocess.run(cmd, input=raw, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
                data = res.stdout
                if len(data) >= 64:
                    pcm = [b - 256 if b >= 128 else b for b in data]
                    # Normalize peak
                    pk = max(1, max(abs(x) for x in pcm))
                    if pk < 105:
                        sc = min(1.8, 118.0 / pk)
                        pcm = [max(-127, min(127, int(x * sc))) for x in pcm]
                    return pcm, rp
            except Exception as e:
                print(f"[pack_assets] ffmpeg decode failed for {rp}: {e}")
    return None, None

def write_u16_array(f, name, arr):
    f.write(f"const uint16_t {name}[{len(arr)}] = {{\n")
    for i in range(0, len(arr), 16):
        chunk = ",".join(f"0x{v:04X}" for v in arr[i:i+16])
        f.write("  " + chunk + ",\n")
    f.write("};\n\n")

def write_i8_array(f, name, arr):
    f.write(f"const int8_t {name}[{len(arr)}] = {{\n")
    for i in range(0, len(arr), 20):
        chunk = ",".join(str(v) for v in arr[i:i+20])
        f.write("  " + chunk + ",\n")
    f.write("};\n\n")

def main():
    os.makedirs("source", exist_ok=True)
    src = AssetSource()

    # 1. Sprite definitions: (C_name, zip_path, width, height, crop_bbox, opaque_tile)
    SPRITES = [
        # Player Warships (intact + sunk)
        ("spr_p_carrier",       "naval_hd/ship_carrier.png",           96, 22, True, False),
        ("spr_p_carrier_sunk",  "naval_hd/ship_carrier_sunk.png",      96, 22, True, False),
        ("spr_p_battleship",    "naval_hd/ship_battleship.png",        82, 18, True, False),
        ("spr_p_battleship_s",  "naval_hd/ship_battleship_sunk.png",   82, 18, True, False),
        ("spr_p_destroyer",     "naval_hd/ship_destroyer.png",         64, 16, True, False),
        ("spr_p_destroyer_s",   "naval_hd/ship_destroyer_sunk.png",    64, 16, True, False),
        ("spr_p_submarine",     "naval_hd/ship_submarine.png",         64, 16, True, False),
        ("spr_p_submarine_s",   "naval_hd/ship_submarine_sunk.png",    64, 16, True, False),
        ("spr_p_corvette",      "naval_hd/ship_corvette.png",          44, 15, True, False),
        ("spr_p_corvette_s",    "naval_hd/ship_corvette_sunk.png",     44, 15, True, False),
        ("spr_p_gunboat",       "naval_hd/ship_gunboat.png",           24, 14, True, False),
        ("spr_p_gunboat_s",     "naval_hd/ship_gunboat_sunk.png",      24, 14, True, False),

        # Enemy Warships (intact + sunk)
        ("spr_e_carrier",       "naval_hd/enemy_ship_carrier.png",         96, 22, True, False),
        ("spr_e_carrier_sunk",  "naval_hd/enemy_ship_carrier_sunk.png",    96, 22, True, False),
        ("spr_e_battleship",    "naval_hd/enemy_ship_battleship.png",      82, 18, True, False),
        ("spr_e_battleship_s",  "naval_hd/enemy_ship_battleship_sunk.png", 82, 18, True, False),
        ("spr_e_destroyer",     "naval_hd/enemy_ship_destroyer.png",       64, 16, True, False),
        ("spr_e_destroyer_s",   "naval_hd/enemy_ship_destroyer_sunk.png",  64, 16, True, False),
        ("spr_e_submarine",     "naval_hd/enemy_ship_submarine.png",       64, 16, True, False),
        ("spr_e_submarine_s",   "naval_hd/enemy_ship_submarine_sunk.png",  64, 16, True, False),
        ("spr_e_corvette",      "naval_hd/enemy_ship_corvette.png",        44, 15, True, False),
        ("spr_e_corvette_s",    "naval_hd/enemy_ship_corvette_sunk.png",   44, 15, True, False),
        ("spr_e_gunboat",       "naval_hd/enemy_ship_gunboat.png",         24, 14, True, False),
        ("spr_e_gunboat_s",     "naval_hd/enemy_ship_gunboat_sunk.png",    24, 14, True, False),

        # Combat objects & projectiles
        ("spr_mine",            "naval_hd/obj_sea_mine.png",           18, 18, True, False),
        ("spr_crate",           "naval_hd/obj_supply_crate.png",       18, 14, True, False),
        ("spr_jet_p",           "naval_hd/vfx_fighter_jet.png",        26, 18, True, False),
        ("spr_jet_e",           "naval_hd/enemy_jet.png",              26, 18, True, False),
        ("spr_missile_p",       "naval_hd/proj_cruise_missile.png",    16,  7, True, False),
        ("spr_missile_e",       "naval_hd/enemy_cruise_missile.png",   16,  8, True, False),
        ("spr_torp_p",          "naval_hd/proj_torpedo.png",           16,  6, True, False),
        ("spr_torp_e",          "naval_hd/enemy_torpedo.png",          16,  6, True, False),
        ("spr_satellite",       "naval_hd/obj_satellite.png",          20, 12, True, False),
        ("spr_miss_ring",       "naval_hd/vfx_miss_ring.png",          18, 18, True, False),

        # 5 Biome Islands
        ("spr_isl_tropical",    "naval_hd/obj_island.png",             32, 32, True, False),
        ("spr_isl_iceberg",     "naval_hd/obj_iceberg.png",            32, 32, True, False),
        ("spr_isl_volcano",     "naval_hd/obj_island_volcano.png",     32, 32, True, False),
        ("spr_isl_cliff",       "naval_hd/obj_island_cliff.png",       32, 32, True, False),
        ("spr_isl_atoll",       "naval_hd/obj_island_atoll.png",       32, 32, True, False),

        # Animated VFX (4 frames each)
        ("spr_exp_0",           "naval_hd/vfx_exp_0.png",              26, 26, True, False),
        ("spr_exp_1",           "naval_hd/vfx_exp_2.png",              26, 26, True, False),
        ("spr_exp_2",           "naval_hd/vfx_exp_4.png",              26, 26, True, False),
        ("spr_exp_3",           "naval_hd/vfx_exp_6.png",              26, 26, True, False),

        ("spr_fire_0",          "naval_hd/vfx_fire_0.png",             16, 16, True, False),
        ("spr_fire_1",          "naval_hd/vfx_fire_2.png",             16, 16, True, False),
        ("spr_fire_2",          "naval_hd/vfx_fire_4.png",             16, 16, True, False),
        ("spr_fire_3",          "naval_hd/vfx_fire_6.png",             16, 16, True, False),

        ("spr_splash_0",        "naval_hd/vfx_splash_1.png",           22, 22, True, False),
        ("spr_splash_1",        "naval_hd/vfx_splash_3.png",           22, 22, True, False),
        ("spr_splash_2",        "naval_hd/vfx_splash_5.png",           22, 22, True, False),
        ("spr_splash_3",        "naval_hd/vfx_splash_7.png",           22, 22, True, False),

        # Animated Wildlife & Birds (2 frames each)
        ("spr_whale_0",         "naval_hd/wildlife_whale_0.png",       26, 16, True, False),
        ("spr_whale_1",         "naval_hd/wildlife_whale_2.png",       26, 16, True, False),
        ("spr_shark_0",         "naval_hd/wildlife_shark_0.png",       22, 12, True, False),
        ("spr_shark_1",         "naval_hd/wildlife_shark_2.png",       22, 12, True, False),
        ("spr_manta_0",         "naval_hd/wildlife_manta_0.png",       18, 16, True, False),
        ("spr_manta_1",         "naval_hd/wildlife_manta_2.png",       18, 16, True, False),
        ("spr_dolphin_0",       "naval_hd/anim_dolphin_2.png",         20, 14, True, False),
        ("spr_dolphin_1",       "naval_hd/anim_dolphin_5.png",         20, 14, True, False),
        ("spr_seagull_0",       "naval_hd/anim_seagull_0.png",         14, 12, True, False),
        ("spr_seagull_1",       "naval_hd/anim_seagull_4.png",         14, 12, True, False),
        ("spr_fish",            "naval_hd/fish_tuna_straight.webp",    12,  8, True, False),

        # 64x64 Seamless Ocean, Caustics & 10 Biome Seabeds
        ("tex_ocean_deep",      "naval_hd/tex_ocean_deep.jpg",         64, 64, False, True),
        ("tex_caustics",        "naval_hd/vfx_seabed_caustics.jpg",    64, 64, False, True),
        ("tex_sb_tropical",     "naval_hd/seabed_tropical.jpg",        64, 64, False, True),
        ("tex_sb_arctic",       "naval_hd/seabed_arctic.jpg",          64, 64, False, True),
        ("tex_sb_medit",        "naval_hd/seabed_mediterranean.jpg",   64, 64, False, True),
        ("tex_sb_fjord",        "naval_hd/seabed_fjord.jpg",           64, 64, False, True),
        ("tex_sb_desert",       "naval_hd/seabed_desert.jpg",          64, 64, False, True),
        ("tex_sb_volcanic",     "naval_hd/seabed_volcanic.jpg",        64, 64, False, True),
        ("tex_sb_biolum",       "naval_hd/seabed_biolum.jpg",          64, 64, False, True),
        ("tex_sb_reef",         "naval_hd/seabed_barrier_reef.webp",   64, 64, False, True),
        ("tex_sb_atlantis",     "naval_hd/seabed_atlantis.webp",       64, 64, False, True),
        ("tex_sb_atlantic",     "naval_hd/seabed_atlantic.jpg",        64, 64, False, True),
    ]

    # 2. Audio definitions: (C_name, candidate_paths_in_priority_order, sample_hz, max_sec)
    AUDIOS = [
        ("sfx_amb_ocean",     ["naval_audio/amb_ocean_calm.wav"],                             6000, 3.5),
        ("sfx_amb_storm",     ["naval_audio/amb_storm_rain.wav"],                             6000, 3.0),
        ("sfx_win",           ["naval_audio/env_victory_fanfare.wav"],                        8000, 1.9),
        ("sfx_lose",          ["naval_audio/env_defeat_horn.wav"],                            8000, 1.9),
        ("sfx_sink_groan",    ["naval_audio/env_sinking_hull_groan.wav"],                     8000, 1.8),
        ("sfx_jet_fly",       ["naval_audio/env_distant_jet_flyover.wav"],                    8000, 1.6),
        ("sfx_sonar_echo",    ["naval_audio/env_underwater_sonar_echo.wav"],                  8000, 1.3),
        ("sfx_splash",        ["naval_audio/env_predation_splash.wav"],                       8000, 0.85),
        ("sfx_seagull",       ["naval_audio/env_seagull_call.wav"],                           8000, 1.1),
        ("sfx_whale",         ["naval_audio/env_whale_song.wav"],                             7000, 1.6),
        # Real acted VHF Radio Voices (MP3 decoded via ffmpeg -> fallback to crisp comms_*.wav)
        ("sfx_rad_start",     ["naval_audio/radio_start_01.mp3", "naval_audio/comms_roger_launch.wav"],      7500, 3.0),
        ("sfx_rad_hit1",      ["naval_audio/radio_hit_01.mp3", "naval_audio/comms_hit_target.wav"],          7500, 2.8),
        ("sfx_rad_hit2",      ["naval_audio/radio_hit_03.mp3", "naval_audio/comms_direct_hit.wav"],          7500, 2.5),
        ("sfx_rad_streak",    ["naval_audio/radio_streak_01.mp3", "naval_audio/comms_direct_hit.wav"],       7500, 2.8),
        ("sfx_rad_sunk",      ["naval_audio/radio_sunk_01.mp3", "naval_audio/comms_target_sunk.wav"],        7500, 3.2),
        ("sfx_rad_miss",      ["naval_audio/radio_miss_01.mp3", "naval_audio/comms_miss_splash.wav"],        7500, 2.4),
        ("sfx_rad_launch",    ["naval_audio/radio_launch_02.mp3", "naval_audio/comms_roger_launch.wav"],     7500, 1.8),
        ("sfx_rad_torp",      ["naval_audio/radio_torp_01.mp3", "naval_audio/comms_torpedo_away.wav"],       7500, 2.6),
        ("sfx_rad_jets",      ["naval_audio/radio_jets_01.mp3", "naval_audio/comms_airstrike.wav"],          7500, 2.6),
        ("sfx_rad_salvo",     ["naval_audio/radio_salvo_01.mp3", "naval_audio/comms_salvo_launch.wav"],      7500, 2.6),
        ("sfx_rad_recon",     ["naval_audio/radio_recon_01.mp3", "naval_audio/comms_sonar_contact.wav"],     7500, 2.6),
        ("sfx_rad_alert",     ["naval_audio/radio_alert_01.mp3", "naval_audio/comms_incoming_alert.wav"],    7500, 2.6),
        ("sfx_rad_panic_hit", ["naval_audio/radio_panic_hit_01.mp3", "naval_audio/comms_incoming_alert.wav"],7500, 3.0),
        ("sfx_rad_panic_sunk",["naval_audio/radio_panic_sunk_01.mp3","naval_audio/comms_incoming_alert.wav"],7500, 3.2),
        ("sfx_rad_mine",      ["naval_audio/radio_mine_01.mp3", "naval_audio/comms_incoming_alert.wav"],     7500, 2.6),
        ("sfx_rad_crate",     ["naval_audio/radio_crate_01.mp3", "naval_audio/comms_roger_launch.wav"],      7500, 2.4),
    ]

    gfx_bytes = 0
    sfx_bytes = 0
    gfx_loaded = 0
    sfx_loaded = 0

    with open(OUT_H, "w", encoding="utf-8") as fh, open(OUT_C, "w", encoding="utf-8") as fc:
        fh.write("#pragma once\n#include <stdint.h>\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n")
        fh.write("typedef struct { const uint16_t* data; uint16_t w; uint16_t h; uint8_t valid; } NdsSprite;\n")
        fh.write("typedef struct { const int8_t* data; uint32_t len; uint16_t rate; uint8_t valid; } NdsSound;\n\n")

        fc.write("#include \"assets_data.h\"\n\n")

        for (cname, path, w, h, crop, opaque) in SPRITES:
            raw = src.read(path)
            arr, ok = convert_sprite(raw, w, h, crop_bbox=crop, opaque_tile=opaque)
            if ok:
                gfx_loaded += 1
                gfx_bytes += len(arr) * 2
                write_u16_array(fc, cname + "_px", arr)
                fc.write(f"const NdsSprite {cname} = {{ {cname}_px, {w}, {h}, 1 }};\n\n")
            else:
                fc.write(f"const NdsSprite {cname} = {{ 0, {w}, {h}, 0 }};\n\n")
            fh.write(f"extern const NdsSprite {cname};\n")

        fh.write("\n")
        for (cname, paths, hz, max_sec) in AUDIOS:
            pcm, used = decode_audio_any(src, paths, hz, max_sec)
            if pcm:
                sfx_loaded += 1
                sfx_bytes += len(pcm)
                write_i8_array(fc, cname + "_pcm", pcm)
                fc.write(f"const NdsSound {cname} = {{ {cname}_pcm, {len(pcm)}u, {hz}, 1 }};\n\n")
            else:
                fc.write(f"const NdsSound {cname} = {{ 0, 0u, {hz}, 0 }};\n\n")
            fh.write(f"extern const NdsSound {cname};\n")

        fh.write("\n#ifdef __cplusplus\n}\n#endif\n")

    src.close()
    total_kb = (gfx_bytes + sfx_bytes) / 1024.0
    print(f"[pack_assets] Done! GFX: {gfx_loaded}/{len(SPRITES)} ({gfx_bytes/1024:.1f} KB) | Audio: {sfx_loaded}/{len(AUDIOS)} ({sfx_bytes/1024:.1f} KB) | Total: {total_kb:.1f} KB")

if __name__ == "__main__":
    main()
