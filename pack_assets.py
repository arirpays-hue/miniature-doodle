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


# =========================================================================
# STYLIZED DUAL-SCREEN LOADING CARDS GENERATOR (36 PAIRS = 72 HD IMAGES!)
# Output: nitrofiles/loading.pak (Magic "NLDS", streamed directly on NDS!)
# =========================================================================
OUT_LOAD = os.path.join(OUT_DIR, "loading.pak")

def _rle_encode_bytes(data_bytes):
    out = bytearray()
    n = len(data_bytes)
    i = 0
    while i < n:
        v = data_bytes[i]
        cnt = 1
        while i + cnt < n and data_bytes[i + cnt] == v and cnt < 255:
            cnt += 1
        out.append(cnt)
        out.append(v)
        i += cnt
    return bytes(out)

def _load_font(size, bold=False, italic=False):
    from PIL import ImageFont
    if bold and italic:
        cands = [
            "/usr/share/fonts/opentype/urw-base35/P052-BoldItalic.otf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif-BoldItalic.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSerif-BoldItalic.ttf",
            "/usr/share/fonts/truetype/noto/NotoSerif-BoldItalic.ttf",
        ]
    elif bold:
        cands = [
            "/usr/share/fonts/opentype/urw-base35/P052-Bold.otf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",
            "/usr/share/fonts/truetype/noto/NotoSerif-Bold.ttf",
            "/usr/share/fonts/truetype/freefont/FreeSansBold.ttf",
        ]
    elif italic:
        cands = [
            "/usr/share/fonts/opentype/urw-base35/P052-Italic.otf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Italic.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Oblique.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSerif-Italic.ttf",
            "/usr/share/fonts/truetype/noto/NotoSerif-Italic.ttf",
        ]
    else:
        cands = [
            "/usr/share/fonts/opentype/urw-base35/P052-Roman.otf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        ]
    for fp in cands:
        if os.path.exists(fp):
            try:
                return ImageFont.truetype(fp, size)
            except Exception:
                pass
    try:
        return ImageFont.load_default(size=size)
    except Exception:
        return ImageFont.load_default()

def _wrap_text(draw, text, font, max_w):
    words = text.split()
    lines = []
    cur = ""
    for w in words:
        test = (cur + " " + w).strip()
        bb = draw.textbbox((0, 0), test, font=font)
        if bb[2] - bb[0] <= max_w or not cur:
            cur = test
        else:
            lines.append(cur)
            cur = w
    if cur:
        lines.append(cur)
    return lines

def _open_hd_rgba(src, hd_map, stem):
    if stem not in hd_map:
        return None
    try:
        return Image.open(io.BytesIO(src.read(hd_map[stem]))).convert("RGBA")
    except Exception:
        return None

def _fit_rgba(im, max_w, max_h):
    if im is None:
        return None
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    if w <= 0 or h <= 0:
        return None
    sc = min(float(max_w) / w, float(max_h) / h)
    nw = max(4, int(round(w * sc)))
    nh = max(4, int(round(h * sc)))
    return im.resize((nw, nh), Image.Resampling.LANCZOS)

def _paste_shadowed(canvas, sprite, cx, cy, shadow_alpha=110, shadow_off=(6, 9), opacity=1.0):
    if sprite is None:
        return
    from PIL import ImageFilter
    sp = sprite
    if opacity < 0.99:
        r, g, b, a = sp.split()
        a = a.point(lambda p: int(p * opacity))
        sp = Image.merge("RGBA", (r, g, b, a))
    w, h = sp.size
    x = int(cx - w // 2)
    y = int(cy - h // 2)
    if shadow_alpha > 0:
        sh = Image.new("RGBA", (w + 16, h + 16), (0, 0, 0, 0))
        a_ch = sp.split()[3].point(lambda p: int(p * (shadow_alpha / 255.0)))
        blk = Image.new("RGBA", (w, h), (3, 7, 14, 255))
        blk.putalpha(a_ch)
        sh.paste(blk, (8, 8))
        sh = sh.filter(ImageFilter.GaussianBlur(radius=4))
        canvas.alpha_composite(sh, (x - 8 + shadow_off[0], y - 8 + shadow_off[1]))
    canvas.alpha_composite(sp, (x, y))

def _make_vignette_mask(w, h, strength=0.72):
    from PIL import ImageDraw, ImageFilter
    m = Image.new("L", (w, h), int(255 * strength))
    d = ImageDraw.Draw(m)
    pad_x = int(w * 0.10)
    pad_y = int(h * 0.10)
    d.ellipse([pad_x, pad_y, w - pad_x, h - pad_y], fill=0)
    return m.filter(ImageFilter.GaussianBlur(radius=int(min(w, h) * 0.16)))

def _quantize_256_pack(im_rgb, num_colors=192):
    q = im_rgb.quantize(colors=num_colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    pal_raw = q.getpalette() or []
    pal_bytes = bytearray()
    for i in range(256):
        if i < num_colors and i * 3 + 2 < len(pal_raw):
            c15 = rgb8_to_nds15(pal_raw[i*3], pal_raw[i*3+1], pal_raw[i*3+2])
        else:
            c15 = 0x8000
        pal_bytes += struct.pack("<H", c15)
    raw_idx = q.tobytes()
    return bytes(pal_bytes), raw_idx

# 36 Curated Dual-Screen Loading Card Pairs (region_id, category, title, subtitle,
#   seabed, bg_landmark, hero_sprite, accent_sprite, accent_rgb, bot_heading, body_text)
# region_id matches BiomeRegion enum in main.cpp (0..21), or -1 for general tips/arsenal.
LOADING_CARDS = [
    # --- 19 LOCATION INTEL PAIRS (covering all major theaters & 5 brand-new biomes) ---
    (2, "LOCATION INTEL", "TROPICAL LAGOON", "SECTOR 01  •  16°42'S 179°18'E  •  CORAL SHALLOWS",
     "seabed_tropical", "env_tropical_lagoon", "ship_carrier", "anim_dolphin_3",
     (64, 232, 206), "THEATER BRIEFING",
     "Crystal turquoise shallows hide coral reefs, breaching dolphins, and flocks of tropical parrots. Sunlit seabed caustics keep visibility razor-sharp during Clear and Sunset patrols."),

    (1, "LOCATION INTEL", "ANTARCTIC SHELF", "SECTOR 02  •  77°50'S 166°40'E  •  POLAR ICE",
     "seabed_arctic", "env_ice_floe_penguins", "obj_arctic_icebreaker", "wildlife_orca_0",
     (128, 224, 255), "THEATER BRIEFING",
     "Freezing winds sweep past penguin-crowded ice floes and towering glaciers. Watch the frigid depths for hunting orcas and leopard seals beneath blinding snow squalls and emerald auroras."),

    (0, "LOCATION INTEL", "ARCTIC ICEFIELD", "SECTOR 13  •  79°14'N 14°08'E  •  GLACIER PASS",
     "seabed_arctic", "env_ice_floe_bear", "ship_battleship", "wildlife_narwhal_0",
     (148, 234, 255), "THEATER BRIEFING",
     "Drifting sea-ice shelves surround the Svalbard approaches. Polar bears prowl the outer floes while belugas, walruses, and tusked narwhals patrol the icy channels beneath your hulls."),

    (6, "LOCATION INTEL", "MAGMA ARCHIPELAGO", "SECTOR 06  •  63°18'N 20°36'W  •  VOLCANIC RIFT",
     "seabed_volcanic", "obj_island_volcano", "enemy_ship_battleship", "vfx_exp_2",
     (255, 132, 62), "THEATER BRIEFING",
     "Smoldering basalt cones and active magma vents superheat the volcanic seabed. Glowing ember storms and fiery sunsets turn every naval engagement into a crucible of steel and ash."),

    (7, "LOCATION INTEL", "BIOLUMINESCENT ABYSS", "SECTOR 07  •  24°10'N 138°44'E  •  MIDNIGHT ZONE",
     "seabed_biolum", "obj_island_cliff", "ship_submarine", "wildlife_anglerfish_0",
     (92, 245, 224), "THEATER BRIEFING",
     "Beneath pitch-black waters, luminous jellyfish, oarfish, and glowing anglerfish light the trench floor. Night searchlights and sonar waves are your lifeline when darkness falls."),

    (4, "LOCATION INTEL", "EMERALD FJORD", "SECTOR 04  •  62°06'N 07°05'E  •  NORDIC COAST",
     "seabed_fjord", "env_fjord_pine_rock", "obj_lighthouse_rock", "ship_destroyer",
     (96, 224, 168), "THEATER BRIEFING",
     "Pine-crowned granite cliffs funnel dense Atlantic mist across deep emerald waters. Coastline lighthouses sweep through fog banks while agile destroyers maneuver between steep rocky walls."),

    (5, "LOCATION INTEL", "GULF OF EILAT", "SECTOR 52  •  29°33'N 34°57'E  •  RED SEA CORRIDOR",
     "seabed_desert", "env_desert_cliff", "ship_corvette", "wildlife_lionfish_0",
     (255, 186, 86), "THEATER BRIEFING",
     "Sun-baked crimson cliffs frame the warm desert coast of the Red Sea. Beneath the shimmering golden haze, venomous lionfish, rays, and gentle dugongs glide above sandy reefs."),

    (9, "LOCATION INTEL", "MONTEREY KELP FOREST", "SECTOR 18  •  36°36'N 121°54'W  •  PACIFIC SWELL",
     "seabed_kelp", "obj_kelp_flotsam", "ship_destroyer", "wildlife_shark_0",
     (118, 228, 128), "THEATER BRIEFING",
     "Towering emerald kelp canopies sway in the cold Pacific currents. Rolling coastal fog conceals ambushing fleets while sharks, sea lions, and octopuses prowl the dense underwater forest."),

    (10, "LOCATION INTEL", "AMAZON & MANGROVE DELTA", "SECTOR 23  •  00°42'N 49°12'W  •  ESTUARY MAZE",
     "seabed_mangrove", "env_mangrove_island", "obj_tropical_catamaran", "anim_toucan_2",
     (102, 232, 134), "THEATER BRIEFING",
     "Tangled mangrove islands and muddy river mouths turn the delta into a natural ambush zone. Bright toucans soar overhead as sudden tropical rain squalls hammer the narrow straits."),

    (11, "LOCATION INTEL", "MIYAJIMA & JAPAN SEA", "SECTOR 27  •  34°17'N 132°19'E  •  INLAND STRAIT",
     "seabed_japan", "env_japan_sakura_island", "ship_carrier", "wildlife_swordfish_0",
     (255, 148, 188), "THEATER BRIEFING",
     "Cherry-blossom islands watch over historic naval straits where calm sunsets shift swiftly into fierce typhoons. Fast swordfish and deep-sea oarfish dart beneath the patrolling armada."),

    (12, "LOCATION INTEL", "TORTUGA & CARIBBEAN", "SECTOR 32  •  20°03'N 72°47'W  •  CORSAIR WATERS",
     "seabed_barrier_reef", "env_caribbean_fort_island", "obj_sailing_schooner", "wildlife_hammerhead_0",
     (248, 206, 86), "THEATER BRIEFING",
     "Weathered stone fortresses guard turquoise shoals littered with sunken wooden galleons. Hammerhead sharks and whale sharks cruise the warm currents where pirate fleets once ruled."),

    (14, "LOCATION INTEL", "SUNKEN ATLANTIS", "SECTOR 41  •  36°24'N 25°25'E  •  MYTHIC RUINS",
     "seabed_atlantis", "seabed_prop_atlantis_temple", "ship_battleship", "wildlife_squid_0",
     (108, 236, 255), "THEATER BRIEFING",
     "Ancient marble columns and glowing temple arches rest beneath crystal Aegean waters. Auroras shimmer above the forgotten citadel while giant squids circle the submerged sanctuaries."),

    (15, "LOCATION INTEL", "NORTH SEA OIL RIGS", "SECTOR 45  •  56°28'N 03°12'E  •  INDUSTRIAL SEA",
     "seabed_north_sea", "obj_wind_turbine_rig", "obj_cargo_tanker", "obj_radar_rig",
     (154, 198, 236), "THEATER BRIEFING",
     "Steel wind turbines, offshore radar platforms, and heavy tankers brave relentless North Sea gales. Lightning flashes across steel decks as long-range salvos cut through blinding rain."),

    (16, "LOCATION INTEL", "MARIANA TRENCH", "SECTOR 49  •  11°22'N 142°35'E  •  CHALLENGER DEEP",
     "seabed_mariana", "obj_island_volcano", "enemy_ship_carrier", "wildlife_kraken_0",
     (178, 128, 255), "THEATER BRIEFING",
     "The deepest abyss on Earth plunges into crushing darkness lit only by hydrothermal vents. Sonar operators report colossal Kraken silhouettes rising from the rift during midnight storms."),

    (17, "LOCATION INTEL", "PHANTOM SARGASSO", "SECTOR 56  •  26°18'N 69°40'W  •  NEW BIOME",
     "seabed_bermuda", "env_bermuda_wreck_island", "obj_ghost_frigate", "obj_bermuda_obelisk",
     (104, 248, 196), "BERMUDA GRAVEYARD",
     "Thick sargasso weed rafts and eerie sea-fog entangle centuries of lost warships. A spectral Ghost Frigate drifts past skull reefs and glowing obelisks where compass needles spin wild."),

    (18, "LOCATION INTEL", "NEON CYBER HARBOR", "SECTOR 58  •  35°32'N 139°54'E  •  NEW BIOME",
     "seabed_cyber", "env_cyber_seastead", "obj_cyber_hydrofoil", "obj_cyber_beacon_tower",
     (66, 236, 255), "FUTURE SEASTEAD",
     "Illuminated floating seasteads, beacon towers, and autonomous drone buoys turn the night ocean into a neon circuit. High-speed cyber hydrofoils skim over subsea data cable nodes."),

    (19, "LOCATION INTEL", "AMETHYST CRYSTAL SEA", "SECTOR 60  •  44°12'S 167°50'E  •  NEW BIOME",
     "seabed_crystal", "env_crystal_spire_island", "obj_crystal_skiff", "wildlife_seadragon_0",
     (218, 134, 255), "PRISM GROTTO",
     "Luminous amethyst spires and crystalline sea arches refract aurora light across shimmering waters. Rare leafy Sea Dragons glide gracefully among floating crystal shards and glowing geodes."),

    (20, "LOCATION INTEL", "VENICE LAGOON", "SECTOR 62  •  45°26'N 12°20'E  •  NEW BIOME",
     "seabed_venice", "env_venice_palazzo_island", "obj_venice_gondola", "obj_venice_fortress",
     (248, 194, 108), "ADRIATIC CANALS",
     "Renaissance palazzos, brick sea fortresses, and wooden mooring pilings frame historic Adriatic waters. Traditional gondolas navigate calm golden canals above sunken Roman amphorae."),

    (21, "LOCATION INTEL", "SOLAR PINK SALT FLATS", "SECTOR 64  •  20°14'S 67°28'W  •  NEW BIOME",
     "seabed_salt_pink", "env_salt_mesa_island", "obj_salt_harvester", "anim_flamingo_1",
     (255, 146, 198), "FLAMINGO SHOALS",
     "Mineral-rich rose waters and blinding white salt mesas create a surreal mirror-like horizon. Flocks of pink flamingos soar past salt harvesters and crystalline brine floes."),

    # --- 7 COMBAT & TACTICAL TIPS ---
    (-1, "COMBAT TIP", "BONUS SHOT MOMENTUM", "TACTICAL DOCTRINE  •  STREAK REWARDS",
     "seabed_mediterranean", "vfx_exp_3", "ship_destroyer", "vfx_fire_2",
     (255, 206, 74), "CAPTAIN'S TIP",
     "Direct hits award immediate bonus shots: up to +2 on Easy and +1 on Normal or Hard (Extreme gives 1 strict shot per turn). Chain hit streaks to automatically refill special weapon charges!"),

    (-1, "COMBAT TIP", "TURN-ZERO DEPLOYMENT", "FLEET FORMATION  •  PRE-BATTLE TACTICS",
     "seabed_atlantic", "obj_radar_rig", "ship_carrier", "ship_submarine",
     (92, 232, 255), "CAPTAIN'S TIP",
     "Before firing your very first shot, switch to MY FLEET (press X or tap FLT) and tap any of your warships to rotate its hull! Rearranging your formation throws off enemy search patterns."),

    (-1, "COMBAT TIP", "MISSILE FOLLOW-CAM", "OPTICAL EO/IR  •  16 FLIGHT SITUATIONS",
     "seabed_north_sea", "vfx_missile_mach_cone_0", "cam_missile_cruise_0", "vfx_missile_flare_0",
     (255, 162, 72), "CINEMATIC CONTROLS",
     "Rare Follow-Cam events track missiles through VLS boost, Mach cones, flares, AA flak, and Bullet-Time kills! Press L or R mid-flight to switch between CHASE, DIVE, OPTIC, and Thermal FLIR."),

    (-1, "COMBAT TIP", "3D TACTICAL ZOOM & PAN", "CAMERA CONTROLS  •  2.5D & TOP-DOWN",
     "seabed_tropical", "obj_heli_body", "ship_battleship", "obj_rhib_patrol",
     (86, 240, 186), "CAMERA TIP",
     "Tap Z+ / Z- or hold L / R to zoom smoothly up to 2.8x and drag the touch screen to inspect ships and wildlife up close. Press B or tap 2.5D/TOP anytime to toggle camera angle."),

    (-1, "COMBAT TIP", "HIDDEN SEA MINES", "HAZARD ALERT  •  3X3 CHAIN DETONATION",
     "seabed_north_sea", "vfx_exp_5", "obj_sea_mine", "obj_sonar_buoy",
     (255, 96, 108), "HAZARD BRIEFING",
     "Hidden naval sea mines activate from Stage 30 (Stage 20 on Hard, Stage 15 on Extreme). Striking a mine triggers a massive 3x3 chain blast and ends your turn — sweep with Sonar first!"),

    (-1, "COMBAT TIP", "DRIFTING SUPPLY CRATES", "LOGISTICS  •  HULL REPAIR & RELOAD",
     "seabed_barrier_reef", "obj_buoy", "obj_supply_crate", "obj_lifeboat",
     (96, 246, 174), "LOGISTICS TIP",
     "Supply crates drift across the warzone from Stage 55 (Stage 20 on Easy). Shoot a crate before its timer expires to either repair a damaged friendly hull cell or recharge a special weapon!"),

    (-1, "COMBAT TIP", "DIFFICULTY & RANKS", "CADET  •  CAPTAIN  •  ADMIRAL  •  LEGEND",
     "seabed_volcanic", "enemy_ship_battleship", "ship_battleship", "vfx_exp_1",
     (255, 198, 84), "COMMAND DOCTRINE",
     "Four difficulty tiers scale enemy AI accuracy, multi-missile barrages, smart weapon unlock stages, and score multipliers up to 2.25x. Each of your 3 save slots tracks its own campaign rank!"),

    # --- 6 ARSENAL & WEAPONS FILES ---
    (-1, "ARSENAL FILE", "CRUISE CANNON (INF)", "MAIN BATTERY  •  UNLIMITED AMMO",
     "seabed_atlantic", "vfx_missile_launch_0", "proj_cruise_missile_0", "vfx_exp_2",
     (102, 208, 255), "WEAPONS SPEC",
     "Your primary guided cruise missile battery never runs dry. High-arc trajectories deliver reliable pinpoint strikes and build hit streaks that unlock extra charges for heavy ordnance."),

    (-1, "ARSENAL FILE", "TACTICAL SONAR (S50)", "RECON SUITE  •  3X3 ACTIVE SCAN",
     "seabed_biolum", "vfx_sonar_wave", "obj_sonar_buoy", "ship_submarine",
     (66, 245, 184), "WEAPONS SPEC",
     "Unlocks at Stage 50. Sweeps a 3x3 grid area without ending your turn, locking green contact markers onto hidden enemy hulls and revealing deadly sea mines before you fire."),

    (-1, "ARSENAL FILE", "HEAVY TORPEDO (S54)", "SUB-SURFACE  •  FULL COLUMN RUN",
     "seabed_fjord", "vfx_torpedo_wake", "proj_torpedo", "enemy_ship_destroyer",
     (76, 212, 255), "WEAPONS SPEC",
     "Unlocks at Stage 54. Runs straight up an entire column beneath the waves until detonating against the first enemy ship hull in its path — clearing every empty cell it passes along the way."),

    (-1, "ARSENAL FILE", "5-ROCKET SALVO (S58)", "AREA BARRAGE  •  CROSS PATTERN",
     "seabed_volcanic", "vfx_exp_3", "proj_salvo_rocket_0", "vfx_missile_flame_0",
     (255, 108, 146), "WEAPONS SPEC",
     "Unlocks at Stage 58. Launches five high-speed rockets simultaneously in a cross pattern across the center and four adjacent cells — ideal for shattering large capital ships."),

    (-1, "ARSENAL FILE", "TWIN FIGHTER JETS (S62)", "AIR STRIKE  •  HORIZONTAL SWEEP",
     "seabed_mediterranean", "vfx_jet_contrail", "vfx_fighter_jet", "proj_aerial_bomb",
     (255, 186, 76), "WEAPONS SPEC",
     "Unlocks at Stage 62. Calls in supersonic fighter jets to roar across a full horizontal row, dropping precision aerial bombs onto up to four unhit target cells in a single pass."),

    (-1, "ARSENAL FILE", "ORBITAL SATELLITE (S66)", "SPACE RECON  •  GLOBAL LOCK-ON",
     "seabed_cyber", "obj_cyber_beacon_tower", "obj_satellite", "vfx_sonar_wave",
     (198, 142, 255), "WEAPONS SPEC",
     "Unlocks at Stage 66. Deploys an orbital spy satellite that sweeps the entire theater from space and automatically pins two unrevealed enemy warship coordinates onto your radar."),

    # --- 4 FLEET, WILDLIFE & PROGRESSION DOSSIERS ---
    (-1, "FLEET DOSSIER", "CARRIER & BATTLESHIP", "CAPITAL SHIPS  •  4 TO 5 HULL CELLS",
     "seabed_atlantic", "vfx_ship_wake", "ship_carrier", "ship_battleship",
     (118, 212, 255), "NAVAL INTELLIGENCE",
     "Heavy Aircraft Carriers and Battleships join the fleet from Stage 5 and reach full 5-cell armor by Stage 15. Sinking a capital ship earns huge bonus points and triggers dramatic Kill-Cams!"),

    (-1, "FLEET DOSSIER", "SUBMARINE & GUNBOAT", "STEALTH CRAFT  •  1 TO 3 HULL CELLS",
     "seabed_kelp", "vfx_bubble_cluster", "ship_submarine", "ship_gunboat",
     (102, 238, 198), "NAVAL INTELLIGENCE",
     "Agile 1-cell Attack Gunboats deploy starting at Stage 10. Because they hide inside a single square, combine checkerboard cannon spacing with Sonar or Satellite sweeps to finish them fast."),

    (-1, "ECOSYSTEM LOG", "LIVING OCEAN WORLD", "24 MARINE SPECIES  •  22 BIOMES",
     "seabed_barrier_reef", "anim_dolphin_5", "wildlife_whaleshark_0", "wildlife_turtle_0",
     (76, 238, 218), "MARITIME REPORT",
     "Every theater teems with authentic life: whale sharks, manta rays, jumping dolphins, diving seabirds, and patrol vessels. Underwater wildlife even detects and steers cleanly around sunken wrecks!"),

    (-1, "CAMPAIGN INTEL", "STAGE & BIOME SELECT", "MILESTONE UNLOCK  •  STAGE 70",
     "seabed_crystal", "env_crystal_spire_island", "ship_carrier", "obj_venice_gondola",
     (255, 220, 96), "PROGRESSION BRIEF",
     "Conquer Campaign Stage 70 to unlock Stage + Biome Select and Free Skirmish mode in the Main Menu — letting you freely deploy to any of the 65 theaters and 100 stages anytime!"),
]

def _render_loading_pair(idx, card, src, hd_map, fonts, vig_top, vig_bot):
    from PIL import ImageDraw, ImageFilter, ImageEnhance
    (region_id, cat, title, subtitle, sb_stem, bg_stem, hero_stem, acc_stem,
     accent, bot_hdr, body_text) = card
    ar, ag, ab = accent

    # 2x supersampled canvas (512x384 -> crisp 256x192 via LANCZOS!)
    W, H = 512, 384

    # -------------------- TOP SCREEN: HD DIORAMA ARTWORK --------------------
    sb_im = _open_hd_rgba(src, hd_map, sb_stem)
    if sb_im is not None:
        top_bg = sb_im.convert("RGB").resize((W, H), Image.Resampling.BICUBIC)
        top_bg = ImageEnhance.Brightness(top_bg).enhance(0.66)
        top_bg = ImageEnhance.Contrast(top_bg).enhance(1.16)
    else:
        top_bg = Image.new("RGB", (W, H), (10, 26, 46))

    # Subtle tinted atmosphere wash & vignette
    top = top_bg.convert("RGBA")
    tint_ov = Image.new("RGBA", (W, H), (ar // 5, ag // 5, ab // 5, 58))
    top = Image.alpha_composite(top, tint_ov)

    # Diagonal tactical chart grid lines (very subtle)
    grid_ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(grid_ov, "RGBA")
    for gx in range(0, W, 64):
        gd.line([(gx, 0), (gx, H)], fill=(ar, ag, ab, 24), width=1)
    for gy in range(0, H, 64):
        gd.line([(0, gy), (W, gy)], fill=(ar, ag, ab, 24), width=1)
    top = Image.alpha_composite(top, grid_ov)

    # Soft central spotlight behind hero model
    spot = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(spot, "RGBA").ellipse([76, 48, W - 76, H - 74], fill=(ar, ag, ab, 68))
    spot = spot.filter(ImageFilter.GaussianBlur(radius=34))
    top = Image.alpha_composite(top, spot)

    # Composite 3 real HD game models in layered depth!
    bg_sp   = _fit_rgba(_open_hd_rgba(src, hd_map, bg_stem),   205, 170)
    hero_sp = _fit_rgba(_open_hd_rgba(src, hd_map, hero_stem), 275, 165)
    acc_sp  = _fit_rgba(_open_hd_rgba(src, hd_map, acc_stem),  145, 118)

    _paste_shadowed(top, bg_sp,   392, 134, shadow_alpha=95,  shadow_off=(8, 10), opacity=0.88)
    _paste_shadowed(top, hero_sp, 224, 184, shadow_alpha=145, shadow_off=(8, 12), opacity=1.00)
    _paste_shadowed(top, acc_sp,  388, 226, shadow_alpha=105, shadow_off=(6, 8),  opacity=0.95)

    # Dark cinematic vignette around edges
    vig_layer = Image.new("RGBA", (W, H), (4, 10, 18, 255))
    vig_layer.putalpha(vig_top)
    top = Image.alpha_composite(top, vig_layer)

    # Top sleek category pill + file counter + bottom frosted dossier title bar
    td = ImageDraw.Draw(top, "RGBA")
    # Outer metallic bevel frame
    td.rectangle([8, 8, W - 9, H - 9], outline=(ar, ag, ab, 175), width=2)
    td.rectangle([14, 14, W - 15, H - 15], outline=(190, 225, 245, 62), width=1)

    # Category pill (top-left)
    cat_bb = td.textbbox((0, 0), cat, font=fonts["badge"])
    cat_w = (cat_bb[2] - cat_bb[0]) + 28
    td.rectangle([20, 20, 20 + cat_w, 50], fill=(8, 18, 30, 225), outline=(ar, ag, ab, 235), width=2)
    td.rectangle([20, 20, 26, 50], fill=(ar, ag, ab, 255))
    td.text((34, 24), cat, font=fonts["badge"], fill=(ar, ag, ab, 255))

    # File index badge (top-right)
    idx_txt = f"INTEL {idx + 1:02d}/{len(LOADING_CARDS):02d}"
    ib = td.textbbox((0, 0), idx_txt, font=fonts["badge"])
    iw = (ib[2] - ib[0]) + 22
    td.rectangle([W - 20 - iw, 20, W - 20, 50], fill=(8, 18, 30, 210), outline=(110, 170, 210, 145), width=1)
    td.text((W - 20 - iw + 11, 24), idx_txt, font=fonts["badge"], fill=(205, 232, 250, 240))

    # Bottom title banner (dark frosted gradient band)
    td.rectangle([10, 286, W - 10, H - 10], fill=(5, 13, 24, 224))
    td.line([(10, 286), (W - 10, 286)], fill=(ar, ag, ab, 230), width=2)

    # Corner diamond accents on title divider
    for dx_c in (24, W - 24):
        td.polygon([(dx_c, 280), (dx_c + 6, 286), (dx_c, 292), (dx_c - 6, 286)], fill=(ar, ag, ab, 255))

    # Bold Title + crisp Subtitle
    tb = td.textbbox((0, 0), title, font=fonts["title"])
    t_font = fonts["title"] if (tb[2] - tb[0]) <= (W - 44) else fonts["title_sm"]
    td.text((26, 297), title, font=t_font, fill=(0, 0, 0, 220))
    td.text((24, 295), title, font=t_font, fill=(248, 242, 226, 255))

    sb = td.textbbox((0, 0), subtitle, font=fonts["sub"])
    s_font = fonts["sub"] if (sb[2] - sb[0]) <= (W - 44) else fonts["sub_sm"]
    td.text((25, 342), subtitle, font=s_font, fill=(ar, ag, ab, 245))

    top256 = top.convert("RGB").resize((256, 192), Image.Resampling.LANCZOS)

    # -------------------- BOTTOM SCREEN: STYLIZED BRIEFING CARD --------------------
    bot = Image.new("RGBA", (W, H), (7, 16, 28, 255))

    # Soft tinted seabed texture at low opacity for nautical blueprint richness
    if sb_im is not None:
        sb_dim = sb_im.convert("RGB").resize((W, H), Image.Resampling.BICUBIC)
        sb_dim = ImageEnhance.Brightness(sb_dim).enhance(0.22).convert("RGBA")
        sb_dim.putalpha(92)
        bot = Image.alpha_composite(bot, sb_dim)

    # Watermark of hero sprite gently faded on right half of briefing area
    if hero_sp is not None:
        wm = _fit_rgba(hero_sp, 220, 145)
        _paste_shadowed(bot, wm, 380, 175, shadow_alpha=0, opacity=0.14)

    # Subtle nautical chart grid & radar ring watermark
    bg_ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    bd = ImageDraw.Draw(bg_ov, "RGBA")
    for gx in range(32, W, 48):
        bd.line([(gx, 12), (gx, 292)], fill=(ar, ag, ab, 18), width=1)
    for gy in range(32, 292, 48):
        bd.line([(12, gy), (W - 12, gy)], fill=(ar, ag, ab, 18), width=1)
    for rr in (48, 86, 124):
        bd.ellipse([432 - rr, 156 - rr, 432 + rr, 156 + rr], outline=(ar, ag, ab, 24), width=1)
    bot = Image.alpha_composite(bot, bg_ov)

    vig_b = Image.new("RGBA", (W, H), (3, 8, 16, 255))
    vig_b.putalpha(vig_bot)
    bot = Image.alpha_composite(bot, vig_b)

    bd2 = ImageDraw.Draw(bot, "RGBA")
    # Outer stylized double nautical frame
    bd2.rectangle([8, 8, W - 9, H - 9], outline=(ar, ag, ab, 175), width=2)
    bd2.rectangle([16, 16, W - 17, 294], fill=(6, 14, 24, 165), outline=(ar, ag, ab, 120), width=1)
    for cx_c, cy_c in ((16, 16), (W - 17, 16), (16, 294), (W - 17, 294)):
        bd2.polygon([(cx_c, cy_c - 6), (cx_c + 6, cy_c), (cx_c, cy_c + 6), (cx_c - 6, cy_c)], fill=(ar, ag, ab, 235))

    # Top Briefing Header inside card
    bd2.rectangle([17, 17, W - 18, 62], fill=(ar // 7 + 8, ag // 7 + 14, ab // 7 + 22, 220))
    bd2.line([(17, 62), (W - 18, 62)], fill=(ar, ag, ab, 210), width=2)
    bd2.rectangle([28, 30, 34, 50], fill=(ar, ag, ab, 255))
    bd2.text((44, 26), bot_hdr, font=fonts["hdr"], fill=(ar, ag, ab, 255))

    # Small category tag on right of briefing header
    cb = bd2.textbbox((0, 0), cat, font=fonts["badge_sm"])
    bd2.text((W - 30 - (cb[2] - cb[0]), 31), cat, font=fonts["badge_sm"], fill=(185, 218, 240, 210))

    # Crisp wrapped English body text (guaranteed to fit comfortably above y=288!)
    body_font = fonts["body"]
    lines = _wrap_text(bd2, body_text, body_font, W - 76)
    if len(lines) > 5:
        body_font = fonts["body_sm"]
        lines = _wrap_text(bd2, body_text, body_font, W - 76)
    line_h = 37 if len(lines) <= 5 else 31
    total_h = len(lines) * line_h
    y_text = 68 + max(10, (220 - total_h) // 2)
    for line in lines:
        bd2.text((38, y_text + 2), line, font=body_font, fill=(0, 0, 0, 215))
        bd2.text((36, y_text),     line, font=body_font, fill=(238, 245, 252, 255))
        y_text += line_h

    # Dedicated clean dark bottom dock (y = 300..376 -> 150..188 on 1x screen)
    # Main.cpp renders the LIVE 60 FPS animated progress bar, percentage & tips nav here!
    bd2.rectangle([16, 302, W - 17, H - 16], fill=(4, 11, 20, 238), outline=(ar, ag, ab, 145), width=2)

    bot256 = bot.convert("RGB").resize((256, 192), Image.Resampling.LANCZOS)
    return top256, bot256

def build_loading_screens_pak(src, hd_map):
    fonts = {
        "title":    _load_font(34, bold=True),
        "title_sm": _load_font(28, bold=True),
        "sub":      _load_font(17, bold=True),
        "sub_sm":   _load_font(14, bold=True),
        "badge":    _load_font(17, bold=True),
        "badge_sm": _load_font(14, bold=True),
        "hdr":      _load_font(23, bold=True),
        "body":     _load_font(22, bold=False),
        "body_sm":  _load_font(19, bold=False),
    }
    vig_top = _make_vignette_mask(512, 384, strength=0.68)
    vig_bot = _make_vignette_mask(512, 384, strength=0.52)

    count = len(LOADING_CARDS)
    # Header: 4s magic ("NLDS") + I count
    # Entry: <iIIIIIIIIIIII (13 x 4B = 52 bytes):
    #   regionId, topPalOff, topRleOff, topRleLen, botPalOff,
    #   botTileOff[0..3], botTileLen[0..3]
    cur_off = 8 + count * 52
    dir_entries = []
    blobs = []

    for idx, card in enumerate(LOADING_CARDS):
        top256, bot256 = _render_loading_pair(idx, card, src, hd_map, fonts, vig_top, vig_bot)

        tpal, traw = _quantize_256_pack(top256, num_colors=176)
        trle = _rle_encode_bytes(traw)

        bpal, braw = _quantize_256_pack(bot256, num_colors=128)
        # Slice 256x192 bottom image into 4 GPU tiles: 128x128, 128x128, 128x64, 128x64
        def slice_tile(x0, y0, tw, th):
            buf = bytearray(tw * th)
            for row in range(th):
                src_off = (y0 + row) * 256 + x0
                buf[row * tw : (row + 1) * tw] = braw[src_off : src_off + tw]
            return _rle_encode_bytes(bytes(buf))

        btiles = [
            slice_tile(0,   0,   128, 128),
            slice_tile(128, 0,   128, 128),
            slice_tile(0,   128, 128,  64),
            slice_tile(128, 128, 128,  64),
        ]

        tpal_off = cur_off; cur_off += len(tpal); blobs.append(tpal)
        trle_off = cur_off; cur_off += len(trle); blobs.append(trle)
        bpal_off = cur_off; cur_off += len(bpal); blobs.append(bpal)
        bt_offs = []
        bt_lens = []
        for bt in btiles:
            bt_offs.append(cur_off)
            bt_lens.append(len(bt))
            cur_off += len(bt)
            blobs.append(bt)

        dir_entries.append((
            card[0], tpal_off, trle_off, len(trle), bpal_off,
            bt_offs[0], bt_offs[1], bt_offs[2], bt_offs[3],
            bt_lens[0], bt_lens[1], bt_lens[2], bt_lens[3]
        ))

    with open(OUT_LOAD, "wb") as fl:
        fl.write(struct.pack("<4sI", b"NLDS", count))
        for e in dir_entries:
            fl.write(struct.pack("<iIIIIIIIIIIII", *e))
        for b in blobs:
            fl.write(b)

    return count, os.path.getsize(OUT_LOAD)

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

    load_cnt, load_sz = build_loading_screens_pak(src, hd_map)
    src.close()
    gfx_mb  = os.path.getsize(OUT_GFX) / (1024.0 * 1024.0)
    sfx_mb  = os.path.getsize(OUT_SFX) / (1024.0 * 1024.0)
    load_mb = load_sz / (1024.0 * 1024.0)
    print(f"[pack_assets] Done! 3D GFX: {len(entries)}/{len(gfx_stems)} ({gfx_mb:.2f} MB) | Audio: {sfx_ok}/{len(sfx_stems)} ({sfx_mb:.2f} MB) | Loading Pairs: {load_cnt} ({load_cnt*2} imgs, {load_mb:.2f} MB) | Total NitroFS: {gfx_mb+sfx_mb+load_mb:.2f} MB")

if __name__ == "__main__":
    main()
