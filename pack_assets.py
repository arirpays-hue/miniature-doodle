#!/usr/bin/env python3
"""
Hardware 3D Nintendo DS NitroFS Asset Packer for Naval Battleship HD (V3D).
Packs ALL 554 visual assets from naval_hd/ (including 44 high-detail Missile Zoom
flight & combat situation frames) into nitrofiles/gfx3d.pak using native
Nintendo DS GPU formats:
  - fmt 0: GL_RGB256 opaque (128x128 biome seabeds, 256 colors)
  - fmt 1: GL_RGB256 color0-transparent (128x32 / 64x32 HD warships, 255 colors)
  - fmt 2: GL_RGB32_A3 (A3I5: 32 colors + 8 smooth alpha levels for water, caustics,
           jumping dolphins, wildlife, 8-frame explosions/splashes, 4-frame boost/cruise/
           bank/damaged/diving missiles, Mach cones, booster sep, flares, heat glow,
           sea-skim spray, wakes, clouds, smoke & fire!)
Also packs ALL 133 audio clips from naval_audio/ into nitrofiles/sfx.pak (8-bit PCM 11025Hz)
and generates source/asset_ids.h.
"""
import os, sys, io, re, wave, struct, shutil, subprocess, zipfile
from PIL import Image

OUT_DIR = "nitrofiles"
OUT_GFX = os.path.join(OUT_DIR, "gfx3d.pak")
OUT_SFX = os.path.join(OUT_DIR, "sfx.pak")
OUT_H   = os.path.join("source", "asset_ids.h")

SIZE_ENUM = {8: 0, 16: 1, 32: 2, 64: 3, 128: 4, 256: 5}

class AssetSource:
    def __init__(self):
        self.zf = None
        self.zip_map = {}
        self.disk_map = {}

        zip_candidates = []
        for root, _, files in os.walk("."):
            if ".git" in root or "build" in root.split(os.sep) or "nitrofiles" in root.split(os.sep):
                continue
            for fn in files:
                full = os.path.join(root, fn)
                norm = full.replace("\\", "/")
                if fn.lower().endswith(".zip"):
                    zip_candidates.append(full)
                for key in ("naval_hd/", "naval_audio/"):
                    idx = norm.find(key)
                    if idx >= 0:
                        self.disk_map[norm[idx:]] = full

        if self.disk_map:
            print(f"[pack_assets] Found {len(self.disk_map)} extracted asset files on disk.")

        for zp in sorted(zip_candidates):
            try:
                zf = zipfile.ZipFile(zp, "r")
                names = zf.namelist()
                if any("naval_hd/" in n.replace("\\", "/") or "naval_audio/" in n.replace("\\", "/") for n in names):
                    self.zf = zf
                    for n in names:
                        if n.endswith("/"):
                            continue
                        norm = n.replace("\\", "/")
                        for key in ("naval_hd/", "naval_audio/"):
                            idx = norm.find(key)
                            if idx >= 0:
                                self.zip_map[norm[idx:]] = n
                    print(f"[pack_assets] Using ZIP archive: {zp} ({len(self.zip_map)} entries)")
                    break
                else:
                    zf.close()
            except Exception as e:
                print(f"[pack_assets] Skipping {zp}: {e}")

        if not self.disk_map and not self.zip_map:
            print("[pack_assets] ERROR: Could not find naval_hd/ or naval_audio/ or any asset .zip!")
            print("[pack_assets] Files in repo root:", sorted(os.listdir(".")))

    def list_all(self):
        return sorted(set(self.disk_map.keys()) | set(self.zip_map.keys()))

    def read(self, rel_path):
        rel = rel_path.replace("\\", "/")
        if rel in self.disk_map:
            with open(self.disk_map[rel], "rb") as f:
                return f.read()
        if self.zf and rel in self.zip_map:
            return self.zf.read(self.zip_map[rel])
        return None

    def close(self):
        if self.zf:
            self.zf.close()

def sanitize_id(name):
    return re.sub(r"[^A-Za-z0-9_]", "_", name).upper()

def rgb8_to_nds15(r, g, b):
    return 0x8000 | ((r >> 3) & 31) | (((g >> 3) & 31) << 5) | (((b >> 3) & 31) << 10)

