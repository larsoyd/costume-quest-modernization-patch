#!/usr/bin/env python3
import argparse
import math
import os
import re
import sys

import numpy as np

A16 = 16 / 9
failures = 0


def report(name, ok, **values):
    global failures
    failures += not ok
    fields = " ".join(f"{k}={v}" for k, v in values.items())
    print(f"[check] {name} result={'PASS' if ok else 'FAIL'} {fields}")


def ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    # one byte ends the header, the first pixel may look like whitespace
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+\d+\s", data)
    w, h = int(m.group(1)), int(m.group(2))
    return np.frombuffer(data, np.uint8, w * h * 3, m.end()).reshape(h, w, 3)


def lines(run, tag):
    pat = re.compile(r"\[" + tag + r"\] (.*)")
    with open(os.path.join(run, "probe.log")) as f:
        for line in f:
            m = pat.match(line)
            if m:
                yield dict(kv.split("=", 1) for kv in m.group(1).split() if "=" in kv)


def frame_of(w, h):
    w16 = h * 16 // 9
    return (w16, (w - w16) // 2) if w16 < w else (w, 0)


def check_camera(run, w, h):
    cams = [c for c in lines(run, "camera") if int(c["w"]) == w and int(c["h"]) == h]
    if not cams:
        return report("camera", False, reason="no camera lines at this resolution")
    worst = max(abs(float(c["m11"]) / float(c["m00"]) - w / h) for c in cams)
    report("hor_plus", worst < 1e-3, samples=len(cams), aspect=f"{w / h:.4f}", max_error=f"{worst:.2e}")
    want = max(w / h, A16)
    sim = max(abs(float(c["sim_m11"]) / float(c["sim_m00"]) - want) for c in cams)
    report("sim_view", sim < 1e-3, expected_aspect=f"{want:.4f}", max_error=f"{sim:.2e}")
    inv = max(abs(float(c["sim_inv_m00"]) * float(c["sim_m00"]) - 1) for c in cams)
    report("sim_view_inverse", inv < 1e-3, max_error=f"{inv:.2e}")


def check_viewport(run, w, h):
    rects = {(int(v["x"]), int(v["y"]), int(v["w"]), int(v["h"])) for v in lines(run, "viewport")}
    w16, left = frame_of(w, h)
    full = [r for r in rects if r[3] == h and r != (0, 0, w, h)]
    if left:
        report("ui_frame", (left, 0, w16, h) in rects, expected=f"{left},0,{w16},{h}", other=full)
    else:
        report("ui_frame", not full, expected="only full window", other=full)


def check_bars(run, w, h):
    w16, left = frame_of(w, h)
    if not left:
        return
    img = ppm(os.path.join(run, "menu.ppm"))
    bars = np.concatenate([img[:, : left - 2], img[:, w - left + 2:]], axis=1)
    mean = float(bars.mean())
    report("menu_bars_black", mean < 4, mean=f"{mean:.2f}")
    walk = ppm(os.path.join(run, "walk.ppm"))
    side = np.concatenate([walk[:, : left - 2], walk[:, w - left + 2:]], axis=1)
    lit = float((side.max(axis=2) > 8).mean())
    report("world_fills_width", lit > 0.2, side_lit=f"{lit:.3f}")


def check_battle_bars(run, w, h):
    w16, left = frame_of(w, h)
    if not left:
        return
    means = []
    for n in range(1, 9):
        path = os.path.join(run, f"battle_{n}.ppm")
        if os.path.exists(path):
            img = ppm(path)
            means.append(float(np.concatenate([img[:, : left - 2], img[:, w - left + 2:]], axis=1).mean()))
    worst = max(means) if means else 255
    report("battle_bars_black", worst < 4, worst_mean=f"{worst:.2f}", shots=len(means))


def check_pad(run, w, h):
    rows = red_rows(ppm(os.path.join(run, "pad_down.ppm")), h)
    want = stage_y(380, w, h)
    got = (rows[0] + rows[1]) / 2 if rows else -1
    report("controller_menu", abs(got - want) < 12 * h / 1440, want=f"{want:.0f}", got=f"{got:.0f}")


def check_sdl(run):
    sdl = next(lines(run, "sdl"), None)
    if sdl is None:
        return report("runtime_sdl", False, reason="no sdl line")
    major, minor, patch = (int(v) for v in sdl["version"].split("."))
    report("runtime_sdl", (major, minor) >= (2, 26), version=sdl["version"], path=sdl["path"])


def red_rows(img, h):
    half = int(420 * h / 1440)
    mid = img.shape[1] // 2
    band = img[:, mid - half: mid + half].astype(int)
    red = (band[..., 0] > 140) & (band[..., 1] < 60) & (band[..., 2] < 60)
    rows = np.nonzero(red.sum(axis=1) > 150 * h / 1440)[0]
    return (int(rows[0]), int(rows[-1])) if len(rows) else None


def stage_y(sy, w, h):
    s = h / 720 if w * 9 >= h * 16 else w / 1280
    return (h - 720 * s) / 2 + sy * s


def check_mouse(run, w, h):
    for sy in (264, 322, 380, 436, 494):
        rows = red_rows(ppm(os.path.join(run, f"hy_{sy}.ppm")), h)
        want = stage_y(sy, w, h)
        got = (rows[0] + rows[1]) / 2 if rows else -1
        report(f"mouse_y_{sy}", abs(got - want) < 12 * h / 1440, want=f"{want:.0f}", got=f"{got:.0f}")
    for sx in (435, 400, 845, 885):
        rows = red_rows(ppm(os.path.join(run, f"hx_{sx}.ppm")), h)
        want = stage_y(436, w, h)
        got = (rows[0] + rows[1]) / 2 if rows else -1
        report(f"mouse_x_{sx}", abs(got - want) < 12 * h / 1440, want_row=f"{want:.0f}", got_row=f"{got:.0f}")


def walk_speed(run):
    sim = [s for s in lines(run, "sim") if int(s["tick"]) > 0]
    pts = [(float(s["time"]), float(s["x"]), float(s["y"]), float(s["z"])) for s in sim]
    steps = [(b[0] - a[0], math.dist(a[1:], b[1:])) for a, b in zip(pts, pts[1:])]
    moving = [(t, d) for t, d in steps if 0 < d < 5]
    time = sum(t for t, _ in moving)
    return (sum(d for _, d in moving) / time if time else 0), time


def battle_crop(img, h):
    k = h / 1440
    mid = img.shape[1] // 2
    return img[int(250 * k): int(810 * k), mid + int(-1130 * k): mid + int(-30 * k)].astype(float)


def check_pair(ref, run, h):
    scores = []
    for n in range(1, 9):
        a, b = (os.path.join(d, f"battle_{n}.ppm") for d in (ref, run))
        if os.path.exists(a) and os.path.exists(b):
            ca, cb = battle_crop(ppm(a), h), battle_crop(ppm(b), h)
            scores.append(float(np.sqrt(((ca - cb) ** 2).mean())) / 255)
    best = min(scores) if scores else 1
    report("battle_markers", best < 0.05, rmse=f"{best:.4f}", shots=len(scores))
    (sr, tr), (st, tt) = walk_speed(ref), walk_speed(run)
    report("walk_speed", tt > 1 and abs(st - sr) <= 0.02 * sr, reference=f"{sr:.3f}", run=f"{st:.3f}", moving_s=f"{tt:.2f}")


def check_identity(ref, run):
    def rects(d):
        return sorted({(v["x"], v["y"], v["w"], v["h"]) for v in lines(d, "viewport")})

    def cams(d):
        return {c["fov"]: (c["w"], c["h"], c["m00"], c["m11"], c["sim_m00"], c["sim_m11"], c["sim_inv_m00"]) for c in lines(d, "camera")}

    report("same_viewports", rects(ref) == rects(run), reference=len(rects(ref)), run=len(rects(run)))
    a, b = cams(ref), cams(run)
    shared = set(a) & set(b)
    differ = sorted(f for f in shared if a[f] != b[f])
    report("same_cameras", len(shared) >= 3 and not differ, shared_states=len(shared), differ=differ)


def main():
    ap = argparse.ArgumentParser(description="assert widescreen behaviour from a runtime capture")
    ap.add_argument("run")
    ap.add_argument("width", type=int)
    ap.add_argument("height", type=int)
    ap.add_argument("--reference", help="vanilla 16:9 capture at the same height")
    ap.add_argument("--identical", help="capture that must match exactly, for 16:9 runs")
    ap.add_argument("--windows", action="store_true", help="a capture of the Windows build, which has no SDL")
    args = ap.parse_args()
    if not os.path.exists(os.path.join(args.run, "probe.log")):
        report("capture", False, reason=f"no probe log in {args.run}")
        sys.exit(1)
    check_camera(args.run, args.width, args.height)
    check_viewport(args.run, args.width, args.height)
    check_bars(args.run, args.width, args.height)
    check_mouse(args.run, args.width, args.height)
    check_battle_bars(args.run, args.width, args.height)
    if not args.windows:
        check_sdl(args.run)
    check_pad(args.run, args.width, args.height)
    if args.reference:
        check_pair(args.reference, args.run, args.height)
    if args.identical:
        check_identity(args.identical, args.run)
    print(f"[check] run={args.run} failures={failures}")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
