"""Compose editorial contact-sheet preview plates matching Kaido and Mori presentation style.

Run via offline uv with Pillow:
    uv run --offline --with pillow==13.0.0 python assets/world/machi/source/plates.py
"""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageOps

KIT = Path(__file__).resolve().parents[1]
BUILD = KIT.parents[2] / "build/machi"
PREV = KIT / "previews"
PREV.mkdir(parents=True, exist_ok=True)

BG = (242, 241, 235)
INK = (34, 38, 40)
MUTED = (96, 104, 106)
RULE = (206, 204, 196)


def font(size: int, serif: bool = False):
    candidates = (
        ["/System/Library/Fonts/Supplemental/Georgia.ttf", "/System/Library/Fonts/Times.ttc"]
        if serif
        else ["/System/Library/Fonts/HelveticaNeue.ttc", "/System/Library/Fonts/Helvetica.ttc"]
    )
    for p in candidates:
        if Path(p).exists():
            try:
                return ImageFont.truetype(p, size)
            except Exception:
                pass
    return ImageFont.load_default()


def header(draw: ImageDraw.ImageDraw, width: int, subtitle: str, code: str):
    draw.text((48, 28), "Machi", fill=INK, font=font(44, serif=True))
    draw.text((206, 44), f"MEIRO  /  {subtitle}", fill=MUTED, font=font(18))
    right = f"VERTICAL CITY  /  ASSET STUDIES  {code}"
    rw = draw.textlength(right, font=font(16))
    draw.text((width - 48 - rw, 46), right, fill=MUTED, font=font(16))
    draw.line((48, 86, width - 48, 86), fill=RULE, width=2)


def make_grid_plate(out_name: str, subtitle: str, code: str, items, cols: int, cell_w: int, cell_h: int):
    rows = (len(items) + cols - 1) // cols
    gap = 28
    cap_h = 46
    w = 48 * 2 + cols * cell_w + (cols - 1) * gap
    h = 108 + rows * (cell_h + cap_h) + (rows - 1) * gap + 36
    canvas = Image.new("RGB", (w, h), BG)
    draw = ImageDraw.Draw(canvas)
    header(draw, w, subtitle, code)
    f_num = font(18)
    f_title = font(21, serif=True)
    f_sub = font(16)

    for idx, (img_path, num, title, meta) in enumerate(items):
        r, c = divmod(idx, cols)
        x = 48 + c * (cell_w + gap)
        y = 108 + r * (cell_h + cap_h + gap)
        im = ImageOps.fit(Image.open(img_path).convert("RGB"), (cell_w, cell_h), Image.Resampling.LANCZOS)
        canvas.paste(im, (x, y))
        cy = y + cell_h + 12
        draw.text((x, cy + 2), num, fill=MUTED, font=f_num)
        draw.text((x + 36, cy), title, fill=INK, font=f_title)
        mw = draw.textlength(meta, font=f_sub)
        draw.text((x + cell_w - mw, cy + 3), meta, fill=MUTED, font=f_sub)

    out_path = PREV / out_name
    canvas.save(out_path, quality=92)
    print(f"Saved {out_path} ({w}x{h})")


def make_acceptance_plate():
    w, h = 2160, 1480
    canvas = Image.new("RGB", (w, h), BG)
    draw = ImageDraw.Draw(canvas)
    header(draw, w, "LOOK-DEV DREAD, 35° SLOPE, SNAP, LOD & VULKAN 1.3 VERIFICATION", "04")

    f_title = font(22, serif=True)
    f_sub = font(16)

    # Top row: Dread Test Twilight (left 62%) + SAGE·Lab Vulkan 1.3 Live Capture (right 38%)
    gap = 28
    y0 = 108
    h0 = 620
    w_left = 1280
    w_right = w - 96 - gap - w_left

    im_dread = ImageOps.fit(Image.open(BUILD / "dread_test_twilight.png").convert("RGB"), (w_left, h0), Image.Resampling.LANCZOS)
    canvas.paste(im_dread, (48, y0))
    draw.text((48, y0 + h0 + 10), "01  Look-Dev Dread Test", fill=INK, font=f_title)
    draw.text((310, y0 + h0 + 13), "20° overcast/twilight · volumetric fog · cold jade / sodium / tallow practicals", fill=MUTED, font=f_sub)

    im_vk = ImageOps.fit(Image.open(BUILD / "sagelab_verify/sagelab_bundle/import_scene.png").convert("RGB"), (w_right, h0), Image.Resampling.LANCZOS)
    rx = 48 + w_left + gap
    canvas.paste(im_vk, (rx, y0))
    draw.text((rx, y0 + h0 + 10), "02  SAGE·Lab Vulkan 1.3", fill=INK, font=f_title)
    draw.text((rx + 265, y0 + h0 + 13), "0 errors · 0 warnings · 7 materials · 12 archetypes", fill=MUTED, font=f_sub)

    # Bottom row: 3 equal panels (35 deg slope, Row snap, LOD0-3 + Jolt COL_)
    y1 = y0 + h0 + 62
    h1 = 590
    cw = (w - 96 - 2 * gap) // 3
    bottom = [
        (BUILD / "slope_35deg_test.png",     "03  35° Slope Deep-Skirt Test", "Zero floating corners (-6.0 m skirts)", (168, 173, 177)),
        (BUILD / "row_snap_test.png",        "04  Row & Ishigaki Snap Test",  "Seamless 4 m / 8 m metric grid",        (168, 173, 177)),
        (BUILD / "lod_progression_test.png", "05  LOD0-LOD3 + Jolt COL_",     "7,952 / 3,328 / 200 / 64 tris + 4 COL hulls", (175, 180, 184)),
    ]
    for i, (path, title, sub, pad_rgb) in enumerate(bottom):
        x = 48 + i * (cw + gap)
        im = ImageOps.pad(Image.open(path).convert("RGB"), (cw, h1), method=Image.Resampling.LANCZOS, color=pad_rgb)
        canvas.paste(im, (x, y1))
        draw.text((x, y1 + h1 + 10), title, fill=INK, font=f_title)
        draw.text((x, y1 + h1 + 38), sub, fill=MUTED, font=f_sub)

    out_path = PREV / "acceptance.jpg"
    canvas.save(out_path, quality=92)
    print(f"Saved {out_path} ({w}x{h})")


