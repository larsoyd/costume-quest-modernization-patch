#!/usr/bin/env python3
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness  # noqa: E402
from harness import BTN_DPAD_DOWN, ProbeClient, parse_kv  # noqa: E402

W, H, OUT = int(os.environ["CQ_W"]), int(os.environ["CQ_H"]), os.environ["CQ_OUT"]
HZ, SCENARIO = int(os.environ.get("CQ_HZ", "60")), os.environ.get("CQ_SCENARIO", "")


class WinProbe(ProbeClient):
    def dump(self, path):
        ok, kv, raw = parse_kv(self.cmd("dump Z:" + path.replace("/", "\\")))
        if not ok:
            raise RuntimeError(f"dump failed: {raw}")
        return int(kv["w"]), int(kv["h"]), int(kv["frame"]), path


probe = WinProbe(os.environ["CQ_SOCK"], 90)


def cmd(text):
    reply = probe.cmd(text)
    print(f"[route] t={time.monotonic():.2f} cmd={text[:70]} reply={reply[:200]}", flush=True)
    if not reply.startswith("ok"):
        sys.exit(f"[route] FAIL cmd={text} reply={reply}")
    return reply


# waits count vanilla frames, which come at 30 Hz in the world and 60 Hz in menus,
# so every build and rate takes the same route in wall time
def wait(frames):
    st = probe.status()
    end = st["t"] + frames / (30 if st.get("in_world") else 60)
    while st["t"] < end:
        cmd(f"wait_frames {max(1, min(240, int((end - st['t']) * HZ)))}")
        st = probe.status()


def shot(name):
    cmd("dump Z:" + OUT.replace("/", "\\") + f"\\{name}.ppm")


def xdo(*args):
    subprocess.run(["xdotool", *args], timeout=10, check=True)


def press(key, frames=60):
    xdo("keydown", key)
    wait(9)
    xdo("keyup", key)
    wait(frames)


def hold(key, frames):
    xdo("keydown", key)
    wait(frames)
    xdo("keyup", key)
    wait(30)


# stage units of the 1280x720 menu to window pixels, centred and fitted to height
def point(sx, sy):
    s = H / 720 if W * 9 >= H * 16 else W / 1280
    return int((W - 1280 * s) / 2 + sx * s), int((H - 720 * s) / 2 + sy * s)


def hover(sx, sy):
    x, y = point(sx, sy)
    xdo("mousemove", str(x), str(y))
    wait(18)
    xdo("mousemove_relative", "1", "0")
    wait(18)
    xdo("mousemove_relative", "--", "-1", "0")
    wait(48)


def enter_game():
    hover(640, 264)
    press("Return", 180)
    press("Return", 180)
    press("Down", 60)
    press("Return", 1500)
    wait(720)


wait(840)
if SCENARIO:
    enter_game()
    skip = lambda cli, hz, out_dir: None  # noqa: E731
    if SCENARIO == "pause_hotplug":
        sys.exit(harness.scenario_pause_and_hotplug(probe, HZ, OUT, W, H, enter=skip))
    sys.exit(getattr(harness, "scenario_" + SCENARIO)(probe, HZ, OUT, enter=skip))
shot("menu")
for _ in range(2):
    cmd(f"pad_btn {BTN_DPAD_DOWN} 1")
    wait(9)
    cmd(f"pad_btn {BTN_DPAD_DOWN} 0")
    wait(30)
wait(120)
shot("pad_down")
for sy in (264, 322, 380, 436, 494):
    hover(640, sy)
    shot(f"hy_{sy}")
for sx in (435, 400, 845, 885):
    hover(640, 264)
    hover(sx, 436)
    shot(f"hx_{sx}")
enter_game()
shot("hud")
hold("s", 120)
hold("w", 120)
shot("walk")
cmd("lua local p = game.GetLocalPlayer()  game.SpawnAtEntity('Suburbs_ME2', domain.GetDomainFromEntity(p), p)")
wait(120)
hold("s", 42)
hold("w", 30)
press("space", 30)
press("space", 30)
hold("w", 18)
press("space", 60)
for n in range(1, 9):
    wait(150)
    shot(f"battle_{n}")
