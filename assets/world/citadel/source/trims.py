"""Bake 4 shared 2048x2048 PBR Trim Sheet Masters for Meiro Citadel ("Grand Living Citadel").

Run via Blender's bundled Python (numpy 2.3+ + image I/O, zero network needed):
    /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
        -P assets/world/citadel/source/trims.py

Variants:
- citadel_white   : Pristine mineral-white shikkui plaster, oxblood penma frieze, dark slate kawara, coastal wet stone base
- citadel_crimson : Upper Red Palace deep oxblood/crimson plaster, brushed antique gold/bronze pavilion roofs & medallions
- citadel_cliff   : Coastal sea-cliff basalt, moss-lipped alpine rock, snow-dusted ledges & granite harbor quay ashlar
- citadel_damaged : Sole ruined zone (Zone 05 ENE Breach) — fractured soot-stained plaster, exposed rubble & rusted iron

All 4 share the exact 2048x2048 horizontal-band UV layout (10.24 px/cm = 2.0 m tile):
  Band 0 (V_bl 0.0000..0.2500): Megalithic battered stone & coastal wet joints
  Band 1 (V_bl 0.2500..0.5000): Lime plaster (pristine mineral white / royal crimson / cliff rock / fractured ruin)
  Band 2 (V_bl 0.5000..0.6875): Rhythmic Potala vertical dark slit windows with trapezoidal timber frames
  Band 3 (V_bl 0.6875..0.8125): Deep oxblood penma cornice frieze with bronze/gold medallion studs
  Band 4 (V_bl 0.8125..0.9375): Ribbed kawara clay / antique brushed-gold crown roof tiles
  Band 5 (V_bl 0.9375..1.0000): Heavy structural timber beams, carved rails & patinated bronze trim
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
    if w == size // 2 and h == size // 2:
        arr = np.tile(arr, (2, 2, 1))
    elif w != size or h != size:
        ys = (np.arange(size) * h // size) % h
        xs = (np.arange(size) * w // size) % w
        arr = arr[np.ix_(ys, xs)]
    if srgb:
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


def smooth_noise(h: int, w: int, fy: int, fx: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    grid = rng.random((fy, fx), dtype=np.float32)
    y = np.linspace(0, fy, h, endpoint=False, dtype=np.float32)
    x = np.linspace(0, fx, w, endpoint=False, dtype=np.float32)
    yi, xi = np.floor(y).astype(np.int32), np.floor(x).astype(np.int32)
    yf, xf = y - yi, x - xi
    yf = yf * yf * (3.0 - 2.0 * yf)
    xf = xf * xf * (3.0 - 2.0 * xf)
    y0, y1 = yi % fy, (yi + 1) % fy
    x0, x1 = xi % fx, (xi + 1) % fx
    top = grid[y0[:, None], x0[None, :]] * (1.0 - xf[None, :]) + grid[y0[:, None], x1[None, :]] * xf[None, :]
    bot = grid[y1[:, None], x0[None, :]] * (1.0 - xf[None, :]) + grid[y1[:, None], x1[None, :]] * xf[None, :]
    return top * (1.0 - yf[:, None]) + bot * yf[:, None]


def fbm(h: int, w: int, by: int, bx: int, seed: int, octaves: int = 4) -> np.ndarray:
    out = np.zeros((h, w), dtype=np.float32)
    amp, tot = 0.5, 0.0
    for o in range(octaves):
        out += amp * smooth_noise(h, w, by * (2 ** o), bx * (2 ** o), seed + o * 37)
        tot += amp
        amp *= 0.5
    return out / tot


def height_to_normal(height: np.ndarray, strength: float = 5.5) -> np.ndarray:
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * strength
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * strength
    nx, ny, nz = -dx, -dy, np.ones_like(height)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    return np.stack([nx * inv, ny * inv, nz * inv], axis=-1)


def blend_normals(n1_rgb: np.ndarray, n2_vec: np.ndarray, w2: float = 0.80) -> np.ndarray:
    v1 = n1_rgb * 2.0 - 1.0
    nx = v1[:, :, 0] + n2_vec[:, :, 0] * w2
    ny = v1[:, :, 1] + n2_vec[:, :, 1] * w2
    nz = np.maximum(0.15, v1[:, :, 2] * n2_vec[:, :, 2])
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    return np.clip(np.stack([nx * inv, ny * inv, nz * inv], axis=-1) * 0.5 + 0.5, 0.0, 1.0)


def build_shared_relief():
    H = W = SIZE
    u = np.linspace(0.0, 1.0, W, endpoint=False, dtype=np.float32)[None, :]
    height = np.full((H, W), 0.5, dtype=np.float32)
    ao = np.ones((H, W), dtype=np.float32)
    seep = np.zeros((H, W), dtype=np.float32)
    gold_m = np.zeros((H, W), dtype=np.float32)
    win_void = np.zeros((H, W), dtype=np.float32)
    win_frame = np.zeros((H, W), dtype=np.float32)
    band_id = np.zeros((H, W), dtype=np.int32)

    n_fine = fbm(H, W, 16, 16, 111, 4)
    n_streak = fbm(H, W, 4, 48, 222, 4)
    n_crack = np.abs(fbm(H, W, 12, 12, 333, 4) - 0.5)

    # ---- BAND 0 (0..512): Megalithic battered ashlar/ishigaki foundation stone ----
    r0, r1 = 0, 512
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    row_f = lv * 3.0
    row_i = np.floor(row_f).astype(np.int32)
    row_t = np.clip((row_f - row_i) + 0.04 * (n_fine[r0:r1] - 0.5), 0.0, 1.0)
    col_f = (u * 4.0 + (row_i % 2) * 0.5) % 4.0
    col_t = np.clip((col_f - np.floor(col_f)) + 0.04 * (n_fine[r0:r1] - 0.5), 0.0, 1.0)
    jh = np.clip(np.minimum(row_t, 1.0 - row_t) / 0.075, 0.0, 1.0)
    jv = np.clip(np.minimum(col_t, 1.0 - col_t) / 0.065, 0.0, 1.0)
    pillow = np.minimum(jh, jv) ** 0.55
    height[r0:r1] = 0.14 + 0.76 * pillow * (0.80 + 0.20 * n_fine[r0:r1])
    ao[r0:r1] = 0.28 + 0.72 * (pillow ** 0.65)
    seep[r0:r1] = np.clip(((1.0 - jv) ** 2.0) * 0.75 + ((1.0 - lv) ** 1.8) * 0.50 * n_streak[r0:r1], 0.0, 1.0)
    band_id[r0:r1] = 0

    # ---- BAND 1 (512..1024): Luminous shikkui mineral plaster ----
    r0, r1 = 512, 1024
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    trowel = 0.62 + 0.10 * n_fine[r0:r1] + 0.04 * smooth_noise(bh, W, 8, 24, 444)
    height[r0:r1] = trowel
    ao[r0:r1] = 0.88 + 0.12 * n_fine[r0:r1]
    # Subtle vertical rain-wash streaks under upper cornice & rising damp at base
    seep[r0:r1] = np.clip((lv ** 3.2) * n_streak[r0:r1] * 0.65 + ((1.0 - lv) ** 3.2) * 0.45, 0.0, 0.85)
    band_id[r0:r1] = 1

    # ---- BAND 2 (1024..1408): Rhythmic Potala vertical dark slit windows (6 bays per 2.0 m tile!) ----
    r0, r1 = 1024, 1408
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # 6 narrow vertical recessed windows across U with dark trapezoidal hood frames
    cell_u = (u * 6.0) % 1.0
    # Slight trapezoid taper: wider at top hood (lv=0.82), narrower at bottom sill (lv=0.18)
    taper = 0.025 * (lv - 0.5)
    in_glass = (np.abs(cell_u - 0.5) < (0.19 + taper)) & (lv > 0.22) & (lv < 0.78)
    in_frame = (np.abs(cell_u - 0.5) < (0.29 + taper * 1.4)) & (lv > 0.14) & (lv < 0.86) & (~in_glass)
    in_hood = (np.abs(cell_u - 0.5) < 0.34) & (lv >= 0.78) & (lv < 0.90)
    frame_m = (in_frame | in_hood).astype(np.float32)
    void_m = in_glass.astype(np.float32)
    # Cross mullions inside window recess
    mullion = ((np.abs(cell_u - 0.5) < 0.022) | (np.abs(lv - 0.50) < 0.032)).astype(np.float32) * void_m
    void_m = np.clip(void_m - mullion, 0.0, 1.0)
    frame_m = np.clip(frame_m + mullion, 0.0, 1.0)

    height[r0:r1] = 0.62 * (1.0 - void_m) + 0.12 * void_m + 0.22 * frame_m
    ao[r0:r1] = 0.92 * (1.0 - void_m) + 0.14 * void_m
    win_void[r0:r1] = void_m
    win_frame[r0:r1] = frame_m
    seep[r0:r1] = np.clip(((1.0 - lv) ** 2.4) * 0.40 * (np.abs(cell_u - 0.5) < 0.28), 0.0, 0.75)
    band_id[r0:r1] = 2

    # ---- BAND 3 (1408..1664): Oxblood penma cornice frieze + gold/bronze circular medallions ----
    r0, r1 = 1408, 1664
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    # Horizontal stacked brushwood penma striation + stepped cornice top/bottom moldings
    brush = smooth_noise(bh, W, 96, 12, 555)
    molding = ((lv < 0.14) | (lv > 0.86)).astype(np.float32)
    # 8 true circular gold/bronze ceremonial roundels across U (256 px band height vs 2048 px width -> 8:1)
    du = ((u * 8.0) % 1.0) - 0.5
    dv = lv - 0.5
    dist_r = np.sqrt(du ** 2 + dv ** 2)
    medallion = (dist_r < 0.24).astype(np.float32)
    ring = ((dist_r >= 0.18) & (dist_r < 0.24)).astype(np.float32)
    height[r0:r1] = 0.45 + 0.12 * brush + 0.25 * molding + 0.28 * medallion + 0.10 * ring
    ao[r0:r1] = 0.55 + 0.45 * np.clip(np.minimum(lv, 1.0 - lv) / 0.14, 0.0, 1.0)
    gold_m[r0:r1] = np.clip(medallion + 0.55 * (lv > 0.88).astype(np.float32) + 0.45 * (lv < 0.10).astype(np.float32), 0.0, 1.0)
    band_id[r0:r1] = 3

    # ---- BAND 4 (1664..1920): Ribbed kawara / gilded bronze crown roof tiles ----
    r0, r1 = 1664, 1920
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    phase = u * 12.0 * 2.0 * np.pi
    rib = np.maximum(0.0, np.cos(phase)) ** 1.2
    pan = 0.20 + 0.25 * (1.0 - np.sin(phase * 0.5) ** 2)
    cf = lv * 2.0
    ct = cf - np.floor(cf)
    step = np.clip(ct / 0.12, 0.0, 1.0)
    height[r0:r1] = (0.10 + 0.30 * pan + 0.65 * rib) * (0.60 + 0.40 * step)
    ao[r0:r1] = (0.34 + 0.66 * step) * (0.48 + 0.52 * (0.5 + 0.5 * np.cos(phase)))
    seep[r0:r1] = np.clip((1.0 - rib) * 0.48 + (1.0 - step) * 0.35, 0.0, 1.0)
    band_id[r0:r1] = 4

    # ---- BAND 5 (1920..2048): Heavy timber beams, carved rails & patinated bronze ----
    r0, r1 = 1920, 2048
    bh = r1 - r0
    lv = np.linspace(0.0, 1.0, bh, endpoint=False, dtype=np.float32)[:, None]
    bev = np.clip(np.minimum(lv, 1.0 - lv) / 0.14, 0.0, 1.0)
    stud = (np.abs(((u * 8.0) % 1.0) - 0.5) < 0.06).astype(np.float32)
    height[r0:r1] = 0.32 + 0.48 * bev + 0.16 * stud
    ao[r0:r1] = 0.48 + 0.52 * bev
    gold_m[r0:r1] = stud * 0.85
    band_id[r0:r1] = 5

    return height, ao, seep, gold_m, win_void, win_frame, band_id, n_fine, n_streak, n_crack


def bake_variant(name: str, cfg: dict, scans: dict, shared: tuple) -> None:
    height, ao, seep, gold_m, win_void, win_frame, band_id, n_fine, n_streak, n_crack = shared
    H = W = SIZE
    diff = np.zeros((H, W, 3), dtype=np.float32)
    rough = np.full((H, W), 0.78, dtype=np.float32)
    met = np.zeros((H, W), dtype=np.float32)
    scan_nor = np.full((H, W, 3), 0.5, dtype=np.float32)
    scan_nor[:, :, 2] = 1.0
    scan_ao = np.ones((H, W), dtype=np.float32)

    rock_d, rock_arm, rock_n = scans["rock"]
    cliff_d, cliff_arm, cliff_n = scans["cliff"]
    wood_d, wood_arm, wood_n = scans["wood"]
    sea_d, sea_arm, sea_n = scans["sea"]

    rock_mix = 0.55 * rock_d + 0.45 * cliff_d
    rock_luma = (0.2126 * rock_mix[:, :, 0] + 0.7152 * rock_mix[:, :, 1] + 0.0722 * rock_mix[:, :, 2])[:, :, None]
    rock_cool = 0.80 * rock_luma + 0.20 * rock_mix

    wood_d_h = np.transpose(wood_d, (1, 0, 2))
    wood_arm_h = np.transpose(wood_arm, (1, 0, 2))
    wood_n_h = np.transpose(wood_n, (1, 0, 2))[:, :, [1, 0, 2]]
    wood_luma = (0.2126 * wood_d_h[:, :, 0] + 0.7152 * wood_d_h[:, :, 1] + 0.0722 * wood_d_h[:, :, 2])[:, :, None]

    sea_luma = (0.2126 * sea_d[:, :, 0] + 0.7152 * sea_d[:, :, 1] + 0.0722 * sea_d[:, :, 2])[:, :, None]

    # Band 0: Megalithic stone
    m = band_id == 0
    block_var = (0.80 + 0.40 * smooth_noise(H, W, 12, 8, 919))[:, :, None]
    diff[m] = (rock_cool * np.array(cfg["stone_tint"], dtype=np.float32) * block_var)[m]
    rough[m] = np.clip((0.55 * rock_arm[:, :, 1] + 0.45 * cliff_arm[:, :, 1]) * 0.94, 0.48, 0.94)[m]
    scan_ao[m] = rock_arm[:, :, 0][m]
    scan_nor[m] = (0.6 * rock_n + 0.4 * cliff_n)[m]

    # Band 1: Plaster (pristine mineral white OR royal crimson OR fractured damaged stone/plaster)
    m = band_id == 1
    pl_base = (0.76 + 0.24 * rock_luma) * np.array(cfg["plaster_tint"], dtype=np.float32)
    if cfg.get("damaged"):
        # Expose dark fractured basalt rubble pockets & soot streaks on Zone 05 only!
        exposed = (n_fine > 0.56)[:, :, None].astype(np.float32)
        crack_m = np.clip(1.0 - n_crack / 0.032, 0.0, 1.0)[:, :, None]
        soot = np.clip((n_streak - 0.42) * 1.8, 0.0, 0.72)[:, :, None]
        pl_base = pl_base * (1.0 - exposed) + (rock_cool * np.array([0.36, 0.38, 0.40], dtype=np.float32)) * exposed
        pl_base *= (1.0 - 0.55 * crack_m) * (1.0 - 0.45 * soot)
    diff[m] = pl_base[m]
    rough[m] = np.clip(0.76 + 0.16 * (rock_arm[:, :, 1] - 0.5), 0.62, 0.95)[m]
    scan_ao[m] = (0.80 + 0.20 * rock_arm[:, :, 0])[m]
    scan_nor[m] = (0.28 * rock_n + 0.72 * np.array([0.5, 0.5, 1.0], dtype=np.float32))[m]

    # Band 2: Potala slit window wall (matches Band 1 plaster + dark frame + deep recessed void)
    m = band_id == 2
    w_wall = (0.76 + 0.24 * rock_luma) * np.array(cfg["plaster_tint"], dtype=np.float32)
    w_frame = np.array(cfg["frame_tint"], dtype=np.float32) * (0.7 + 0.3 * wood_luma)
    w_void = np.array([0.035, 0.042, 0.052], dtype=np.float32)
    wv = win_void[:, :, None]
    wf = win_frame[:, :, None]
    diff[m] = (w_wall * (1.0 - np.clip(wv + wf, 0.0, 1.0)) + w_frame * wf + w_void * wv)[m]
    rough[m] = (0.80 * (1.0 - wv[:, :, 0]) + 0.22 * wv[:, :, 0])[m]
    scan_ao[m] = (0.82 + 0.18 * rock_arm[:, :, 0])[m]
    scan_nor[m] = (0.25 * rock_n + 0.75 * np.array([0.5, 0.5, 1.0], dtype=np.float32))[m]

    # Band 3: Deep oxblood penma frieze + brushed gold/bronze medallions
    m = band_id == 3
    penma = np.array(cfg["frieze_tint"], dtype=np.float32) * (0.65 + 0.55 * n_fine[:, :, None])
    gold_c = np.array(cfg["metal_tint"], dtype=np.float32)
    gm = gold_m[:, :, None]
    diff[m] = (penma * (1.0 - gm) + gold_c * gm)[m]
    rough[m] = (0.82 * (1.0 - gold_m) + cfg["metal_rough"] * gold_m)[m]
    met[m] = (0.84 * gold_m)[m]
    scan_ao[m] = wood_arm_h[:, :, 0][m]
    scan_nor[m] = wood_n_h[m]

    # Band 4: Roof tiles (dark wet slate kawara OR antique brushed gold/bronze crown roof!)
    m = band_id == 4
    rib_lift = (0.72 + 0.55 * height)[:, :, None]
    diff[m] = ((0.65 * sea_luma + 0.35 * sea_d) * np.array(cfg["roof_tint"], dtype=np.float32) * rib_lift)[m]
    rough[m] = np.clip(cfg["roof_rough"] + 0.18 * (sea_arm[:, :, 1] - 0.5), 0.24, 0.82)[m]
    met[m] = cfg["roof_metal"]
    scan_ao[m] = sea_arm[:, :, 0][m]
    scan_nor[m] = (0.45 * sea_n + 0.55 * np.array([0.5, 0.5, 1.0], dtype=np.float32))[m]

    # Band 5: Heavy structural cedar/bronze beams & carved rails
    m = band_id == 5
    bm = (0.85 * wood_luma + 0.15 * wood_d_h) * np.array(cfg["beam_tint"], dtype=np.float32)
    gm = gold_m[:, :, None]
    diff[m] = (bm * (1.0 - gm) + np.array(cfg["metal_tint"], dtype=np.float32) * gm)[m]
    rough[m] = (0.72 * (1.0 - gold_m) + cfg["metal_rough"] * gold_m)[m]
    met[m] = (0.80 * gold_m)[m]
    scan_ao[m] = wood_arm_h[:, :, 0][m]
    scan_nor[m] = wood_n_h[m]

    # Coastal wet joint seepage (roughness 0.18-0.30 in stone & roof valleys!)
    seep_k = np.clip(seep * cfg["seep_scale"], 0.0, 1.0)
    diff = diff * (1.0 - 0.38 * seep_k[:, :, None])
    wet_r = 0.18 + 0.12 * n_fine
    rough = rough * (1.0 - seep_k) + wet_r * seep_k

    # Clamp linear albedo strictly inside M7 Material Validator range [0.032, 0.80]
    diff = np.clip(diff, 0.032, 0.80)
    rough = np.clip(rough, 0.16, 0.96)
    final_ao = np.clip(ao * (0.50 + 0.50 * scan_ao), 0.18, 1.0)
    n_proc = height_to_normal(height, strength=cfg["normal_strength"])
    final_nor = blend_normals(scan_nor, n_proc, w2=0.82)
    arm = np.stack([final_ao, rough, met], axis=-1)

    save_jpg(MAPS / f"{name}_diff_2k.jpg", diff, srgb=True, quality=91)
    save_jpg(MAPS / f"{name}_nor_gl_2k.jpg", final_nor, srgb=False, quality=92)
    save_jpg(MAPS / f"{name}_arm_2k.jpg", arm, srgb=False, quality=90)
    print(f"Baked {name:16s}: diff mean={diff.mean():.3f} rough min/mean={rough.min():.2f}/{rough.mean():.2f}")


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
        "citadel_white": {
            "stone_tint": (0.50, 0.54, 0.56),      # Damp coastal basalt-granite (matches Kaido/Machi!)
            "plaster_tint": (0.76, 0.75, 0.71),    # Crisp mineral white shikkui plaster
            "frame_tint": (0.12, 0.11, 0.11),      # Charcoal-umber recessed Potala window surrounds
            "frieze_tint": (0.28, 0.055, 0.050),   # Deep oxblood/crimson penma cornice band
            "metal_tint": (0.64, 0.48, 0.20),      # Muted brushed antique gold medallions
            "metal_rough": 0.34,
            "roof_tint": (0.26, 0.30, 0.35),       # Dark slate-blue kawara clay roof tiles
            "roof_rough": 0.54,
            "roof_metal": 0.0,
            "beam_tint": (0.22, 0.18, 0.16),       # Dark aged architectural cedar
            "seep_scale": 0.78,
            "normal_strength": 6.2,
        },
        "citadel_crimson": {
            "stone_tint": (0.48, 0.50, 0.52),
            "plaster_tint": (0.34, 0.072, 0.064),  # Monumental Red Palace oxblood crimson plaster
            "frame_tint": (0.10, 0.09, 0.09),
            "frieze_tint": (0.18, 0.040, 0.038),   # Darker umber-oxblood upper frieze
            "metal_tint": (0.74, 0.56, 0.22),      # Warm antique brushed bronze-gold
            "metal_rough": 0.30,
            "roof_tint": (0.72, 0.54, 0.22),       # Gilded bronze-gold summit pavilion roof!
            "roof_rough": 0.34,
            "roof_metal": 0.82,
            "beam_tint": (0.26, 0.09, 0.08),
            "seep_scale": 0.58,
            "normal_strength": 6.0,
        },
        "citadel_cliff": {
            "stone_tint": (0.44, 0.47, 0.49),      # Sea-cliff dark basalt & granite harbor quay
            "plaster_tint": (0.52, 0.54, 0.54),    # Dressed granite masonry faces
            "frame_tint": (0.14, 0.15, 0.16),
            "frieze_tint": (0.30, 0.32, 0.31),     # Weathered mossy granite coping
            "metal_tint": (0.36, 0.34, 0.28),      # Patinated dark harbor bronze
            "metal_rough": 0.42,
            "roof_tint": (0.22, 0.25, 0.29),
            "roof_rough": 0.48,
            "roof_metal": 0.10,
            "beam_tint": (0.20, 0.21, 0.22),       # Salt-weathered dark wharf timber
            "seep_scale": 0.92,
            "normal_strength": 6.8,
        },
        "citadel_damaged": {
            "stone_tint": (0.38, 0.40, 0.41),      # Soot-darkened fractured basalt core (Zone 05 only!)
            "plaster_tint": (0.56, 0.55, 0.51),    # Weathered stained broken plaster
            "frame_tint": (0.10, 0.10, 0.11),
            "frieze_tint": (0.19, 0.060, 0.052),   # Faded/charred oxblood penma
            "metal_tint": (0.24, 0.14, 0.10),      # Rusted oxidized iron & bronze
            "metal_rough": 0.62,
            "roof_tint": (0.20, 0.22, 0.24),
            "roof_rough": 0.68,
            "roof_metal": 0.05,
            "beam_tint": (0.15, 0.14, 0.14),       # Splintered charred roof beams
            "seep_scale": 0.96,
            "normal_strength": 7.2,
            "damaged": True,
        },
    }

    for name, cfg in variants.items():
        bake_variant(name, cfg, scans, shared)

    lines = [f"{sha256(p.read_bytes()).hexdigest()}  maps/{p.name}" for p in sorted(MAPS.glob("*.jpg"))]
    (MAPS / "SHA256SUMS").write_text("\n".join(lines) + "\n")
    print(f"Wrote {len(lines)} checksums -> {MAPS / 'SHA256SUMS'}")


if __name__ == "__main__":
    main()