def main():
    make_grid_plate(
        "civic_commercial.jpg",
        "LANDMARK, CIVIC INFRASTRUCTURE & COMMERCIAL",
        "01",
        [
            (BUILD / "civic_archive_keep.png",    "01", "Civic Archive Keep",    "12×12×22.4 m · −6 m skirt"),
            (BUILD / "water_tower_cistern.png",   "02", "Water Tower / Cistern", "8×8×12.8 m · −5 m skirt"),
            (BUILD / "covered_market_hall.png",   "03", "Covered Market Hall",   "12×8×6.4 m · open truss"),
            (BUILD / "cliffside_hoist_depot.png", "04", "Cliffside Hoist Depot", "10×8×12.8 m · −6 m skirt"),
            (BUILD / "machiya_shopfront.png",     "05", "Machiya Shopfront",     "4×8×6.4 m · flush snap"),
            (BUILD / "warehouse_granary.png",     "06", "Warehouse / Granary",   "8×6×9.6 m · −4 m skirt"),
        ],
        cols=3, cell_w=640, cell_h=640,
    )

    make_grid_plate(
        "residential.jpg",
        "FLAT-LOT & SLOPE-ADAPTED RESIDENTIAL",
        "02",
        [
            (BUILD / "narrow_row_house.png",     "07", "Narrow Row House",      "4×6×6.4 m · flush snap"),
            (BUILD / "dense_tenement_block.png", "08", "Dense Tenement Block",  "8×6×12.8 m · 4 stories"),
            (BUILD / "courtyard_house.png",      "09", "Courtyard House",       "10×10×6.4 m · inner court"),
            (BUILD / "vertical_slope_house.png", "10", "Vertical Slope House",  "6×6×9.6 m · −6 m skirt"),
            (BUILD / "stepped_duplex.png",       "11", "Stepped Duplex",        "8×8×9.6 m · kaidan alley"),
            (BUILD / "cliff_stilt_house.png",    "12", "Cliff-Clinging Stilt",  "6×6×9.6 m · −6 m stilts"),
        ],
        cols=3, cell_w=640, cell_h=640,
    )

    make_grid_plate(
        "sculta_trims.jpg",
        "SCULTA HERO WEAR PIECES & 2K TRIM SHEET MASTERS",
        "03",
        [
            (BUILD / "ishigaki_bulge.png", "S1", "Ishigaki Bulge Panel", "4×4 m · 2.5° bulge"),
            (BUILD / "onigawara.png",      "S2", "Carved Onigawara",     "Ridge end-cap"),
            (BUILD / "joyato_dread.png",   "S3", "Weathered Jōyatō",     "Cold jade screen"),
            (BUILD / "dohyo_eroded.png",   "S4", "Eroded Dōhyō Stele",   "Blank faces · 1.8° tilt"),
            (BUILD / "kaidan_worn.png",    "S5", "Worn Kaidan Flight",   "Concave foot troughs"),
            (BUILD / "bracket_beam.png",   "S6", "Cantilever Bracket",   "Warped beam + iron strap"),
            (BUILD / "vent_grate.png",     "S7", "Undercroft Grate",     "Phosphor cellar vent"),
            (BUILD / "hoist_crane.png",    "S8", "Cliffside Hoist jib",  "2.8 m boom + sheave"),
        ],
        cols=4, cell_w=480, cell_h=480,
    )

    make_acceptance_plate()


if __name__ == "__main__":
    main()
