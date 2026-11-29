#!/usr/bin/env python3
import argparse
import math
import os
import re
import socket
import sys
import time

import numpy as np

# SDL2 gamecontroller button indices
BTN_A = 0
BTN_B = 1
BTN_X = 2
BTN_Y = 3
BTN_BACK = 4
BTN_START = 6
BTN_DPAD_UP = 11
BTN_DPAD_DOWN = 12
BTN_DPAD_LEFT = 13
BTN_DPAD_RIGHT = 14

AXIS_LX = 0
AXIS_LY = 1

KEY_RETURN = (40, 13)
KEY_ESC = (41, 27)


def parse_kv(line):
    parts = line.strip().split()
    ok = parts[0] == "ok" if parts else False
    kv = {}
    for p in parts[1:]:
        if "=" in p:
            k, v = p.split("=", 1)
            kv[k] = v
    return ok, kv, line.strip()


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+\d+\s", data)
    w, h = int(m.group(1)), int(m.group(2))
    return np.frombuffer(data, np.uint8, w * h * 3, m.end()).reshape(h, w, 3)


class ProbeClient:
    def __init__(self, sock_path, connect_timeout=30.0):
        self.sock_path = sock_path
        self.sock = None
        self.buf = b""
        deadline = time.monotonic() + connect_timeout
        while time.monotonic() < deadline:
            port_file = sock_path[4:] if sock_path.startswith("tcp:") else None
            if os.path.exists(port_file or sock_path):
                if port_file:
                    with open(port_file) as f:
                        port = f.read().strip()
                    if not port.isdigit():
                        time.sleep(0.05)
                        continue
                    s, target = socket.socket(socket.AF_INET, socket.SOCK_STREAM), ("127.0.0.1", int(port))
                else:
                    s, target = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM), sock_path
                s.settimeout(15.0)
                try:
                    s.connect(target)
                    self.sock = s
                    break
                except OSError:
                    s.close()
            time.sleep(0.05)
        if not self.sock:
            raise TimeoutError(f"could not connect to {sock_path}")

    def close(self):
        if self.sock:
            try:
                self.sock.close()
            finally:
                self.sock = None

    def cmd(self, text):
        self.sock.sendall((text + "\n").encode("utf-8"))
        while b"\n" not in self.buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("probe socket closed")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("utf-8", errors="replace")

    def status(self):
        ok, kv, raw = parse_kv(self.cmd("status"))
        if not ok:
            raise RuntimeError(f"status failed: {raw}")
        out = {}
        for k, v in kv.items():
            if k in ("frame", "movies", "is_gamepad", "vpad", "in_world", "paused", "cutscene") or k.endswith("_tick"):
                out[k] = int(v)
            else:
                out[k] = float(v)
        return out

    def wait_frames(self, n):
        ok, kv, raw = parse_kv(self.cmd(f"wait_frames {n}"))
        if not ok:
            raise RuntimeError(f"wait_frames failed: {raw}")
        return int(kv.get("frame", 0))

    def dump(self, path):
        ok, kv, raw = parse_kv(self.cmd(f"dump {path}"))
        if not ok:
            raise RuntimeError(f"dump failed: {raw}")
        return int(kv["w"]), int(kv["h"]), int(kv["frame"]), kv["path"]

    def lua(self, code):
        raw = self.cmd("lua " + code.replace("\n", " "))
        ok = raw.startswith("ok ")
        res = raw.split("res=", 1)[1] if "res=" in raw else raw
        return ok, res

    def tap_pad(self, btn, hold=4, settle=4):
        self.cmd(f"pad_btn {btn} 1")
        self.wait_frames(hold)
        self.cmd(f"pad_btn {btn} 0")
        self.wait_frames(settle)

    def tap_key(self, scancode, sym, hold=4, settle=4):
        self.cmd(f"key {scancode} {sym} 1")
        self.wait_frames(hold)
        self.cmd(f"key {scancode} {sym} 0")
        self.wait_frames(settle)

    def pad_attach(self, attached):
        ok, kv, raw = parse_kv(self.cmd(f"pad_attach {1 if attached else 0}"))
        if not ok:
            raise RuntimeError(f"pad_attach failed: {raw}")
        return kv

    def set_axis(self, axis, val):
        self.cmd(f"pad_axis {axis} {val}")

    def wait_until(self, pred, timeout=25.0, step_frames=4, label="condition"):
        deadline = time.monotonic() + timeout
        last_val = None
        while time.monotonic() < deadline:
            last_val = pred()
            if last_val:
                return last_val
            self.wait_frames(step_frames)
        raise TimeoutError(f"timed out waiting for {label} (last={last_val})")

    def quit(self):
        try:
            self.cmd("quit")
        except OSError:
            pass


