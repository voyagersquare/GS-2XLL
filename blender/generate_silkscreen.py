"""
Generates the 3000x2000 high-resolution transparent silkscreen decal texture
mapped onto the 3D GS-2XLL chassis top panel in Blender Cycles.
"""
import math
import os
from PIL import Image, ImageDraw, ImageFont
import layout_spec as L

SCALE = 2
W = L.CANVAS_W * SCALE  # 3000
H = L.CANVAS_H * SCALE  # 2000

FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT_REG  = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
FONT_COND = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"

def get_font(size, bold=True, condensed=False):
    path = FONT_COND if (condensed and os.path.exists(FONT_COND)) else (FONT_BOLD if bold else FONT_REG)
    return ImageFont.truetype(path, int(size * SCALE))

def px(nx): return int(round(nx * W))
def py(ny): return int(round(ny * H))

def draw_centered(draw, nx, ny, text, font, fill):
    bbox = draw.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    draw.text((px(nx) - tw // 2, py(ny) - th // 2 - bbox[1]), text, font=font, fill=fill)

def draw_left(draw, nx, ny, text, font, fill):
    bbox = draw.textbbox((0, 0), text, font=font)
    th = bbox[3] - bbox[1]
    draw.text((px(nx), py(ny) - th // 2 - bbox[1]), text, font=font, fill=fill)

def draw_right(draw, nx, ny, text, font, fill):
    bbox = draw.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    draw.text((px(nx) - tw, py(ny) - th // 2 - bbox[1]), text, font=font, fill=fill)

def draw_knob_ticks(draw, cx_n, cy_n, r_inner_px, r_outer_px):
    cx, cy = px(cx_n), py(cy_n)
    # 11 ticks from -135 deg to +135 deg (0 deg = 12 o'clock)
    for i in range(11):
        deg = -135.0 + i * 27.0
        rad = math.radians(deg - 90.0)
        x0 = cx + math.cos(rad) * r_inner_px
        y0 = cy + math.sin(rad) * r_inner_px
        x1 = cx + math.cos(rad) * r_outer_px
        y1 = cy + math.sin(rad) * r_outer_px
        w_line = 3 if i in (0, 5, 10) else 2
        draw.line([(x0, y0), (x1, y1)], fill=(215, 218, 222, 235), width=w_line)

def generate_silkscreen(out_path):
    img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    WHITE  = (232, 235, 238, 245)
    SILVER = (195, 200, 206, 240)
    MUTED  = (140, 146, 152, 210)
    YELLOW = (228, 185, 55, 245)
    GREEN  = (72, 198, 98, 245)
    DARK   = (20, 22, 25, 255)

    f_hdr   = get_font(13.5, bold=True, condensed=True)
    f_lbl   = get_font(11.5, bold=True, condensed=True)
    f_sm    = get_font(9.8,  bold=True, condensed=True)
    f_xs    = get_font(8.4,  bold=True, condensed=True)
    f_micro = get_font(7.4,  bold=True, condensed=True)
    f_logo  = get_font(22.0, bold=True, condensed=False)
    f_logo2 = get_font(26.0, bold=True, condensed=False)

    # ---------------- LEFT COLUMN ----------------
    draw_centered(d, L.LEFT_CX, 0.091, "MAIN VOLUME", f_hdr, WHITE)
    draw_knob_ticks(d, L.LEFT_CX, L.KNOB_MAIN_VOL["cy"], 66 * SCALE, 74 * SCALE)
    draw_centered(d, L.LEFT_CX - 0.032, 0.250, "MIN", f_xs, WHITE)
    draw_centered(d, L.LEFT_CX + 0.032, 0.250, "MAX", f_xs, WHITE)

    draw_centered(d, L.LEFT_CX, 0.283, "REC GAIN", f_hdr, WHITE)
    draw_knob_ticks(d, L.LEFT_CX, L.KNOB_REC_GAIN["cy"], 66 * SCALE, 74 * SCALE)
    draw_centered(d, L.LEFT_CX - 0.032, 0.442, "MIN", f_xs, WHITE)
    draw_centered(d, L.LEFT_CX + 0.032, 0.442, "MAX", f_xs, WHITE)

    # Q-Link badge
    qx, qy = px(L.LEFT_CX - 0.014), py(0.497)
    r = int(8 * SCALE)
    d.ellipse([qx - r, qy - r, qx + r, qy + r], fill=WHITE)
    draw_centered(d, L.LEFT_CX - 0.014, 0.497, "Q", f_sm, DARK)
    draw_left(d, L.LEFT_CX - 0.004, 0.497, "-Link", f_lbl, WHITE)
    draw_centered(d, L.LEFT_CX, 0.569, "AFTER", f_lbl, WHITE)

    # 5 calibration dots along right side of Q-Link fader slot
    for i in range(5):
        ny = 0.642 + i * 0.058
        cx, cy = px(L.LEFT_CX + 0.044), py(ny)
        rd = int((2.8 if i in (0, 2, 4) else 2.2) * SCALE)
        d.ellipse([cx - rd, cy - rd, cx + rd, cy + rd], fill=WHITE)

    # ---------------- LCD VISOR LEGENDS ----------------
    lx, ly, lw, lh = L.LCD_RECT
    # Pad numbers 1..12 below LCD
    for i in range(12):
        nx = lx + 0.008 + i * (lw * 0.68 / 11.0)
        draw_centered(d, nx, ly + lh + 0.013, str(i + 1), f_micro, SILVER)

    draw_left(d, lx + lw + 0.009, ly - 0.002, "PAD BANK", f_micro, SILVER)

    # GS-2XLL branding inside lower-right of LCD glossy visor (where MPC500 was)
    draw_centered(d, 0.503, 0.197, "GS-2XLL", f_logo, (215, 220, 226, 235))
    draw_centered(d, 0.503, 0.214, "SAMPLING WORKSTATION", f_micro, (165, 172, 180, 215))

    # ---------------- 12 DRUM PADS LEGENDS ----------------
    for p in L.PADS:
        left_x = p["cx"] - p["w"] * 0.5
        right_x = p["cx"] + p["w"] * 0.5
        top_y = p["cy"] - p["h"] * 0.5

        # PAD N (white, left aligned above pad)
        draw_left(d, left_x + 0.001, top_y - 0.013, f"PAD {p['number']}", f_sm, WHITE)

        # Optional PLAY LOOP / PLAY TO / PLAY FROM / PLAY ALL above PAD N
        if p["sub"]:
            draw_left(d, left_x + 0.001, top_y - 0.025, p["sub"], f_micro, WHITE)

        # Yellow mode label
        if p["mode"]:
            mode_x = p["cx"] + 0.011 if p["num"] else p["cx"] + 0.022
            draw_centered(d, mode_x, top_y - 0.013, p["mode"], f_sm, YELLOW)

        # Green numeric digit
        if p["num"]:
            draw_right(d, right_x - 0.001, top_y - 0.013, p["num"], f_sm, GREEN)

        # Vertical alpha chars to the left of each pad
        chars = list(p["alpha"])
        if chars:
            step = 0.0135 if len(chars) <= 3 else 0.0115
            start_y = p["cy"] - (len(chars) - 1) * step * 0.5
            for ci, ch in enumerate(chars):
                draw_centered(d, left_x - 0.0105, start_y + ci * step, ch, f_micro, SILVER)

    # ---------------- TOP RIGHT: DATA & CURSOR ----------------
    draw_centered(d, L.DATA_WHEEL["cx"], 0.062, "DATA", f_hdr, WHITE)
    draw_centered(d, L.CURSOR_CLUSTER["cx"], 0.062, "CURSOR", f_hdr, WHITE)

    # ---------------- RIGHT PANEL BUTTON LEGENDS ----------------
    c0, c1, c2, c3 = L.R_COLS

    # Row 0: FULL LEVEL / CANCEL, 12 LEVELS / DO IT
    draw_centered(d, c2, 0.279, "FULL LEVEL", f_sm, WHITE)
    draw_centered(d, c2, 0.328, "CANCEL", f_micro, WHITE)
    draw_centered(d, c3, 0.279, "12 LEVELS", f_sm, WHITE)
    draw_centered(d, c3, 0.328, "DO IT", f_micro, WHITE)

    # Row 1: PAD BANK bracket line + A B C D
    y_br = py(0.346)
    d.line([(px(c0 - 0.020), y_br), (px(0.735), y_br)], fill=WHITE, width=2 * SCALE)
    d.line([(px(0.810), y_br), (px(c3 + 0.020), y_br)], fill=WHITE, width=2 * SCALE)
    draw_centered(d, 0.772, 0.346, "PAD BANK", f_sm, WHITE)
    for col_x, letter in zip(L.R_COLS, ["A", "B", "C", "D"]):
        draw_centered(d, col_x, 0.363, letter, f_lbl, WHITE)

    # Row 2: TAP TEMPO, NOTE REPEAT, TRACK MUTE, STATUS
    draw_centered(d, c0, 0.431, "TAP", f_sm, WHITE)
    draw_centered(d, c0, 0.445, "TEMPO", f_sm, WHITE)
    draw_centered(d, c1, 0.431, "NOTE", f_sm, WHITE)
    draw_centered(d, c1, 0.445, "REPEAT", f_sm, WHITE)
    draw_centered(d, c2, 0.431, "TRACK", f_sm, WHITE)
    draw_centered(d, c2, 0.445, "MUTE", f_sm, WHITE)
    draw_centered(d, c3, 0.438, "STATUS", f_sm, WHITE)

    # Row 3: MODE (yellow), TIMING CORRECT, METRONOME, NUMERIC (green)
    draw_centered(d, c0, 0.525, "MODE", f_lbl, YELLOW)
    draw_centered(d, c1, 0.514, "TIMING", f_sm, WHITE)
    draw_centered(d, c1, 0.528, "CORRECT", f_sm, WHITE)
    draw_centered(d, c2, 0.525, "METRONOME", f_sm, WHITE)
    draw_centered(d, c3, 0.525, "NUMERIC", f_lbl, GREEN)

    # Row 4: MAIN bracket over SEQUENCE & TRACK, PARAMS, ERASE/UNDO
    y_m = py(0.591)
    d.line([(px(c0 - 0.020), y_m), (px(0.674), y_m)], fill=WHITE, width=2 * SCALE)
    d.line([(px(0.718), y_m), (px(c1 + 0.020), y_m)], fill=WHITE, width=2 * SCALE)
    draw_centered(d, 0.696, 0.591, "MAIN", f_sm, WHITE)
    draw_centered(d, c0, 0.610, "SEQUENCE", f_sm, WHITE)
    draw_centered(d, c1, 0.610, "TRACK", f_sm, WHITE)
    draw_centered(d, c2, 0.610, "PARAMS", f_sm, WHITE)
    draw_centered(d, c3, 0.597, "ERASE/", f_sm, WHITE)
    draw_centered(d, c3, 0.611, "UNDO", f_sm, WHITE)

    # Row 5: SHIFT light-gray housing card, LOCATE (< STEP > / < EVENT >), PLAY START
    sx0, sy0 = px(c0 - 0.025), py(0.680)
    sx1, sy1 = px(c0 + 0.025), py(0.742)
    d.rounded_rectangle([sx0, sy0, sx1, sy1], radius=5 * SCALE, fill=(212, 214, 218, 240))
    # Dark inner cutout where SHIFT pill button sits
    d.rounded_rectangle([px(c0 - 0.021), py(0.706), px(c0 + 0.021), py(0.735)], radius=3 * SCALE, fill=(14, 15, 17, 255))
    draw_centered(d, c0, 0.693, "SHIFT", f_sm, DARK)

    # LOCATE rule + STEP + EVENT
    y_loc = py(0.675)
    d.line([(px(c1 - 0.020), y_loc), (px(0.744), y_loc)], fill=WHITE, width=2 * SCALE)
    d.line([(px(0.800), y_loc), (px(c2 + 0.020), y_loc)], fill=WHITE, width=2 * SCALE)
    draw_centered(d, 0.772, 0.675, "LOCATE", f_sm, WHITE)
    draw_centered(d, c1,    0.694, "<", f_lbl, WHITE)
    draw_centered(d, 0.772, 0.694, "STEP", f_xs, WHITE)
    draw_centered(d, c2,    0.694, ">", f_lbl, WHITE)

    # EVENT bar below LOCATE buttons
    ex0, ey0 = px(c1 - 0.021), py(0.744)
    ex1, ey1 = px(c2 + 0.021), py(0.761)
    d.rectangle([ex0, ey0, px(c1 + 0.021), ey1], fill=(215, 218, 222, 235))
    d.rectangle([px(c2 - 0.021), ey0, ex1, ey1], fill=(215, 218, 222, 235))
    draw_centered(d, c1,    0.7525, "<", f_sm, DARK)
    draw_centered(d, 0.772, 0.7525, "EVENT", f_xs, WHITE)
    draw_centered(d, c2,    0.7525, ">", f_sm, DARK)

    draw_centered(d, c3, 0.672, "PLAY", f_sm, WHITE)
    draw_centered(d, c3, 0.686, "START", f_sm, WHITE)

    # Row 6: REC, OVER DUB, STOP, PLAY
    draw_centered(d, c0, 0.822, "REC", f_lbl, WHITE)
    draw_centered(d, c1, 0.813, "OVER", f_sm, WHITE)
    draw_centered(d, c1, 0.826, "DUB", f_sm, WHITE)
    draw_centered(d, c2, 0.822, "STOP", f_lbl, WHITE)
    draw_centered(d, c3, 0.822, "PLAY", f_lbl, WHITE)

    # ---------------- BOTTOM-RIGHT CHASSIS LOGO (NO AKAI BOTTOM-LEFT!) ----------------
    draw_centered(d, 0.845, 0.955, "GS-2XLL", f_logo2, (118, 124, 132, 185))
    draw_centered(d, 0.845, 0.976, "SAMPLING WORKSTATION", f_micro, (95, 100, 108, 175))

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    img.save(out_path)
    print(f"Saved silkscreen texture: {out_path} ({W}x{H})")

if __name__ == "__main__":
    base_dir = os.path.dirname(os.path.abspath(__file__))
    generate_silkscreen(os.path.join(base_dir, "silkscreen_overlay.png"))
