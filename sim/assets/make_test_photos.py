"""Generate self-made 400x225 baseline JPEG test photos for the simulator.

Nothing here comes from the site:
  - lamp_on / lamp_off: duck #27 in front of a grey wall (focus x = 148).
  - motion_stand / motion_sit: duck #24 standing & sitting with yellow box and
    pose skeleton drawn in the frame (focus x = 220), matching camera B's style.

Run from sim/assets/ (requires `cjpeg`):
    python3 make_test_photos.py
"""
from __future__ import annotations

import subprocess
import tempfile
from pathlib import Path

W, H = 400, 225
LAMP = (172, 45)
OUT_DIR = Path(__file__).resolve().parent


def new_canvas(bg: tuple[int, int, int]) -> list[tuple[int, int, int]]:
    return [bg] * (W * H)


def px(buf, x: int, y: int, c: tuple[int, int, int]) -> None:
    if 0 <= x < W and 0 <= y < H:
        buf[y * W + x] = c


def rect_fill(buf, x0: int, y0: int, x1: int, y1: int, c: tuple[int, int, int]) -> None:
    for y in range(max(0, y0), min(H, y1 + 1)):
        for x in range(max(0, x0), min(W, x1 + 1)):
            buf[y * W + x] = c


def rect_outline(
    buf, x0: int, y0: int, x1: int, y1: int, t: int, c: tuple[int, int, int]
) -> None:
    for y in range(max(0, y0), min(H, y1 + 1)):
        row_edge = y < y0 + t or y > y1 - t
        for x in range(max(0, x0), min(W, x1 + 1)):
            if row_edge or x < x0 + t or x > x1 - t:
                buf[y * W + x] = c


def disc(buf, cx: int, cy: int, r: int, c: tuple[int, int, int]) -> None:
    for y in range(cy - r, cy + r + 1):
        for x in range(cx - r, cx + r + 1):
            if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                px(buf, x, y, c)


def line(
    buf, x0: int, y0: int, x1: int, y1: int, r: int, c: tuple[int, int, int]
) -> None:
    steps = max(abs(x1 - x0), abs(y1 - y0), 1)
    for i in range(steps + 1):
        x = round(x0 + (x1 - x0) * i / steps)
        y = round(y0 + (y1 - y0) * i / steps)
        disc(buf, x, y, r, c)


def shot_lamp(lamp_on: bool) -> list[tuple[int, int, int]]:
    buf = new_canvas((58, 62, 68))  # grey wall
    rect_fill(buf, 0, 150, W - 1, H - 1, (96, 78, 60))  # table top
    rect_fill(buf, 0, 40, W - 1, 119, (74, 78, 86))     # shelf band
    # duck #27: white body, orange beak, dark eye
    disc(buf, 148, 92, 34, (236, 238, 240))
    disc(buf, 118, 70, 20, (236, 238, 240))
    rect_fill(buf, 96, 64, 111, 69, (236, 170, 40))
    disc(buf, 116, 66, 4, (30, 30, 34))
    # lamp housing
    disc(buf, LAMP[0], LAMP[1], 9, (40, 40, 44))
    if lamp_on:
        disc(buf, LAMP[0], LAMP[1], 7, (255, 255, 250))
    else:
        disc(buf, LAMP[0], LAMP[1], 6, (120, 120, 126))
    return buf