def spec_for_3d_tex(stem):
    """Returns (w, h, fmt, crop_bbox, fixed_alpha_scale).
       fmt: 0=RGB256_OPAQUE, 1=RGB256_KEY0, 2=A3I5 (smooth 8-level alpha!)"""
    # Seamless 128x128 Biome Seabeds (full 256 colors!)
    if stem.startswith("seabed_") and not stem.startswith("seabed_prop_"):
        return 128, 128, 0, False, 1.0
    # Translucent scrolling ocean surface & sunlit seabed caustics
    if stem == "tex_ocean_deep":
        return 128, 128, 2, False, 0.44
    if stem == "vfx_seabed_caustics":
        return 32, 32, 2, False, 0.65

    # Dedicated True-3D Chase-Cam Missile Sprites (crisp 64x64 A3I5 for close-up!)
    if stem.startswith("cam_missile_"):
        return 64, 64, 2, True, 1.0

    # HD Warships (intact, sunk, seabed): 255-color crisp detail!
    if "ship_carrier" in stem or "ship_battleship" in stem or "ship_destroyer" in stem or "ship_submarine" in stem:
        if "_sunk" in stem or "_seabed" in stem:
            return 64, 32, 1, True, 1.0
        return 128, 32, 1, True, 1.0
    if "ship_corvette" in stem or "ship_gunboat" in stem:
        return 64, 32, 1, True, 1.0

    # Jumping & Swimming Dolphins
    if stem.startswith("anim_dolphin_") or stem.startswith("wildlife_dolphin_"):
        return 64, 32, 2, True, 1.0

    # HD Explosions, Water Splashes, Soft Rings & Wakes (tuned for 45KB+ DS VRAM headroom!)
    if stem.startswith("vfx_exp_") or stem == "vfx_explosion":
        return 64, 64, 2, True, 1.0
    if stem.startswith("vfx_splash_") or stem == "vfx_water_splash":
        return 64, 64, 2, True, 1.0
    if stem in ("vfx_shockwave_ring", "vfx_sonar_wave"):
        return 32, 32, 2, True, 1.0
    if stem in ("vfx_oil_slick", "vfx_sinking_foam", "vfx_whitecap_foam", "vfx_searchlight"):
        return 32, 32, 2, True, 1.0
    if stem in ("vfx_ship_wake", "vfx_torpedo_wake", "vfx_jet_contrail"):
        return 32, 16, 2, True, 1.0

    # Missile Zoom Situation VFX (VRAM-optimized crisp A3I5!)
    if stem.startswith("vfx_missile_launch_"):
        return 32, 32, 2, True, 1.0
    if stem.startswith("vfx_missile_smoke_") or stem.startswith("vfx_missile_dmg_smoke_"):
        return 32, 32, 2, True, 1.0
    if stem.startswith("vfx_missile_booster_sep_") or stem.startswith("vfx_missile_flare_"):
        return 32, 32, 2, True, 1.0
    if stem.startswith("vfx_missile_mach_cone_") or stem.startswith("vfx_missile_heat_glow_") or stem.startswith("vfx_missile_water_skim_"):
        return 32, 32, 2, True, 1.0
    if stem.startswith("vfx_missile_flame_") or stem == "vfx_thruster_plume":
        return 32, 16, 2, True, 1.0
    if stem.startswith("vfx_fire_") or stem == "vfx_smoke_plume":
        return 32, 32, 2, True, 1.0
    if stem == "vfx_lightning_bolt":
        return 32, 64, 2, True, 1.0
    if stem.startswith("vfx_"):
        return 32, 32, 2, True, 1.0

    # Tactical Missiles, Rockets, Fighter Jets, Torpedoes, Satellites, Aerial Bombs
    if stem in ("vfx_fighter_jet", "enemy_jet"):
        return 64, 32, 2, True, 1.0
    if "missile" in stem or "rocket" in stem:
        return 64, 16, 2, True, 1.0
    if "torpedo" in stem or "aerial_bomb" in stem:
        return 32, 16, 2, True, 1.0
    if "satellite" in stem:
        return 64, 32, 2, True, 1.0
    if stem.startswith("proj_") or stem.startswith("enemy_"):
        return 32, 32, 2, True, 1.0

    # Landmarks, Islands, Clouds, Ice Drift, Vessels
    if stem.startswith("env_cloud_"):
        return 32, 32, 2, True, 0.65
    if stem.startswith("env_ice_drift_"):
        return 64, 32, 2, True, 1.0
    # New-biome HD painterly landmarks & floating structures: full 255-color GL_RGB256!
    if stem in (
        "env_bermuda_wreck_island", "env_cyber_seastead", "env_crystal_spire_island",
        "env_venice_palazzo_island", "env_salt_mesa_island",
        "obj_bermuda_obelisk", "obj_cyber_beacon_tower", "obj_crystal_arch",
        "obj_venice_fortress", "obj_salt_pillars",
        "obj_sargasso_raft", "obj_cyber_drone_buoy", "obj_crystal_shard_float",
        "obj_venice_piling", "obj_salt_crust_floe"
    ):
        return 64, 64, 1, True, 1.0
    if stem.startswith("env_") or stem in (
        "obj_island", "obj_island_atoll", "obj_iceberg", "obj_island_volcano",
        "obj_island_cliff", "obj_radar_rig", "obj_lighthouse_rock", "obj_reef_shoal",
        "obj_wind_turbine_rig"
    ):
        return 64, 64, 2, True, 1.0
    if stem in ("obj_arctic_icebreaker", "obj_cargo_tanker", "obj_sailing_schooner",
                "obj_tropical_catamaran", "obj_fuel_barge", "obj_rhib_patrol",
                "obj_ghost_frigate", "obj_cyber_hydrofoil", "obj_crystal_skiff",
                "obj_venice_gondola", "obj_salt_harvester"):
        return 64, 32, 1, True, 1.0
    if stem in (
        "seabed_prop_skull_reef", "seabed_prop_cable_node", "seabed_prop_geode",
        "seabed_prop_amphora", "seabed_prop_salt_bloom"
    ):
        return 64, 64, 1, True, 1.0
    if stem.startswith("obj_") or stem.startswith("seabed_prop_"):
        return 32, 32, 2, True, 1.0

    # Birds (Seagulls, Parrots, Toucans, Albatross + Dive/Catch)
    if stem.startswith("anim_") or stem.startswith("bird_"):
        return 32, 32, 2, True, 1.0

    # Multi-Angle Fish
    if stem.startswith("fish_"):
        return 32, 16, 2, True, 1.0

    # Marine Wildlife (Whales, Sharks, Orcas, Mantas, Turtles, Seals, etc.)
    if stem in ("wildlife_crab", "wildlife_lobster", "wildlife_nautilus"):
        return 32, 32, 2, True, 1.0
    if stem.startswith("wildlife_"):
        return 64, 32, 2, True, 1.0

    return 32, 32, 2, True, 1.0

