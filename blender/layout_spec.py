"""
Single source of truth for the GS-2XLL hardware UI geometry (exact Akai MPC500 layout).
All normalized coordinates are in top-down 2D UI space:
  x in [0.0, 1.0] (left -> right)
  y in [0.0, 1.0] (top -> bottom)
Canvas aspect ratio is 3:2 (1500 x 1000 px), matching physical chassis 266mm x 177.33mm.
"""

CANVAS_W = 1500
CANVAS_H = 1000
CHASSIS_W_M = 0.2660
CHASSIS_H_M = CHASSIS_W_M * (CANVAS_H / CANVAS_W)  # 0.177333 m
CHASSIS_D_M = 0.0440

# Normalized (cx, cy, w, h) helper
# All positions calibrated pixel-for-pixel from the reference MPC500 top-panel photograph.

LCD_RECT = (0.2760, 0.1045, 0.2345, 0.0715)  # x, y, w, h (top-left origin)
VISOR_RECT = (0.1725, 0.0230, 0.4360, 0.2000)

# 12 Drum Pads (index 0..11 = PAD 1..PAD 12)
# Row 3 (bottom): PAD 1, 2, 3
# Row 2:          PAD 4, 5, 6
# Row 1:          PAD 7, 8, 9
# Row 0 (top):    PAD 10, 11, 12
PAD_COLS_CX = [0.2430, 0.3888, 0.5346]
PAD_ROWS_CY = [0.8400, 0.6680, 0.4950, 0.3220]  # bottom -> top (row 0 = pads 1..3)
PAD_W = 0.1125
PAD_H = 0.1225

PADS = []
PAD_META = [
    # pad_num (1..12), mode_label, num_label, top_left_sub, side_alpha
    (1,  "SLIDER",    "1",   "",          "ABC"),
    (2,  "LOAD",      "2",   "",          "DEF"),
    (3,  "SAVE",      "3",   "",          "GHI"),
    (4,  "RECORD",    "4",   "",          "JKL"),
    (5,  "TRIM",      "5",   "",          "MNO"),
    (6,  "PROGRAM",   "6",   "",          "PQR"),
    (7,  "MIDI/SYNC", "7",   "",          "STU"),
    (8,  "OTHER",     "8",   "",          "VWX"),
    (9,  "EFFECT",    "9",   "PLAY ALL",  "YZ"),
    (10, "SEQ EDIT",  "0",   "PLAY LOOP", "&#-"),
    (11, "STEP EDIT", "-/+", "PLAY TO",   "()"),
    (12, "SONG",      "",    "PLAY FROM", "SPACE"),
]

for idx, (pnum, mode_lbl, num_lbl, sub_lbl, alpha_lbl) in enumerate(PAD_META):
    row = idx // 3
    col = idx % 3
    cx = PAD_COLS_CX[col]
    cy = PAD_ROWS_CY[row]
    PADS.append({
        "index": idx,
        "number": pnum,
        "cx": cx,
        "cy": cy,
        "w": PAD_W,
        "h": PAD_H,
        "mode": mode_lbl,
        "num": num_lbl,
        "sub": sub_lbl,
        "alpha": alpha_lbl,
    })

# Left Column Controls
LEFT_CX = 0.1045
KNOB_MAIN_VOL = {"id": "main_volume", "cx": LEFT_CX, "cy": 0.1810, "d_w": 0.0800, "d_h": 0.1200}
KNOB_REC_GAIN = {"id": "rec_gain",    "cx": LEFT_CX, "cy": 0.3730, "d_w": 0.0800, "d_h": 0.1200}
BTN_Q_AFTER   = {"id": "q_after",     "cx": LEFT_CX, "cy": 0.5380, "w": 0.0390, "h": 0.0250, "kind": "pill"}
FADER_TRACK   = {"id": "q_slider",    "cx": LEFT_CX, "cy": 0.7550, "w": 0.0380, "h": 0.2900,
                 "y_top": 0.6180, "y_bot": 0.8920, "cap_w": 0.0350, "cap_h": 0.0950}

# Top Right: DATA Wheel & CURSOR 4-Way Cluster
DATA_WHEEL = {"id": "data_wheel", "cx": 0.6940, "cy": 0.1750, "d_w": 0.1240, "d_h": 0.1860}
CURSOR_CLUSTER = {
    "id": "cursor",
    "cx": 0.8520, "cy": 0.1480, "w": 0.1200, "h": 0.1210,
}

# Right Panel 4-Column Grid
R_COLS = [0.6580, 0.7340, 0.8100, 0.8860]
PILL_W = 0.0390
PILL_H = 0.0245
SQ_W   = 0.0500
SQ_H   = 0.0720