def shot_motion(standing: bool) -> list[tuple[int, int, int]]:
    # Plain studio room with wall panels and light floor; duck #24 centered at x=220
    buf = new_canvas((84, 92, 102))
    rect_fill(buf, 0, 0, 72, 172, (112, 118, 126))       # left wall block
    rect_fill(buf, 316, 0, W - 1, 172, (108, 96, 82))    # right box silhouette
    rect_fill(buf, 0, 172, W - 1, H - 1, (148, 144, 136))  # floor mat
    cx = 220

    yellow_box = (242, 200, 32)
    green = (48, 224, 96)
    blue = (56, 150, 255)
    red = (245, 72, 64)
    white = (238, 240, 244)
    orange = (232, 126, 36)
    dark = (42, 46, 52)

    if standing:
        # Standing duck #24: tall neck, head high, legs extended
        # Orange feet
        rect_fill(buf, cx - 22, 182, cx - 8, 192, orange)
        rect_fill(buf, cx + 8, 182, cx + 22, 192, orange)
        # Legs & dark hip joint
        rect_fill(buf, cx - 18, 146, cx - 9, 183, dark)
        rect_fill(buf, cx + 9, 146, cx + 18, 183, dark)
        # White torso & side pods
        rect_fill(buf, cx - 28, 126, cx + 28, 154, white)
        rect_fill(buf, cx - 16, 98, cx + 16, 134, (226, 230, 234))
        # Neck & head
        rect_fill(buf, cx - 6, 72, cx + 6, 102, dark)
        disc(buf, cx, 56, 21, white)
        rect_fill(buf, cx - 22, 56, cx + 16, 65, orange)
        disc(buf, cx - 10, 52, 3, dark)

        # Camera B yellow bbox + pose skeleton (green spine, blue left leg, red right leg)
        rect_outline(buf, cx - 34, 34, cx + 34, 196, 2, yellow_box)
        joints = {
            "head": (cx + 2, 50),
            "neck": (cx - 2, 82),
            "hip": (cx, 122),
            "l_hip": (cx - 14, 136),
            "l_knee": (cx - 18, 162),
            "l_foot": (cx - 14, 186),
            "r_hip": (cx + 14, 136),
            "r_knee": (cx + 18, 162),
            "r_foot": (cx + 14, 186),
        }
        line(buf, *joints["head"], *joints["neck"], 1, green)
        line(buf, *joints["neck"], *joints["hip"], 1, green)
        line(buf, *joints["hip"], *joints["l_hip"], 1, blue)
        line(buf, *joints["l_hip"], *joints["l_knee"], 1, blue)
        line(buf, *joints["l_knee"], *joints["l_foot"], 1, blue)
        line(buf, *joints["hip"], *joints["r_hip"], 1, red)
        line(buf, *joints["r_hip"], *joints["r_knee"], 1, red)
        line(buf, *joints["r_knee"], *joints["r_foot"], 1, red)
        for name, (jx, jy) in joints.items():
            c = green if name in ("head", "neck", "hip") else (blue if name.startswith("l_") else red)
            disc(buf, jx, jy, 3, c)
    else:
        # Sitting duck #24: body lowered onto floor, head tilted forward, legs folded
        rect_fill(buf, cx - 34, 152, cx + 34, 188, white)
        rect_fill(buf, cx - 20, 158, cx + 20, 188, dark)
        rect_fill(buf, cx - 14, 130, cx + 14, 158, (226, 230, 234))
        # Lowered head
        disc(buf, cx - 6, 102, 22, white)
        rect_fill(buf, cx - 28, 104, cx + 14, 113, orange)
        disc(buf, cx - 16, 98, 3, dark)

        # Shorter yellow bbox around folded lower body + folded leg skeleton (like kf_all.jpg)
        rect_outline(buf, cx - 38, 146, cx + 38, 194, 2, yellow_box)
        joints = {
            "l_hip": (cx - 10, 158),
            "l_knee": (cx - 24, 174),
            "l_foot": (cx - 16, 188),
            "r_hip": (cx + 10, 158),
            "r_knee": (cx + 24, 174),
            "r_foot": (cx + 16, 188),
        }
        line(buf, *joints["l_hip"], *joints["r_hip"], 1, green)
        line(buf, *joints["l_hip"], *joints["l_knee"], 1, blue)
        line(buf, *joints["l_knee"], *joints["l_foot"], 1, blue)
        line(buf, *joints["r_hip"], *joints["r_knee"], 1, red)
        line(buf, *joints["r_knee"], *joints["r_foot"], 1, red)
        for name, (jx, jy) in joints.items():
            c = blue if name.startswith("l_") else red
            disc(buf, jx, jy, 3, c)

    return buf


def encode_baseline_jpeg(buf: list[tuple[int, int, int]], out_jpg: Path) -> bytes:
    with tempfile.TemporaryDirectory() as tmp:
        ppm = Path(tmp) / "frame.ppm"
        with ppm.open("wb") as f:
            f.write(f"P6\n{W} {H}\n255\n".encode("ascii"))
            f.write(bytes(v for c in buf for v in c))
        subprocess.run(
            ["cjpeg", "-baseline", "-quality", "84", "-outfile", str(out_jpg), str(ppm)],
            check=True,
        )
    return out_jpg.read_bytes()


def format_c_array(name: str, data: bytes) -> str:
    lines = [f"const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append(f"const unsigned int {name}_len = {len(data)}U;\n")
    return "\n".join(lines)


def main() -> None:
    items = [
        ("sim_photo_lamp_on", "lamp_on.jpg", shot_lamp(True)),
        ("sim_photo_lamp_off", "lamp_off.jpg", shot_lamp(False)),
        ("sim_photo_motion_stand", "motion_stand.jpg", shot_motion(True)),
        ("sim_photo_motion_sit", "motion_sit.jpg", shot_motion(False)),
    ]

    h_lines = ["/* Self-made photos for the showroom simulator; not from the site. */"]
    c_lines = [
        "/* Auto-generated by sim/assets/make_test_photos.py; self-made test photos. */",
        '#include "sim_test_photos.h"\n',
    ]
    for sym, jpg_name, pixels in items:
        data = encode_baseline_jpeg(pixels, OUT_DIR / jpg_name)
        print(f"Wrote {jpg_name}: {len(data)} bytes")
        h_lines.append(f"extern const unsigned char {sym}[];")
        h_lines.append(f"extern const unsigned int {sym}_len;")
        c_lines.append(format_c_array(sym, data))

    (OUT_DIR / "sim_test_photos.h").write_text("\n".join(h_lines) + "\n", encoding="utf-8")
    (OUT_DIR / "sim_test_photos.c").write_text("\n".join(c_lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
