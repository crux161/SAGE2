"""Bake 4 shared 2048x2048 PBR Trim Sheet Masters (10.24 px/cm = 2.0 m tile) for Meiro Machi.

Run via Blender's bundled Python (which includes numpy 2.3+ and image I/O, zero network needed):
    /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
        -P assets/world/machi/source/trims.py

Grounds micro-surface detail in the repository's unmodified CC0 Poly Haven scans
(kaido/maps/rock_surface, kaido/maps/rough_wood, iso/maps/rock_face_04, iso/maps/seaside_rock)
and layers baked height-to-normal relief, wet joint seepage (roughness 0.15-0.30),
chalky mineral efflorescence, yakisugi char, salt-bleached driftwood, damp cracked shikkui plaster,
kawara clay roof tiles, and rusted iron hardware.
"""

from hashlib import sha256
from pathlib import Path
import numpy as np
import bpy

KIT = Path(__file__).resolve().parents[1]
WORLD = KIT.parent
MAPS = KIT / "maps"
MAPS.mkdir(parents=True, exist_ok=True)
SIZE = 2048


def load_img(path: Path, size: int = SIZE, srgb: bool = True) -> np.ndarray:
    img = bpy.data.images.load(str(path), check_existing=False)
    w, h = img.size
    arr = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(arr)
    bpy.data.images.remove(img)
    arr = arr.reshape((h, w, 4))[:, :, :3]
    # Nearest/bilinear tile to target size (sources are 1024x1024 seamless -> tile 2x2 for 2048!)
    if w == size // 2 and h == size // 2:
        arr = np.tile(arr, (2, 2, 1))
    elif w != size or h != size:
        ys = (np.arange(size) * h // size) % h
        xs = (np.arange(size) * w // size) % w
        arr = arr[np.ix_(ys, xs)]
    if srgb:
        # Convert sRGB to linear for physically correct PBR blending
        arr = np.where(arr <= 0.04045, arr / 12.92, ((arr + 0.055) / 1.055) ** 2.4)
    return arr


def save_jpg(path: Path, rgb: np.ndarray, srgb: bool = True, quality: int = 92) -> None:
    arr = np.clip(rgb, 0.0, 1.0)
    if srgb:
        arr = np.where(arr <= 0.0031308, arr * 12.92, 1.055 * (arr ** (1.0 / 2.4)) - 0.055)
    h, w, _ = arr.shape
    rgba = np.ones((h, w, 4), dtype=np.float32)
    rgba[:, :, :3] = np.clip(arr, 0.0, 1.0)
    img = bpy.data.images.new(path.name, width=w, height=h, alpha=False, float_buffer=False)
    img.colorspace_settings.name = "sRGB" if srgb else "Non-Color"
    img.pixels.foreach_set(rgba.ravel())
    scene = bpy.context.scene
    scene.render.image_settings.file_format = "JPEG"
    scene.render.image_settings.quality = quality
    scene.render.image_settings.color_mode = "RGB"
    img.save_render(str(path), scene=scene)
    bpy.data.images.remove(img)


def smooth_noise(h: int, w: int, freq_y: int, freq_x: int, seed: int) -> np.ndarray:
    """Periodic 2D value noise (seamless horizontally and vertically)."""
    rng = np.random.default_rng(seed)
    grid = rng.random((freq_y, freq_x), dtype=np.float32)
    y = np.linspace(0, freq_y, h, endpoint=False, dtype=np.float32)
    x = np.linspace(0, freq_x, w, endpoint=False, dtype=np.float32)
    yi = np.floor(y).astype(np.int32)
    xi = np.floor(x).astype(np.int32)
    yf = y - yi
    xf = x - xi
    yf = yf * yf * (3.0 - 2.0 * yf)
    xf = xf * xf * (3.0 - 2.0 * xf)
    y0 = yi % freq_y
    y1 = (yi + 1) % freq_y
    x0 = xi % freq_x
    x1 = (xi + 1) % freq_x
    c00 = grid[y0[:, None], x0[None, :]]
    c10 = grid[y0[:, None], x1[None, :]]
    c01 = grid[y1[:, None], x0[None, :]]
    c11 = grid[y1[:, None], x1[None, :]]
    top = c00 * (1.0 - xf[None, :]) + c10 * xf[None, :]
    bot = c01 * (1.0 - xf[None, :]) + c11 * xf[None, :]
    return top * (1.0 - yf[:, None]) + bot * yf[:, None]


def fbm(h: int, w: int, base_y: int, base_x: int, seed: int, octaves: int = 4) -> np.ndarray:
    out = np.zeros((h, w), dtype=np.float32)
    amp = 0.5
    tot = 0.0
    for o in range(octaves):
        out += amp * smooth_noise(h, w, base_y * (2 ** o), base_x * (2 ** o), seed + o * 31)
        tot += amp
        amp *= 0.5
    return out / tot


def height_to_normal(height: np.ndarray, strength: float = 4.0) -> np.ndarray:
    """Convert scalar heightfield (row 0 = bottom V=0) to OpenGL tangent-space normal."""
    # Roll along X (U seamless) and clamp along Y (band boundaries)
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * strength
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * strength
    nx = -dx
    ny = -dy
    nz = np.ones_like(height)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    return np.stack([nx * inv, ny * inv, nz * inv], axis=-1)


def blend_normals(n1_rgb: np.ndarray, n2_vec: np.ndarray, w2: float = 0.75) -> np.ndarray:
    """Reoriented normal blend (linear [0,1] RGB scan + vector normal -> [0,1] OpenGL RGB)."""
    v1 = n1_rgb * 2.0 - 1.0
    nx = v1[:, :, 0] + n2_vec[:, :, 0] * w2
    ny = v1[:, :, 1] + n2_vec[:, :, 1] * w2
    nz = np.maximum(0.15, v1[:, :, 2] * n2_vec[:, :, 2])
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    out = np.stack([nx * inv, ny * inv, nz * inv], axis=-1)
    return np.clip(out * 0.5 + 0.5, 0.0, 1.0)


def build_shared_relief():
    """Construct the high-detail geometric height/mask/ID layout shared across all 4 variants."""
    H = W = SIZE
    u = np.linspace(0.0, 1.0, W, endpoint=False, dtype=np.float32)[None, :]
    v = np.linspace(0.0, 1.0, H, endpoint=False, dtype=np.float32)[:, None]

    height = np.full((H, W), 0.5, dtype=np.float32)
    ao = np.ones((H, W), dtype=np.float32)
    seepage = np.zeros((H, W), dtype=np.float32)
    efflor = np.zeros((H, W), dtype=np.float32)
    rust = np.zeros((H, W), dtype=np.float32)
    metal = np.zeros((H, W), dtype=np.float32)
    band_id = np.zeros((H, W), dtype=np.int32)

    n_fine = fbm(H, W, 16, 16, 101, 4)
    n_streak = fbm(H, W, 4, 48, 202, 4)  # Vertical drip streaks
    n_crack = np.abs(fbm(H, W, 12, 12, 303, 4) - 0.5)

    # ---- BAND 0 (V: 0.000..0.250 -> rows 0..512): Ishigaki interlocking stone masonry ----
    r0, r1 = 0, 512
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    lu = u
    # 3 staggered courses of dry-laid cyclopean stone blocks
    rows = 3
    row_f = lv * rows
    row_i = np.floor(row_f).astype(np.int32)
    row_t = row_f - row_i
    # Slight wavy horizontal bed joint
    wobble = 0.06 * np.sin(lu * 2.0 * np.pi * 3.0 + row_i * 1.9) + 0.04 * (n_fine[r0:r1] - 0.5)
    row_t_w = np.clip(row_t + wobble, 0.0, 1.0)
    cols = 4
    shift = (row_i % 2) * 0.5 + (row_i == 2) * 0.25
    col_f = (lu * cols + shift) % cols
    col_t = col_f - np.floor(col_f)
    col_t_w = np.clip(col_t + 0.05 * (n_fine[r0:r1] - 0.5), 0.0, 1.0)

    # Distance to mortarless joints (chiseled pillowed block faces)
    dh = np.minimum(row_t_w, 1.0 - row_t_w)
    dv = np.minimum(col_t_w, 1.0 - col_t_w)
    joint_h = np.clip(dh / 0.09, 0.0, 1.0)
    joint_v = np.clip(dv / 0.075, 0.0, 1.0)
    pillow = np.minimum(joint_h, joint_v) ** 0.55
    block_var = 0.85 + 0.30 * smooth_noise(bh, W, 6, 8, 404)
    stone_h = 0.12 + 0.78 * pillow * (0.75 + 0.25 * n_fine[r0:r1]) * block_var
    height[r0:r1] = stone_h
    ao[r0:r1] = 0.25 + 0.75 * (pillow ** 0.65)
    # Wet seepage weeping downward from vertical & horizontal mortarless joints
    weep_src = (1.0 - joint_v) ** 2.2 + 0.5 * (1.0 - joint_h) ** 2.8
    seep_band = np.clip(
        weep_src * 0.72 + (1.0 - lv) * 0.28 * n_streak[r0:r1] + (n_streak[r0:r1] > 0.68) * 0.42,
        0.0,
        1.0,
    )
    seepage[r0:r1] = seep_band
    # Organic patchy chalky white mineral efflorescence rimming joints (never flat stripes)
    eff_patch = np.clip((n_fine[r0:r1] - 0.36) * 2.4, 0.0, 1.0) * np.clip((n_streak[r0:r1] - 0.30) * 1.9, 0.0, 1.0)
    efflor[r0:r1] = np.clip(((1.0 - joint_h) ** 1.6 * 0.9 + (1.0 - joint_v) ** 2.0 * 0.6) * eff_patch * 1.35, 0.0, 0.85)
    band_id[r0:r1] = 0

    # ---- BAND 1 (V: 0.250..0.4375 -> rows 512..896): Damp cracked shikkui plaster ----
    r0, r1 = 512, 896
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    crack_mask = np.clip(1.0 - n_crack[r0:r1] / 0.022, 0.0, 1.0)
    plaster_h = 0.62 + 0.14 * n_fine[r0:r1] - 0.38 * crack_mask
    # Top cornice shadow lip + lower timber dado seam
    lip = np.clip(np.minimum(lv, 1.0 - lv) / 0.05, 0.0, 1.0)
    height[r0:r1] = plaster_h * (0.65 + 0.35 * lip)
    ao[r0:r1] = (0.45 + 0.55 * lip) * (1.0 - 0.52 * crack_mask)
    # Heavy vertical seepage streaks dropping from eaves (top) and rising damp (bottom)
    seepage[r0:r1] = np.clip((lv ** 2.2) * n_streak[r0:r1] * 1.35 + ((1.0 - lv) ** 2.5) * 0.72 + crack_mask * 0.45, 0.0, 1.0)
    efflor[r0:r1] = np.clip(((1.0 - lv) ** 1.8) * (0.55 + 0.65 * n_fine[r0:r1]) + crack_mask * 0.4, 0.0, 1.0)
    band_id[r0:r1] = 1

    # ---- BAND 2 (V: 0.4375..0.625 -> rows 896..1280): Weatherboard planks (yakisugi / driftwood) ----
    r0, r1 = 896, 1280
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # 8 overlapping clapboard planks (each ~4.7 cm -> crisp structural rhythm)
    planks = 8
    pf = lv * planks
    pi = np.floor(pf).astype(np.int32)
    pt = pf - pi
    # Clapboard overlap bevel: thick shadow lip at bottom of each plank
    plank_h = 0.25 + 0.55 * (1.0 - pt) * np.clip(pt / 0.11, 0.0, 1.0)
    # Staggered vertical plank butt joints
    butt = np.abs(((u * 3.0 + (pi % 3) * 0.37) % 1.0) - 0.5)
    butt_groove = np.clip(butt / 0.012, 0.0, 1.0)
    grain = smooth_noise(bh, W, 64, 6, 505)
    height[r0:r1] = plank_h * (0.85 + 0.15 * grain) * (0.55 + 0.45 * butt_groove)
    ao[r0:r1] = (0.38 + 0.62 * np.clip(pt / 0.14, 0.0, 1.0)) * (0.45 + 0.55 * butt_groove)
    # Rusted nail-head weep streaks dripping down from butt joints
    nail_u = np.exp(-((butt / 0.022) ** 2))
    rust[r0:r1] = np.clip(nail_u * (1.0 - pt) * 0.92, 0.0, 1.0)
    seepage[r0:r1] = np.clip((1.0 - np.clip(pt / 0.18, 0.0, 1.0)) * 0.72 + n_streak[r0:r1] * 0.38, 0.0, 1.0)
    efflor[r0:r1] = np.clip(((1.0 - lv) ** 2.6) * 0.55 * n_fine[r0:r1], 0.0, 1.0)
    band_id[r0:r1] = 2

    # ---- BAND 3 (V: 0.625..0.8125 -> rows 1280..1664): Weathered Kawara clay roof tiles ----
    r0, r1 = 1280, 1664
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # 10 undulating pantile flutes across 2.0 m (20 cm pitch!) x 3 overlapping courses
    flute_phase = u * 10.0 * 2.0 * np.pi
    flute = 0.5 + 0.5 * np.cos(flute_phase)
    # Sharp raised round cover rib (marugawara) + concave pan (hiragawara)
    rib = np.maximum(0.0, np.cos(flute_phase)) ** 1.25
    pan = 0.22 + 0.26 * (1.0 - np.sin(flute_phase * 0.5) ** 2)
    course_f = lv * 3.0
    course_t = course_f - np.floor(course_f)
    step = np.clip(course_t / 0.12, 0.0, 1.0)
    tile_h = (0.08 + 0.32 * pan + 0.68 * rib) * (0.58 + 0.42 * step) + 0.04 * n_fine[r0:r1]
    height[r0:r1] = tile_h
    ao[r0:r1] = (0.28 + 0.72 * step) * (0.42 + 0.58 * flute)
    # Wet glossy water channels inside concave tile pans
    seepage[r0:r1] = np.clip((1.0 - rib) * 0.72 * (0.45 + 0.55 * n_streak[r0:r1]) + (1.0 - step) * 0.45, 0.0, 1.0)
    efflor[r0:r1] = np.clip((1.0 - step) * 0.32 * np.clip((n_fine[r0:r1] - 0.42) * 2.2, 0.0, 1.0), 0.0, 0.65)
    band_id[r0:r1] = 3

    # ---- BAND 4 (V: 0.8125..0.875 -> rows 1664..1792): Structural timber beams & joinery ----
    r0, r1 = 1664, 1792
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    bevel = np.clip(np.minimum(lv, 1.0 - lv) / 0.12, 0.0, 1.0)
    beam_grain = smooth_noise(bh, W, 24, 4, 606)
    # Periodic dark iron collar straps across the beam trim
    strap = (np.abs(((u * 4.0) % 1.0) - 0.5) < 0.07).astype(np.float32)
    height[r0:r1] = (0.30 + 0.50 * bevel) * (0.85 + 0.15 * beam_grain) + 0.16 * strap
    ao[r0:r1] = 0.45 + 0.55 * bevel
    metal[r0:r1] = strap * 0.72
    rust[r0:r1] = np.clip(strap * 0.55 + np.exp(-((((u * 4.0) % 1.0) - 0.5) / 0.12) ** 2) * (1.0 - lv) * 0.65, 0.0, 1.0)
    seepage[r0:r1] = np.clip((1.0 - bevel) * 0.65 + 0.25 * n_streak[r0:r1], 0.0, 1.0)
    band_id[r0:r1] = 4

    # ---- BAND 5 (V: 0.875..0.9375 -> rows 1792..1920): Koshi lattice & shutter slats ----
    r0, r1 = 1792, 1920
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # Vertical closely spaced koshi slats (32 slats per 2.0 m = 6.25 cm pitch) + 2 horizontal rails
    slat = (np.abs(((u * 32.0) % 1.0) - 0.5) < 0.28).astype(np.float32)
    rail = ((lv < 0.16) | (lv > 0.84) | (np.abs(lv - 0.5) < 0.08)).astype(np.float32)
    wood_m = np.maximum(slat, rail)
    height[r0:r1] = 0.15 + 0.70 * wood_m
    ao[r0:r1] = 0.18 + 0.82 * wood_m
    seepage[r0:r1] = np.clip((1.0 - wood_m) * 0.4 + (1.0 - lv) * 0.35, 0.0, 1.0)
    band_id[r0:r1] = 5

    # ---- BAND 6 (V: 0.9375..1.000 -> rows 1920..2048): Rusted iron plates, rivets & oil-sheen drain ----
    r0, r1 = 1920, 2048
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # Lower half = bolted iron plate; upper half = dark oil-sheen drainage gutter trough
    is_drain = (lv >= 0.5).astype(np.float32)
    # Rivet bosses along iron strap
    ru = ((u * 16.0) % 1.0) - 0.5
    rv = ((lv * 2.0) % 1.0) - 0.5
    rivet = np.clip(1.0 - np.sqrt(ru * ru + rv * rv) / 0.16, 0.0, 1.0) * (1.0 - is_drain)
    drain_trough = (1.0 - np.abs((lv - 0.75) / 0.25)) * is_drain
    height[r0:r1] = (0.55 + 0.35 * rivet) * (1.0 - is_drain) + (0.65 - 0.45 * drain_trough) * is_drain
    ao[r0:r1] = 0.55 + 0.45 * (1.0 - drain_trough * 0.5)
    metal[r0:r1] = (1.0 - is_drain) * (0.78 - 0.45 * n_fine[r0:r1]) + is_drain * 0.25
    rust[r0:r1] = np.clip((1.0 - is_drain) * (0.35 + 0.65 * n_fine[r0:r1]) + is_drain * 0.25, 0.0, 1.0)
    seepage[r0:r1] = np.clip(is_drain * (0.85 + 0.15 * n_streak[r0:r1]) + (1.0 - is_drain) * 0.25, 0.0, 1.0)
    band_id[r0:r1] = 6

    return height, ao, seepage, efflor, rust, metal, band_id, n_fine, n_streak


def bake_variant(name: str, cfg: dict, scans: dict, shared: tuple) -> None:
    height, ao, seepage, efflor, rust, metal, band_id, n_fine, n_streak = shared
    H = W = SIZE
    diff = np.zeros((H, W, 3), dtype=np.float32)
    rough = np.full((H, W), 0.78, dtype=np.float32)
    met = metal.copy()
    scan_nor = np.full((H, W, 3), 0.5, dtype=np.float32)
    scan_nor[:, :, 2] = 1.0
    scan_ao = np.ones((H, W), dtype=np.float32)

    rock_d, rock_arm, rock_n = scans["rock"]
    cliff_d, cliff_arm, cliff_n = scans["cliff"]
    wood_d, wood_arm, wood_n = scans["wood"]
    sea_d, sea_arm, sea_n = scans["sea"]

    # Band 0: Ishigaki stone (cool desaturated basalt/granite slate — matches Kaido!)
    m = band_id == 0
    st_tint = np.array(cfg["stone_tint"], dtype=np.float32)
    rock_mix = 0.55 * rock_d + 0.45 * cliff_d
    rock_luma = (0.2126 * rock_mix[:, :, 0] + 0.7152 * rock_mix[:, :, 1] + 0.0722 * rock_mix[:, :, 2])[:, :, None]
    rock_cool = 0.78 * rock_luma + 0.22 * rock_mix
    # Subtle per-block tone variation baked into the stone face
    block_tone = (0.76 + 0.48 * smooth_noise(H, W, 12, 8, 909))[:, :, None]
    base_st = rock_cool * st_tint * block_tone
    diff[m] = base_st[m]
    rough[m] = np.clip((0.55 * rock_arm[:, :, 1] + 0.45 * cliff_arm[:, :, 1]) * cfg["stone_rough"], 0.48, 0.94)[m]
    scan_ao[m] = rock_arm[:, :, 0][m]
    scan_nor[m] = (0.6 * rock_n + 0.4 * cliff_n)[m]

    # Band 1: Damp cracked shikkui plaster
    m = band_id == 1
    pl_tint = np.array(cfg["plaster_tint"], dtype=np.float32)
    pl_base = (0.52 + 0.48 * rock_luma) * pl_tint
    diff[m] = pl_base[m]
    rough[m] = np.clip(0.76 + 0.18 * (rock_arm[:, :, 1] - 0.5), 0.58, 0.95)[m]
    scan_ao[m] = (0.75 + 0.25 * rock_arm[:, :, 0])[m]
    scan_nor[m] = (0.35 * rock_n + 0.65 * np.array([0.5, 0.5, 1.0], dtype=np.float32))[m]

    # Band 2: Siding planks — rotate rough_wood 90 deg so grain runs HORIZONTALLY along clapboards!
    m = band_id == 2
    wood_d_h = np.transpose(wood_d, (1, 0, 2))
    wood_arm_h = np.transpose(wood_arm, (1, 0, 2))
    wood_n_h = np.transpose(wood_n, (1, 0, 2))[:, :, [1, 0, 2]]
    wd_tint = np.array(cfg["wood_tint"], dtype=np.float32)
    # Desaturate rough_wood completely so zero warm cabin honey survives!
    wood_luma = (0.2126 * wood_d_h[:, :, 0] + 0.7152 * wood_d_h[:, :, 1] + 0.0722 * wood_d_h[:, :, 2])[:, :, None]
    wood_cold = 0.92 * wood_luma + 0.08 * wood_d_h
    if cfg.get("patchwork"):
        # Repaired variant: mismatched salvaged plank patches + lighter weathered boards
        patch = (smooth_noise(H, W, 16, 6, 777) > 0.54)[:, :, None].astype(np.float32)
        wd_col = wood_cold * (wd_tint * (1.0 - patch) + np.array([0.36, 0.37, 0.35], dtype=np.float32) * patch)
    else:
        wd_col = wood_cold * wd_tint
    diff[m] = wd_col[m]
    rough[m] = np.clip(wood_arm_h[:, :, 1] * cfg["wood_rough"], 0.44, 0.94)[m]
    scan_ao[m] = wood_arm_h[:, :, 0][m]
    scan_nor[m] = wood_n_h[m]

    # Band 3: Weathered Kawara clay roof tiles (clear rib contrast + damp valley sheen)
    m = band_id == 3
    tl_tint = np.array(cfg["tile_tint"], dtype=np.float32)
    sea_luma = (0.2126 * sea_d[:, :, 0] + 0.7152 * sea_d[:, :, 1] + 0.0722 * sea_d[:, :, 2])[:, :, None]
    rib_lift = (0.72 + 0.56 * height)[:, :, None]
    diff[m] = ((0.65 * sea_luma + 0.35 * sea_d) * tl_tint * rib_lift)[m]
    rough[m] = np.clip(0.54 + 0.24 * (sea_arm[:, :, 1] - 0.5), 0.32, 0.84)[m]
    scan_ao[m] = sea_arm[:, :, 0][m]
    scan_nor[m] = (0.45 * sea_n + 0.55 * np.array([0.5, 0.5, 1.0], dtype=np.float32))[m]

    # Band 4: Structural timber beams & iron collars (horizontal grain)
    m = band_id == 4
    bm_tint = np.array(cfg["beam_tint"], dtype=np.float32)
    diff[m] = (wood_cold * bm_tint)[m]
    rough[m] = np.clip(wood_arm_h[:, :, 1] * 0.88, 0.45, 0.90)[m]
    scan_ao[m] = wood_arm_h[:, :, 0][m]
    scan_nor[m] = wood_n_h[m]

    # Band 5: Koshi lattice & dark shutter recess
    m = band_id == 5
    diff[m] = (wood_cold * np.array(cfg["koshi_tint"], dtype=np.float32))[m]
    rough[m] = 0.74
    scan_ao[m] = wood_arm[:, :, 0][m]
    scan_nor[m] = wood_n[m]

    # Band 6: Rusted iron hardware & dark oil-sheen drainage trough
    m = band_id == 6
    iron_base = np.array([0.11, 0.11, 0.12], dtype=np.float32)
    diff[m] = (iron_base * (0.7 + 0.6 * sea_luma))[m]
    rough[m] = np.clip(0.42 + 0.28 * n_fine, 0.25, 0.78)[m]
    scan_ao[m] = sea_arm[:, :, 0][m]
    scan_nor[m] = sea_n[m]

    # ---- Global "Shudder" Weathering Overlays ----
    # 1. Rusted iron oxidation & dark rust-weeping streaks down timber
    rust_col = np.array([0.16, 0.055, 0.025], dtype=np.float32)
    diff = diff * (1.0 - rust[:, :, None] * 0.78) + rust_col * (rust[:, :, None] * 0.78)
    rough = rough * (1.0 - rust * 0.25) + 0.82 * (rust * 0.25)
    met = np.clip(met * (1.0 - rust * 0.65), 0.0, 0.88)

    # 2. Chalky white mineral efflorescence crusts (stonework & plaster)
    eff_k = efflor * cfg["efflor_scale"]
    eff_col = np.array([0.52, 0.54, 0.51], dtype=np.float32)
    diff = diff * (1.0 - eff_k[:, :, None] * 0.58) + eff_col * (eff_k[:, :, None] * 0.58)
    rough = np.maximum(rough, eff_k * 0.90)

    # 3. Wet seepage weeping from stone joints & drainage channels (roughness 0.15-0.30!)
    seep_k = np.clip(seepage * cfg["seep_scale"], 0.0, 1.0)
    # Wet darkening (porous stone/timber darkens dramatically when waterlogged)
    diff = diff * (1.0 - 0.52 * seep_k[:, :, None])
    # Oil-sheen tint in Band 6 drain channel
    drain_oil = ((band_id == 6) & (seepage > 0.6)).astype(np.float32)
    oil_tint = np.array([0.04, 0.065, 0.068], dtype=np.float32)
    diff = diff * (1.0 - drain_oil[:, :, None] * 0.55) + oil_tint * (drain_oil[:, :, None] * 0.55)
    # Drive wet seepage roughness strictly into 0.15-0.30 range!
    wet_rough = 0.16 + 0.13 * n_fine
    rough = rough * (1.0 - seep_k) + wet_rough * seep_k

    # Clamp linear albedo strictly within M7 Material Validator safe range [0.032, 0.78]
    diff = np.clip(diff, 0.032, 0.78)
    rough = np.clip(rough, 0.15, 0.96)
    final_ao = np.clip(ao * (0.45 + 0.55 * scan_ao), 0.15, 1.0)

    # Combine procedural heightfield normal with real CC0 scan micro-normal
    n_proc = height_to_normal(height, strength=cfg["normal_strength"])
    final_nor = blend_normals(scan_nor, n_proc, w2=0.82)
    arm = np.stack([final_ao, rough, met], axis=-1)

    save_jpg(MAPS / f"{name}_diff_2k.jpg", diff, srgb=True, quality=91)
    save_jpg(MAPS / f"{name}_nor_gl_2k.jpg", final_nor, srgb=False, quality=92)
    save_jpg(MAPS / f"{name}_arm_2k.jpg", arm, srgb=False, quality=90)
    print(f"Baked {name}: diff mean={diff.mean():.3f} rough min/mean={rough.min():.2f}/{rough.mean():.2f}")


def main() -> None:
    scans = {
        "rock": (
            load_img(WORLD / "kaido/maps/rock_surface_diff_1k.jpg", srgb=True),
            load_img(WORLD / "kaido/maps/rock_surface_arm_1k.jpg", srgb=False),
            load_img(WORLD / "kaido/maps/rock_surface_nor_gl_1k.jpg", srgb=False),
        ),
        "cliff": (
            load_img(WORLD / "iso/maps/rock_face_04_diff_1k.jpg", srgb=True),
            load_img(WORLD / "iso/maps/rock_face_04_arm_1k.jpg", srgb=False),
            load_img(WORLD / "iso/maps/rock_face_04_nor_gl_1k.jpg", srgb=False),
        ),
        "wood": (
            load_img(WORLD / "kaido/maps/rough_wood_diff_1k.jpg", srgb=True),
            load_img(WORLD / "kaido/maps/rough_wood_arm_1k.jpg", srgb=False),
            load_img(WORLD / "kaido/maps/rough_wood_nor_gl_1k.jpg", srgb=False),
        ),
        "sea": (
            load_img(WORLD / "iso/maps/seaside_rock_diff_1k.jpg", srgb=True),
            load_img(WORLD / "iso/maps/seaside_rock_arm_1k.jpg", srgb=False),
            load_img(WORLD / "iso/maps/seaside_rock_nor_gl_1k.jpg", srgb=False),
        ),
    }
    shared = build_shared_relief()

    variants = {
        "trim_charred": {
            "stone_tint": (0.48, 0.53, 0.57),
            "stone_rough": 0.92,
            "plaster_tint": (0.34, 0.36, 0.35),
            "wood_tint": (0.14, 0.145, 0.155),    # Blackened yakisugi char
            "wood_rough": 0.72,
            "tile_tint": (0.24, 0.28, 0.34),      # Dark wet slate-blue kawara
            "beam_tint": (0.13, 0.135, 0.145),
            "koshi_tint": (0.15, 0.15, 0.16),
            "efflor_scale": 0.78,
            "seep_scale": 0.95,
            "normal_strength": 6.8,
        },
        "trim_bleached": {
            "stone_tint": (0.62, 0.66, 0.68),
            "stone_rough": 0.98,
            "plaster_tint": (0.48, 0.50, 0.49),
            "wood_tint": (0.58, 0.61, 0.63),      # Salt-bleached driftwood grey
            "wood_rough": 0.96,
            "tile_tint": (0.34, 0.38, 0.42),
            "beam_tint": (0.44, 0.46, 0.48),
            "koshi_tint": (0.32, 0.34, 0.35),
            "efflor_scale": 1.00,                 # Heavy coastal salt crust
            "seep_scale": 0.80,
            "normal_strength": 6.4,
        },
        "trim_plaster": {
            "stone_tint": (0.52, 0.57, 0.56),
            "stone_rough": 0.94,
            "plaster_tint": (0.62, 0.64, 0.60),   # Cold damp mineral shikkui plaster
            "wood_tint": (0.22, 0.23, 0.24),      # Dark waterlogged cedar framing
            "wood_rough": 0.86,
            "tile_tint": (0.25, 0.29, 0.33),
            "beam_tint": (0.18, 0.19, 0.20),
            "koshi_tint": (0.18, 0.19, 0.19),
            "efflor_scale": 0.88,
            "seep_scale": 0.90,
            "normal_strength": 6.2,
        },
        "trim_repaired": {
            "stone_tint": (0.50, 0.53, 0.52),
            "stone_rough": 0.92,
            "plaster_tint": (0.42, 0.44, 0.41),
            "wood_tint": (0.28, 0.29, 0.30),      # Salvaged weathered timber + light patches
            "wood_rough": 0.90,
            "tile_tint": (0.26, 0.29, 0.31),
            "beam_tint": (0.20, 0.205, 0.21),
            "koshi_tint": (0.20, 0.21, 0.21),
            "efflor_scale": 0.72,
            "seep_scale": 0.96,
            "normal_strength": 7.0,
            "patchwork": True,
        },
    }

    for name, cfg in variants.items():
        bake_variant(name, cfg, scans, shared)

    # Write SHA256SUMS inventory matching kaido/maps/SHA256SUMS convention
    lines = []
    for p in sorted(MAPS.glob("*.jpg")):
        digest = sha256(p.read_bytes()).hexdigest()
        lines.append(f"{digest}  maps/{p.name}")
    (MAPS / "SHA256SUMS").write_text("\n".join(lines) + "\n")
    print(f"Wrote {len(lines)} map checksums to {MAPS / 'SHA256SUMS'}")


if __name__ == "__main__":
    main()