def enter_game_from_menu(cli, hz, out_dir):
    # wait for main menu to settle, then press A through title and continue
    cli.wait_until(lambda: cli.status().get("frame", 0) > 20, timeout=20.0, label="boot frames")
    cli.wait_until(lambda: cli.status().get("movies", 0) >= 1, timeout=20.0, label="menu movie")
    cli.wait_frames(max(15, hz // 3))
    menu_ppm = os.path.join(out_dir, "menu.ppm")
    w, h, _, _ = cli.dump(menu_ppm)
    print(f"[harness] menu_dump w={w} h={h}")

    def in_world():
        return cli.status().get("in_world", 0) == 1

    for attempt in range(16):
        if in_world():
            break
        cli.tap_pad(BTN_A, hold=max(4, hz // 30), settle=max(15, hz // 3))
    cli.wait_until(in_world, timeout=25.0, step_frames=max(5, hz // 15), label="world load")
    # skip any opening cutscene and wait for fade-in
    for _ in range(25):
        st = cli.status()
        if st.get("cutscene", 0) == 0 and st.get("w0_time", 0.0) > 1.5:
            break
        if st.get("cutscene", 0) == 1:
            cli.cmd("skip_cutscenes")
            cli.tap_pad(BTN_A, hold=max(3, hz // 30), settle=max(10, hz // 10))
        else:
            cli.wait_frames(max(15, hz // 4))
    cli.wait_until(lambda: cli.status().get("cutscene", 0) == 0, timeout=15.0, step_frames=max(6, hz // 15), label="cutscene end")
    cli.wait_frames(max(20, hz // 3))


def scenario_battle(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    ok, mission = cli.lua("return tostring(game.GetMissionName(game.GetActiveMission()))")
    print(f"[harness] loaded mission={mission}")

    # trigger battle if not active yet by moving forward and checking world 3
    s0 = cli.status()
    t_start = time.monotonic()
    w3_moving = False
    while time.monotonic() - t_start < 15.0:
        a = cli.status()
        cli.wait_frames(max(10, hz // 6))
        b = cli.status()
        if b.get("w3_tick", 0) > a.get("w3_tick", 0):
            w3_moving = True
            break
        # nudge forward with stick and swing to engage nearby monster if in suburbs
        cli.set_axis(AXIS_LY, -28000)
        cli.wait_frames(max(10, hz // 6))
        cli.set_axis(AXIS_LY, 0)
        cli.tap_pad(BTN_X, hold=max(3, hz // 30), settle=max(6, hz // 15))

    s1 = cli.status()
    n_frames = max(60, hz)
    cli.wait_frames(n_frames)
    s2 = cli.status()
    dt = max(1e-6, s2["t"] - s1["t"])
    swap_hz = (s2["frame"] - s1["frame"]) / dt
    w0_hz = (s2.get("w0_tick", 0) - s1.get("w0_tick", 0)) / dt
    w3_hz = (s2.get("w3_tick", 0) - s1.get("w3_tick", 0)) / dt
    w3_period = s2.get("w3_period", 0.0)
    w, h, _, _ = cli.dump(os.path.join(out_dir, "battle.ppm"))
    print(
        f"[metric] battle w3_moving={int(w3_moving)} swap_hz={swap_hz:.1f} "
        f"w0_hz={w0_hz:.1f} w3_hz={w3_hz:.1f} w3_period={w3_period:.6f} dump={w}x{h}"
    )
    ok_rate = w3_period > 0 and abs((1.0 / w3_period) - hz) <= max(2.0, hz * 0.05)
    print(f"[assert] battle_world_rate result={'PASS' if ok_rate else 'FAIL'} target_hz={hz} w3_cfg_hz={1.0/w3_period if w3_period else 0:.1f}")
    return 0 if ok_rate else 1


def scenario_house2(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    ok, mission = cli.lua("return tostring(game.GetMissionName(game.GetActiveMission()))")
    print(f"[harness] loaded mission={mission}")

    def sib_pos():
        ok_p, res = cli.lua(
            "local m = game.GetActiveMission() "
            "local s = m and m.sibling or game.FindEntity('Reynold') or game.FindEntity('Wren') "
            "if not s then return 'none' end "
            "local x,y,z = game.GetAbsPosition(s) "
            "return string.format('%.3f,%.3f,%.3f', x, y, z)"
        )
        if not ok_p or res == "none" or "," not in res:
            return None
        return tuple(float(v) for v in res.split(","))

    pos0 = sib_pos()
    print(f"[harness] sibling_start={pos0}")
    # advance dialogue lines and monitor sibling climb onto porch
    samples = []
    max_step = 0.0
    prev = pos0
    step_f = max(2, hz // 30)
    for i in range(60):
        if i % 6 == 0:
            cli.tap_pad(BTN_A, hold=max(2, hz // 45), settle=step_f)
        else:
            cli.wait_frames(step_f)
        cur = sib_pos()
        if cur:
            samples.append(cur)
            if prev:
                d = math.hypot(cur[0] - prev[0], cur[2] - prev[2])
                if d > max_step:
                    max_step = d
            prev = cur
    w, h, _, _ = cli.dump(os.path.join(out_dir, "house2.ppm"))
    end_pos = samples[-1] if samples else None
    print(f"[metric] house2 sibling_end={end_pos} max_xz_step={max_step:.4f} samples={len(samples)} dump={w}x{h}")
    return 0


def check_pad_map(cli, label):
    st = cli.status()
    live = sum(1 for i in range(int(st.get("pads", 0))) if st.get(f"pad{i}_on") == 1)
    ok = live == 1
    print(f"[assert] pad_devices_{label} result={'PASS' if ok else 'FAIL'} live={live} want=1")
    for btn in (BTN_A, BTN_B, BTN_X, BTN_Y):
        cli.cmd(f"pad_btn {btn} 1")
        cli.wait_frames(2)
        held = int(cli.status().get("vg_d", -1))
        cli.cmd(f"pad_btn {btn} 0")
        cli.wait_frames(10)
        good = held == 1 << btn
        ok = ok and good
        print(f"[assert] pad_map_{label} result={'PASS' if good else 'FAIL'} btn={btn} held={held} want={1 << btn}")
    return ok


def scenario_pause_and_hotplug(cli, hz, out_dir, want_w, want_h, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    w1, h1, _, _ = cli.dump(os.path.join(out_dir, "world.ppm"))
    print(f"[metric] world_dump={w1}x{h1}")
    ok_dim = (w1 == want_w and h1 == want_h)
    print(f"[assert] full_drawable_dump result={'PASS' if ok_dim else 'FAIL'} want={want_w}x{want_h} got={w1}x{h1}")

    # pause menu dimming check
    hold_f = max(8, hz // 15)
    cli.tap_pad(BTN_START, hold=hold_f, settle=max(12, hz // 6))
    if cli.status().get("paused", 0) != 1:
        cli.lua("game.SetIngameGUIState(3)")
    cli.wait_until(lambda: cli.status().get("paused", 0) == 1, timeout=10.0, step_frames=3, label="pause menu")
    cli.wait_frames(max(12, hz // 6))
    wp, hp, _, _ = cli.dump(os.path.join(out_dir, "pause.ppm"))
    world_img = read_ppm(os.path.join(out_dir, "world.ppm"))
    pause_img = read_ppm(os.path.join(out_dir, "pause.ppm"))
    w16 = want_h * 16 // 9
    left = (want_w - w16) // 2 if w16 < want_w else 0
    ok_pause = True
    if left > 0 and world_img.shape == pause_img.shape:
        w_side = np.concatenate([world_img[:, : left - 4], world_img[:, want_w - left + 4:]], axis=1).mean()
        p_side = np.concatenate([pause_img[:, : left - 4], pause_img[:, want_w - left + 4:]], axis=1).mean()
        ratio = p_side / max(1.0, w_side)
        w_edge = np.concatenate([world_img[:, left + 2: left + 18], world_img[:, want_w - left - 18: want_w - left - 2]], axis=1).mean()
        p_edge = np.concatenate([pause_img[:, left + 2: left + 18], pause_img[:, want_w - left - 18: want_w - left - 2]], axis=1).mean()
        edge_ratio = p_edge / max(1.0, w_edge)
        # the game draws no backdrop behind its pause menu
        ok_pause = abs(ratio - 1.0) < 0.05 and abs(edge_ratio - 1.0) < 0.05
        print(
            f"[assert] pause_undimmed result={'PASS' if ok_pause else 'FAIL'} "
            f"world_side={w_side:.1f} pause_side={p_side:.1f} ratio={ratio:.3f} "
            f"edge_ratio={edge_ratio:.3f}"
        )
    # unpause
    cli.lua("game.SetIngameGUIState(0)")
    cli.wait_until(lambda: cli.status().get("paused", 0) == 0, timeout=10.0, step_frames=3, label="unpause")

    # keyboard switch + controller disconnect/reconnect test
    cli.tap_key(*KEY_RETURN, hold=hold_f, settle=max(8, hz // 15))
    s_kb = cli.status()
    cli.tap_pad(BTN_A, hold=hold_f, settle=max(8, hz // 15))
    s_pad1 = cli.status()
    cli.pad_attach(False)
    cli.wait_frames(max(12, hz // 6))
    cli.pad_attach(True)
    cli.wait_frames(max(12, hz // 6))
    cli.tap_key(*KEY_RETURN, hold=hold_f, settle=max(8, hz // 15))
    cli.tap_pad(BTN_A, hold=hold_f, settle=max(8, hz // 15))
    s_pad2 = cli.status()
    ok_hotplug = s_pad1.get("is_gamepad") == 1 and s_pad2.get("is_gamepad") == 1
    print(
        f"[assert] controller_hotplug result={'PASS' if ok_hotplug else 'FAIL'} "
        f"after_kb={s_kb.get('is_gamepad')} before_unplug={s_pad1.get('is_gamepad')} after_replug={s_pad2.get('is_gamepad')}"
    )
    ok_map = check_pad_map(cli, "replug")
    return 0 if (ok_dim and ok_pause and ok_hotplug and ok_map) else 1


def scenario_pad_late(cli, hz, out_dir, enter=enter_game_from_menu):
    cli.wait_until(lambda: cli.status().get("frame", 0) > 20, timeout=20.0, label="boot frames")
    before = int(cli.status().get("pads", 0))
    cli.pad_attach(True)
    cli.wait_frames(max(12, hz // 6))
    enter(cli, hz, out_dir)
    print(f"[metric] pads_before_attach={before}")
    ok = check_pad_map(cli, "late")
    cli.pad_attach(False)
    cli.wait_frames(max(12, hz // 6))
    cli.pad_attach(True)
    cli.wait_frames(max(12, hz // 6))
    ok = check_pad_map(cli, "late_replug") and ok
    return 0 if ok else 1


def scenario_stairs(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    cli.wait_until(lambda: cli.status().get("w0_time", 0.0) > 2.0, timeout=15.0, step_frames=max(4, hz // 15), label="post-load settle")
    # teleport to house 2 staircase foot and climb -z onto porch
    cli.lua("game.TeleportPlayer(game.GetLocalPlayer(), nil, -12.000, 2.950, 27.800)")
    cli.wait_frames(max(12, hz // 6))
    s0 = cli.status()
    y_start = s0.get("y", 0.0)
    z_start = s0.get("z", 0.0)
    max_step = 0.0
    max_y = y_start
    min_z = z_start
    total_dist = 0.0
    prev = (s0.get("x", 0.0), s0.get("z", 0.0))
    # push straight -z in camera-relative coords up house 2 staircase
    cli.set_axis(AXIS_LX, -22000)
    cli.set_axis(AXIS_LY, -24000)
    n_samples = max(45, int(hz * 1.5))
    moved_frames = 0
    for _ in range(n_samples):
        cli.wait_frames(1)
        st = cli.status()
        cur = (st.get("x", 0.0), st.get("z", 0.0))
        d = math.hypot(cur[0] - prev[0], cur[1] - prev[1])
        if 0.001 < d < 5.0:
            total_dist += d
            moved_frames += 1
            if d > max_step:
                max_step = d
        if st.get("y", 0.0) > max_y:
            max_y = st.get("y", 0.0)
        if cur[1] < min_z:
            min_z = cur[1]
        prev = cur
    cli.set_axis(AXIS_LY, 0)
    cli.set_axis(AXIS_LX, 0)
    w, h, _, _ = cli.dump(os.path.join(out_dir, "stairs.ppm"))
    limit = 0.28 if hz <= 40 else (0.14 if hz <= 125 else 0.11)
    ok_climb = max_y >= 3.50 and min_z <= 26.2
    ok_smooth = ok_climb and max_step <= limit
    print(
        f"[metric] stairs hz={hz} y_start={y_start:.3f} max_y={max_y:.3f} z_start={z_start:.3f} min_z={min_z:.3f} "
        f"max_frame_xz={max_step:.4f} limit={limit:.2f} moved_frames={moved_frames}/{n_samples} dump={w}x{h}"
    )
    print(f"[assert] stair_climb result={'PASS' if ok_climb else 'FAIL'} max_y={max_y:.3f} min_z={min_z:.3f}")
    print(f"[assert] stair_smoothness result={'PASS' if ok_smooth else 'FAIL'}")
    return 0 if ok_smooth else 1


def scenario_battle_block(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    ok, mission = cli.lua("return tostring(game.GetMissionName(game.GetActiveMission()))")
    print(f"[harness] loaded mission={mission}")
    ok_map = check_pad_map(cli, "boot")

    ok_b, res_b = cli.lua("cq.dbgStartBattleDefault() return 'started'")
    print(f"[harness] start_battle ok={ok_b} res={res_b}")
    t_start = time.monotonic()
    while time.monotonic() - t_start < 15.0:
        a = cli.status()
        if a.get("b_state", 0) > 0:
            break
        cli.wait_frames(max(6, hz // 15))

    btn_map = {0: BTN_A, 1: BTN_B, 2: BTN_X, 3: BTN_Y}
    last_sig = None
    saw_block = False
    block_ok = False
    t_battle = time.monotonic()
    step_f = max(1, hz // 60)
    last_menu_tap = 0.0
    while time.monotonic() - t_battle < 40.0:
        st = cli.status()
        bs = int(st.get("b_state", 0))
        mg = int(st.get("b_mg", -1))
        bt = float(st.get("b_timer", 0.0))
        bd = float(st.get("b_dur", 0.0))
        bok = int(st.get("b_ok", 0))
        bfail = int(st.get("b_fail", 0))
        sig = (bs, mg, bok, bfail)
        if sig != last_sig:
            print(f"[battle] f={st['frame']} state={bs} mg={mg} timer={bt:.3f} dur={bd:.3f} ok={bok} fail={bfail}")
            last_sig = sig
        if bs == 6 and mg in btn_map and not saw_block:
            saw_block = True
            btn = btn_map[mg]
            print(f"[battle] BLOCK PROMPT mg={mg} btn={btn} timer={bt:.3f} dur={bd:.3f}")
            cli.dump(os.path.join(out_dir, "block_prompt.ppm"))
            cli.cmd(f"pad_btn {btn} 1")
            for _ in range(max(6, hz // 20)):
                cli.wait_frames(1)
                s_mid = cli.status()
                print(
                    f"[battle]  hold f={s_mid['frame']} state={int(s_mid.get('b_state',0))} "
                    f"mg={int(s_mid.get('b_mg',-1))} timer={float(s_mid.get('b_timer',0)):.3f} "
                    f"dur={float(s_mid.get('b_dur',0)):.3f} ok={int(s_mid.get('b_ok',0))} fail={int(s_mid.get('b_fail',0))} "
                    f"vg_p={s_mid.get('vg_p')} vg_d={s_mid.get('vg_d')}"
                )
                if int(s_mid.get("b_ok", 0)) == 1:
                    block_ok = True
                    break
            cli.cmd(f"pad_btn {btn} 0")
            for _ in range(10):
                cli.wait_frames(step_f)
                s_after = cli.status()
                if int(s_after.get("b_ok", 0)) == 1:
                    block_ok = True
                    break
            print(f"[battle] after_press state={int(s_after.get('b_state',0))} ok={int(s_after.get('b_ok',0))} fail={int(s_after.get('b_fail',0))}")
            break
        elif bs in (2, 3, 4, 5) and time.monotonic() - last_menu_tap > 0.6:
            # basic attack sits on X in the attack menu, later menus confirm with A
            cli.tap_pad(BTN_X if bs == 2 else BTN_A, hold=max(3, hz // 30), settle=max(4, hz // 20))
            last_menu_tap = time.monotonic()
        else:
            cli.wait_frames(step_f)

    print(f"[assert] battle_block_seen result={'PASS' if saw_block else 'FAIL'}")
    print(f"[assert] battle_block_ok result={'PASS' if block_ok else 'FAIL'}")
    return 0 if (ok_map and saw_block and block_ok) else 1


def scenario_npc_route(cli, hz, out_dir, enter=enter_game_from_menu):
    # seed saves must be the roam town save with the princess group at the park
    enter(cli, hz, out_dir)
    cli.lua("game.TeleportPlayer(game.GetLocalPlayer(), nil, 148.7, 3.2, 60.5) return 'ok'")
    cli.wait_frames(hz)
    sx, sz = 145.6, 72.3
    ok, picked = cli.lua(
        f"local t=game.GetEntitiesInRadius({sx},3.2,{sz},3) local best,bd for i,e in ipairs(t) do "
        f"local x,y,z=game.GetAbsPosition(e) if x and x~=0 then local d=(x-{sx})^2+(z-{sz})^2 "
        f"if not bd or d<bd then best,bd=e,d end end end _G.npc=best return tostring(best)")
    print(f"[harness] npc={picked}")
    walked, last = 0.0, None
    for _ in range(60):
        ok, res = cli.lua("local x,y,z=game.GetAbsPosition(_G.npc) return string.format('%.3f %.3f',x,z)")
        x, z = map(float, res.split())
        if last:
            walked += math.hypot(x - last[0], z - last[1])
        last = (x, z)
        cli.wait_frames(max(1, hz // 2))
    ok_walk = walked >= 25.0
    print(f"[assert] npc_route result={'PASS' if ok_walk else 'FAIL'} walked={walked:.2f} want>=25 end={last[0]:.2f},{last[1]:.2f}")
    return 0 if ok_walk else 1


def scenario_squirrel(cli, hz, out_dir, enter=enter_game_from_menu):
    # seed saves must be the roam town save before wren at the cherry tree yard
    enter(cli, hz, out_dir)
    pos = "local x,y,z=game.GetAbsPosition(game.GetLocalPlayer()) return string.format('%.3f %.3f',x,z)"
    cli.lua("game.TeleportPlayer(game.GetLocalPlayer(), nil, 121.2, 3.2, 103.0) return 'ok'")
    cli.wait_frames(max(15, hz // 2))
    for _ in range(8):
        cli.tap_pad(BTN_A, hold=max(2, hz // 15), settle=max(15, hz // 2))
    cli.lua("game.TeleportPlayer(game.GetLocalPlayer(), nil, 120.6, 3.226, 95.0) return 'ok'")
    cli.wait_frames(max(15, hz // 2))
    start = tuple(map(float, cli.lua(pos)[1].split()))
    cli.set_axis(AXIS_LY, -26000)
    last, max_jump, frames = start, 0.0, 0
    while frames < hz * 4:
        if frames == hz * 3 // 2:
            cli.set_axis(AXIS_LY, 0)
        frames = cli.wait_frames(1) and frames + 1
        p = tuple(map(float, cli.lua(pos)[1].split()))
        max_jump = max(max_jump, math.dist(p, last))
        last = p
    drift = math.dist(last, start)
    ok_jump = max_jump < 1.0
    ok_drift = drift < 5.0
    print(f"[assert] squirrel_no_warp result={'PASS' if ok_jump else 'FAIL'} max_jump={max_jump:.3f} want<1")
    print(f"[assert] squirrel_knockback result={'PASS' if ok_drift else 'FAIL'} drift={drift:.2f} want<5 end={last[0]:.2f},{last[1]:.2f}")
    return 0 if ok_jump and ok_drift else 1


def scenario_menu_bars(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    cli.wait_frames(hz)

    def grab(name):
        path = os.path.join(out_dir, f"menu_{name}.ppm")
        w, h, _, _ = cli.dump(path)
        return read_ppm(path).astype(float), w, h

    def strips(img, w, left):
        bars = np.concatenate([img[:, : left - 4], img[:, w - left + 4:]], axis=1)
        edge = np.concatenate([img[:, left + 2: left + 18], img[:, w - left - 18: w - left - 2]], axis=1)
        return bars.reshape(-1), edge.reshape(-1)

    ok = True
    for state, name in ((1, "stamp_shop"), (2, "char_select"), (3, "pause"), (4, "notebook"), (5, "sell_screen"), (7, "cutscene_pause")):
        world, w, h = grab(f"{name}_world")
        left = (w - h * 16 // 9) // 2
        if left <= 8:
            print(f"[assert] menu_bars result=FAIL reason=no_bars res={w}x{h}")
            return 1
        cli.lua(f"game.SetIngameGUIState({state}) return 'ok'")
        cli.wait_frames(hz // 2)
        img, _, _ = grab(name)
        cli.lua("game.SetIngameGUIState(0) return 'ok'")
        cli.wait_frames(hz // 2)
        after, _, _ = grab(f"{name}_closed")
        w_bars, w_edge = strips(world, w, left)
        m_bars, m_edge = strips(img, w, left)
        a_bars, _ = strips(after, w, left)
        fb = np.polyfit(w_bars, m_bars, 1)
        fe = np.polyfit(w_edge, m_edge, 1)
        fa = np.polyfit(w_bars, a_bars, 1)
        good = abs(fb[0] - fe[0]) < 0.03 and abs(fb[1] - fe[1]) < 3.0
        # the game dims nothing behind its pause screens
        if state in (3, 7):
            good = good and fe[0] > 0.95
        gone = fa[0] > 0.95 and abs(fa[1]) < 3.0
        ok = ok and good and gone
        print(f"[assert] menu_bars_{name} result={'PASS' if good else 'FAIL'} bar_slope={fb[0]:.3f} edge_slope={fe[0]:.3f} "
              f"bar_offset={fb[1]:.1f} edge_offset={fe[1]:.1f}")
        print(f"[assert] menu_bars_{name}_closed result={'PASS' if gone else 'FAIL'} bar_slope={fa[0]:.3f} bar_offset={fa[1]:.1f}")
    return 0 if ok else 1


def scenario_costume_chooser(cli, hz, out_dir, enter=enter_game_from_menu):
    # seed saves must have more than one costume
    enter(cli, hz, out_dir)
    cli.wait_frames(hz)
    world_path, open_path = os.path.join(out_dir, "chooser_world.ppm"), os.path.join(out_dir, "chooser.ppm")
    w, h, _, _ = cli.dump(world_path)
    ok_lua, res = cli.lua("hud.ShowCostumeChooser(true) return 'ok'")
    cli.wait_frames(hz)
    cli.dump(open_path)
    world, img = read_ppm(world_path).astype(float), read_ppm(open_path).astype(float)
    left = (w - h * 16 // 9) // 2
    bars = (np.concatenate([world[:, : left - 4], world[:, w - left + 4:]], axis=1).reshape(-1),
            np.concatenate([img[:, : left - 4], img[:, w - left + 4:]], axis=1).reshape(-1))
    edge = (np.concatenate([world[:, left + 2: left + 18], world[:, w - left - 18: w - left - 2]], axis=1).reshape(-1),
            np.concatenate([img[:, left + 2: left + 18], img[:, w - left - 18: w - left - 2]], axis=1).reshape(-1))
    fb, fe = np.polyfit(*bars, 1), np.polyfit(*edge, 1)
    ok = ok_lua and fe[0] < 0.5 and abs(fb[0] - fe[0]) < 0.03 and abs(fb[1] - fe[1]) < 3.0
    print(f"[assert] costume_chooser_bars result={'PASS' if ok else 'FAIL'} bar_slope={fb[0]:.3f} edge_slope={fe[0]:.3f} lua={res}")
    return 0 if ok else 1


def scenario_quit_to_menu(cli, hz, out_dir, enter=enter_game_from_menu):
    enter(cli, hz, out_dir)
    cli.wait_frames(hz)
    ok_lua, res = cli.lua("app.DoQuitToMenu() return 'ok'")
    cli.wait_until(lambda: cli.status().get("in_world", 1) == 0, timeout=20.0, step_frames=max(6, hz // 15), label="main menu")
    cli.wait_frames(hz * 2)
    path = os.path.join(out_dir, "quit_menu.ppm")
    w, h, _, _ = cli.dump(path)
    img = read_ppm(path).astype(float)
    left = (w - h * 16 // 9) // 2
    bars = np.concatenate([img[:, : left - 2], img[:, w - left + 2:]], axis=1)
    ok = ok_lua and bars.max() <= 2
    print(f"[assert] quit_menu_bars_black result={'PASS' if ok else 'FAIL'} bar_mean={bars.mean():.2f} bar_max={bars.max():.0f}")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("scenario", choices=["battle", "battle_block", "costume_chooser", "house2", "menu_bars", "npc_route", "pad_late", "pause_hotplug", "quit_to_menu", "squirrel", "stairs"])
    ap.add_argument("--sock", default=os.environ.get("CQ_SOCK", ""))
    ap.add_argument("--out", default=os.environ.get("CQ_OUT", "."))
    ap.add_argument("--w", type=int, default=int(os.environ.get("CQ_W", "3440")))
    ap.add_argument("--h", type=int, default=int(os.environ.get("CQ_H", "1440")))
    ap.add_argument("--hz", type=int, default=int(os.environ.get("CQ_HZ", "180")))
    args = ap.parse_args()

    cli = ProbeClient(args.sock)
    try:
        if args.scenario == "battle":
            rc = scenario_battle(cli, args.hz, args.out)
        elif args.scenario == "battle_block":
            rc = scenario_battle_block(cli, args.hz, args.out)
        elif args.scenario == "menu_bars":
            rc = scenario_menu_bars(cli, args.hz, args.out)
        elif args.scenario == "npc_route":
            rc = scenario_npc_route(cli, args.hz, args.out)
        elif args.scenario == "quit_to_menu":
            rc = scenario_quit_to_menu(cli, args.hz, args.out)
        elif args.scenario == "squirrel":
            rc = scenario_squirrel(cli, args.hz, args.out)
        elif args.scenario == "pad_late":
            rc = scenario_pad_late(cli, args.hz, args.out)
        elif args.scenario == "costume_chooser":
            rc = scenario_costume_chooser(cli, args.hz, args.out)
        elif args.scenario == "house2":
            rc = scenario_house2(cli, args.hz, args.out)
        elif args.scenario == "stairs":
            rc = scenario_stairs(cli, args.hz, args.out)
        else:
            rc = scenario_pause_and_hotplug(cli, args.hz, args.out, args.w, args.h)
        cli.quit()
        sys.exit(rc)
    finally:
        cli.close()


if __name__ == "__main__":
    main()
