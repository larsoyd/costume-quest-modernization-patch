#!/usr/bin/env python3
import os
import sys
import time

from evdev import AbsInfo, UInput, ecodes as e

BUTTONS = {"a": e.BTN_SOUTH, "b": e.BTN_EAST, "start": e.BTN_START}
HAT = {"up": (e.ABS_HAT0Y, -1), "down": (e.ABS_HAT0Y, 1), "left": (e.ABS_HAT0X, -1), "right": (e.ABS_HAT0X, 1)}


def pad():
    stick = AbsInfo(0, -32768, 32767, 16, 128, 0)
    trigger = AbsInfo(0, 0, 255, 0, 0, 0)
    hat = AbsInfo(0, -1, 1, 0, 0, 0)
    caps = {
        e.EV_KEY: [e.BTN_SOUTH, e.BTN_EAST, e.BTN_NORTH, e.BTN_WEST, e.BTN_TL, e.BTN_TR,
                   e.BTN_SELECT, e.BTN_START, e.BTN_MODE, e.BTN_THUMBL, e.BTN_THUMBR],
        e.EV_ABS: [(e.ABS_X, stick), (e.ABS_Y, stick), (e.ABS_RX, stick), (e.ABS_RY, stick),
                   (e.ABS_Z, trigger), (e.ABS_RZ, trigger), (e.ABS_HAT0X, hat), (e.ABS_HAT0Y, hat)],
    }
    return UInput(caps, name="Microsoft X-Box 360 pad", vendor=0x045E, product=0x028E, version=0x110, bustype=e.BUS_USB)


def press(dev, name):
    if name in HAT:
        axis, value = HAT[name]
        dev.write(e.EV_ABS, axis, value)
        dev.syn()
        time.sleep(0.15)
        dev.write(e.EV_ABS, axis, 0)
    else:
        dev.write(e.EV_KEY, BUTTONS[name], 1)
        dev.syn()
        time.sleep(0.15)
        dev.write(e.EV_KEY, BUTTONS[name], 0)
    dev.syn()
    print(f"[pad] press={name}", flush=True)


def main():
    if len(sys.argv) != 3:
        sys.exit("refused: usage pad.py SECONDS COMMAND_FILE")
    deadline = time.monotonic() + float(sys.argv[1])
    commands = sys.argv[2]
    dev = pad()
    try:
        print(f"[pad] device={dev.device.path}", flush=True)
        while time.monotonic() < deadline:
            if os.path.exists(commands):
                with open(commands) as f:
                    names = f.read().split()
                os.unlink(commands)
                for name in names:
                    press(dev, name)
                    time.sleep(0.4)
            time.sleep(0.1)
    finally:
        dev.close()
        print("[pad] closed", flush=True)


if __name__ == "__main__":
    main()