def quantize_palette(rgb_im, num_colors):
    q = rgb_im.quantize(colors=num_colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    pal_raw = q.getpalette() or []
    pal_u16 = []
    for i in range(num_colors):
        r = pal_raw[i * 3] if (i * 3 + 2) < len(pal_raw) else 0
        g = pal_raw[i * 3 + 1] if (i * 3 + 2) < len(pal_raw) else 0
        b = pal_raw[i * 3 + 2] if (i * 3 + 2) < len(pal_raw) else 0
        pal_u16.append(rgb8_to_nds15(r, g, b))
    return list(q.getdata()), pal_u16

def convert_3d_tex(raw_bytes, dst_w, dst_h, fmt, crop_bbox, alpha_scale):
    im = Image.open(io.BytesIO(raw_bytes)).convert("RGBA")
    if crop_bbox:
        bb = im.getbbox()
        if bb:
            im = im.crop(bb)
    orig_w, orig_h = max(1, im.width), max(1, im.height)
    aspect_x16 = max(4, min(255, int(round((orig_w / float(orig_h)) * 16.0))))
    im = im.resize((dst_w, dst_h), Image.Resampling.LANCZOS)

    rgba = list(im.getdata())
    rgb_im = im.convert("RGB")

    if fmt == 0:
        idxs, pal = quantize_palette(rgb_im, 256)
        tex_bytes = bytes(idxs)
        pal_bytes = struct.pack(f"<{len(pal)}H", *pal)
        return tex_bytes, pal_bytes, aspect_x16

    if fmt == 1:
        idxs, pal255 = quantize_palette(rgb_im, 255)
        pal = [0] + pal255
        out = bytearray(dst_w * dst_h)
        for i, (r, g, b, a) in enumerate(rgba):
            out[i] = 0 if a < 72 else (idxs[i] + 1)
        pal_bytes = struct.pack(f"<{len(pal)}H", *pal)
        return bytes(out), pal_bytes, aspect_x16

    idxs, pal32 = quantize_palette(rgb_im, 32)
    out = bytearray(dst_w * dst_h)
    for i, (r, g, b, a) in enumerate(rgba):
        if alpha_scale < 0.99 and a >= 250:
            lum = (r * 3 + g * 5 + b * 2) / 2550.0
            eff_a = alpha_scale if alpha_scale < 0.55 else (lum * alpha_scale)
            a3 = max(0, min(7, int(round(eff_a * 7.0))))
        else:
            a3 = (int(a * alpha_scale) * 7 + 127) // 255
            if a3 < 0: a3 = 0
            elif a3 > 7: a3 = 7
        out[i] = ((a3 & 7) << 5) | (idxs[i] & 31)
    pal_bytes = struct.pack(f"<{len(pal32)}H", *pal32)
    return bytes(out), pal_bytes, aspect_x16

def decode_wav_pcm8(raw_bytes, target_hz, max_sec):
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
    mono = mono[:int(min(len(mono), sr * max_sec))]
    out_len = max(64, int(len(mono) * target_hz / float(sr)))
    out_len = (out_len + 3) & ~3
    step = (len(mono) - 1) / float(max(1, out_len - 1))
    out_f = []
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
    gain = min(1.85, 0.92 / peak)
    return bytes((max(-127, min(127, int(round(v * gain * 124.0)))) & 0xFF) for v in out_f)

def decode_audio_pcm8(raw_bytes, ext_l, target_hz, max_sec, ffmpeg_bin):
    if ext_l == ".wav":
        return decode_wav_pcm8(raw_bytes, target_hz, max_sec)
    if ext_l == ".mp3" and ffmpeg_bin:
        try:
            cmd = [
                ffmpeg_bin, "-hide_banner", "-loglevel", "error",
                "-i", "pipe:0", "-t", f"{max_sec:.2f}",
                "-ac", "1", "-ar", str(target_hz), "-f", "s8", "pipe:1"
            ]
            res = subprocess.run(cmd, input=raw_bytes, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
            data = res.stdout
            if len(data) >= 64:
                signed = [b - 256 if b >= 128 else b for b in data]
                pk = max(1, max(abs(x) for x in signed))
                if pk < 105:
                    sc = min(1.85, 118.0 / pk)
                    signed = [max(-127, min(127, int(x * sc))) for x in signed]
                while len(signed) % 4 != 0:
                    signed.append(0)
                return bytes((x & 0xFF) for x in signed)
        except Exception as e:
            print(f"[pack_assets] ffmpeg error: {e}")
    return None

def main():
    os.makedirs("source", exist_ok=True)
    os.makedirs(OUT_DIR, exist_ok=True)
    src = AssetSource()
    all_paths = src.list_all()

    hd_map = {}
    for p in all_paths:
        if not p.startswith("naval_hd/"):
            continue
        fn = p.split("/", 1)[1]
        stem, ext = os.path.splitext(fn)
        ext_l = ext.lower()
        if ext_l not in (".png", ".webp", ".jpg", ".jpeg"):
            continue
        if stem not in hd_map or ext_l == ".webp":
            hd_map[stem] = p

    au_map = {}
    for p in all_paths:
        if not p.startswith("naval_audio/"):
            continue
        fn = p.split("/", 1)[1]
        stem, ext = os.path.splitext(fn)
        ext_l = ext.lower()
        if ext_l not in (".wav", ".mp3"):
            continue
        if stem in au_map:
            old_p = au_map.pop(stem)
            old_ext = os.path.splitext(old_p)[1].lower().lstrip(".")
            au_map[f"{stem}_{old_ext}"] = old_p
            au_map[f"{stem}_{ext_l.lstrip('.')}"] = p
        else:
            au_map[stem] = p

    if not hd_map or not au_map:
        print(f"[pack_assets] FATAL: Found {len(hd_map)} images and {len(au_map)} audio files.")
        src.close()
        sys.exit(1)

    gfx_stems = sorted(hd_map.keys())
    sfx_stems = sorted(au_map.keys())

    entries = []
    blobs = []
    cur_off = 8 + len(gfx_stems) * 16
    for stem in gfx_stems:
        w, h, fmt, crop, a_sc = spec_for_3d_tex(stem)
        raw = src.read(hd_map[stem])
        tex_b, pal_b, asp16 = convert_3d_tex(raw, w, h, fmt, crop, a_sc)
        tex_off = cur_off
        cur_off += len(tex_b)
        pal_off = cur_off
        cur_off += len(pal_b)
        entries.append((tex_off, pal_off, w, h, fmt, SIZE_ENUM[w], SIZE_ENUM[h], asp16))
        blobs.append(tex_b)
        blobs.append(pal_b)

    with open(OUT_GFX, "wb") as fg:
        fg.write(struct.pack("<4sI", b"N3DT", len(entries)))
        for e in entries:
            fg.write(struct.pack("<IIHHBBBB", *e))
        for b in blobs:
            fg.write(b)

    ffmpeg_bin = shutil.which("ffmpeg")
    if not ffmpeg_bin:
        print("[pack_assets] WARNING: ffmpeg not found; MP3 radio voices skipped.")
    sfx_entries = []
    sfx_blobs = []
    cur_off = 8 + len(sfx_stems) * 12
    sfx_ok = 0
    for stem in sfx_stems:
        p = au_map[stem]
        ext_l = os.path.splitext(p)[1].lower()
        if stem.startswith("bgm_"):
            hz, max_s = 10000, 190.0
        elif stem.startswith("splash_"):
            hz, max_s = 11025, 85.0
        elif stem.startswith("amb_"):
            hz, max_s = 11025, 6.2
        elif stem.startswith("radio_") or stem == "comms_hit_target_mp3":
            hz, max_s = 11025, 11.0
        else:
            hz, max_s = 11025, 4.1
        raw = src.read(p)
        pcm = decode_audio_pcm8(raw, ext_l, hz, max_s, ffmpeg_bin)
        if pcm and len(pcm) >= 64:
            sfx_entries.append((cur_off, len(pcm), hz, 1))
            sfx_blobs.append(pcm)
            cur_off += len(pcm)
            sfx_ok += 1
        else:
            sfx_entries.append((0, 0, hz, 0))

    with open(OUT_SFX, "wb") as fs:
        fs.write(struct.pack("<4sI", b"NSFX", len(sfx_entries)))
        for (off, ln, rate, flags) in sfx_entries:
            fs.write(struct.pack("<IIHH", off, ln, rate, flags))
        for blob in sfx_blobs:
            fs.write(blob)

    with open(OUT_H, "w", encoding="utf-8") as fh:
        fh.write("#pragma once\n#include <stdint.h>\n\n")
        fh.write("enum GfxId : int16_t {\n")
        fh.write("    GFX_NONE = -1,\n")
        for idx, stem in enumerate(gfx_stems):
            fh.write(f"    GFX_{sanitize_id(stem)} = {idx},\n")
        fh.write(f"    GFX_COUNT = {len(gfx_stems)}\n")
        fh.write("};\n\n")
        fh.write("enum SfxId : int16_t {\n")
        fh.write("    SFX_NONE = -1,\n")
        for idx, stem in enumerate(sfx_stems):
            fh.write(f"    SFX_{sanitize_id(stem)} = {idx},\n")
        fh.write(f"    SFX_COUNT = {len(sfx_stems)}\n")
        fh.write("};\n")

    src.close()
    gfx_mb = os.path.getsize(OUT_GFX) / (1024.0 * 1024.0)
    sfx_mb = os.path.getsize(OUT_SFX) / (1024.0 * 1024.0)
    print(f"[pack_assets] Done! 3D GFX: {len(entries)}/{len(gfx_stems)} ({gfx_mb:.2f} MB) | Audio: {sfx_ok}/{len(sfx_stems)} ({sfx_mb:.2f} MB) | Total NitroFS: {gfx_mb+sfx_mb:.2f} MB")

if __name__ == "__main__":
    main()
  