BUTTONS = [
    # Row 0: FULL LEVEL (col 2), 12 LEVELS (col 3) with LEDs to their left
    {"id": "full_level", "cx": R_COLS[2], "cy": 0.3040, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "left"},
    {"id": "twelve_lvl", "cx": R_COLS[3], "cy": 0.3040, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "left"},

    # Row 1: PAD BANK A, B, C, D
    {"id": "bank_a", "cx": R_COLS[0], "cy": 0.3860, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "top"},
    {"id": "bank_b", "cx": R_COLS[1], "cy": 0.3860, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "top"},
    {"id": "bank_c", "cx": R_COLS[2], "cy": 0.3860, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "top"},
    {"id": "bank_d", "cx": R_COLS[3], "cy": 0.3860, "w": PILL_W, "h": PILL_H, "kind": "pill", "led_side": "top"},

    # Row 2: TAP TEMPO, NOTE REPEAT, TRACK MUTE, STATUS
    {"id": "tap_tempo",   "cx": R_COLS[0], "cy": 0.4670, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "note_repeat", "cx": R_COLS[1], "cy": 0.4670, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "track_mute",  "cx": R_COLS[2], "cy": 0.4670, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "status",      "cx": R_COLS[3], "cy": 0.4670, "w": PILL_W, "h": PILL_H, "kind": "pill"},

    # Row 3: MODE, TIMING CORRECT, METRONOME, NUMERIC
    {"id": "mode",           "cx": R_COLS[0], "cy": 0.5510, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "timing_correct", "cx": R_COLS[1], "cy": 0.5510, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "metronome",      "cx": R_COLS[2], "cy": 0.5510, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "numeric",        "cx": R_COLS[3], "cy": 0.5510, "w": PILL_W, "h": PILL_H, "kind": "pill"},

    # Row 4: MAIN (SEQUENCE, TRACK), PARAMS, ERASE/UNDO
    {"id": "sequence",   "cx": R_COLS[0], "cy": 0.6350, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "track",      "cx": R_COLS[1], "cy": 0.6350, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "params",     "cx": R_COLS[2], "cy": 0.6350, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "erase_undo", "cx": R_COLS[3], "cy": 0.6350, "w": PILL_W, "h": PILL_H, "kind": "pill"},

    # Row 5: SHIFT, LOCATE <, LOCATE >, PLAY START
    {"id": "shift",      "cx": R_COLS[0], "cy": 0.7200, "w": PILL_W, "h": PILL_H, "kind": "pill_framed"},
    {"id": "locate_lt",  "cx": R_COLS[1], "cy": 0.7200, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "locate_gt",  "cx": R_COLS[2], "cy": 0.7200, "w": PILL_W, "h": PILL_H, "kind": "pill"},
    {"id": "play_start", "cx": R_COLS[3], "cy": 0.7350, "w": SQ_W,   "h": SQ_H,   "kind": "sq_white"},

    # Row 6: Transport — REC, OVER DUB, STOP, PLAY
    {"id": "rec",     "cx": R_COLS[0], "cy": 0.8700, "w": SQ_W, "h": SQ_H, "kind": "sq_red"},
    {"id": "overdub", "cx": R_COLS[1], "cy": 0.8700, "w": SQ_W, "h": SQ_H, "kind": "sq_red"},
    {"id": "stop",    "cx": R_COLS[2], "cy": 0.8700, "w": SQ_W, "h": SQ_H, "kind": "sq_white"},
    {"id": "play",    "cx": R_COLS[3], "cy": 0.8700, "w": SQ_W, "h": SQ_H, "kind": "sq_white", "led_side": "play_top"},
]

# LED indicator positions (normalized cx, cy, radius_x)
LEDS = {
    "full_level": (R_COLS[2] - 0.0320, 0.3040, 0.0055),
    "twelve_lvl": (R_COLS[3] - 0.0320, 0.3040, 0.0055),
    "bank_a":     (R_COLS[0],          0.3630, 0.0045),
    "bank_b":     (R_COLS[1],          0.3630, 0.0045),
    "bank_c":     (R_COLS[2],          0.3630, 0.0045),
    "bank_d":     (R_COLS[3],          0.3630, 0.0045),
    "play":       (R_COLS[3],          0.8060, 0.0065),
    "rec":        (R_COLS[0],          0.8160, 0.0045),
    "overdub":    (R_COLS[1],          0.8160, 0.0045),
    "q_after":    (LEFT_CX - 0.0290,   0.5380, 0.0045),
}

def norm_to_world(nx, ny):
    """Convert normalized UI (0..1, top-left origin) to Blender world (X, Y) in meters."""
    wx = (nx - 0.5) * CHASSIS_W_M
    wy = (0.5 - ny) * CHASSIS_H_M
    return wx, wy
