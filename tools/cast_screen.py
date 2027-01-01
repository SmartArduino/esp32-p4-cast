#!/usr/bin/env python3
"""Shows this computer's screen on the board, without a browser.

    pip install mss pillow
    python tools/cast_screen.py                  finds the board by itself
    python tools/cast_screen.py 192.168.1.66 --monitor 2 --fps 20
"""
import argparse
import io
import sys
import time

from PIL import Image

from mcst import KEY, PING, SHOWN, STOP, Sender, discover

SCREEN = (480, 854)


def size_for(width, height):
    """Whole blocks of 16 that fill the screen, turned when that fits better."""
    limit = SCREEN[::-1] if width > height else SCREEN
    scale = min(1, limit[0] / width, limit[1] / height)
    return tuple(max(16, round(side * scale / 16) * 16) for side in (width, height))


def encode(image, quality):
    out = io.BytesIO()
    image.resize(size_for(*image.size), Image.BILINEAR, reducing_gap=1.5).save(out, "JPEG", quality=quality)
    return out.getvalue()


def run(sender, grab, fps, quality, seconds=None):
    """Sends pictures, never more than one ahead of the screen. Returns how many were shown."""
    began = told = spoke = time.monotonic()
    shown = count = waiting = 0
    last = None
    while seconds is None or time.monotonic() - began < seconds:
        started = time.monotonic()
        picture = encode(grab(), quality)
        if picture != last:
            sender.send(KEY, picture, int(started * 1e6))
            last, spoke = picture, started
            waiting += 1
        elif started - spoke > 2:
            sender.send(PING)
            spoke = started
        while waiting > 1:
            kind, _, _ = sender.receive()
            if kind == STOP:
                return shown
            if kind == SHOWN:
                waiting -= 1
                shown += 1
                count += 1
        if started - told > 2:
            print(f"\r{count / (started - told):.0f} pictures per second ", end="", flush=True)
            told, count = started, 0
        time.sleep(max(0, started + 1 / fps - time.monotonic()))
    return shown


def connect(addresses, **hello):
    """The first board that takes JPEG pictures. Other receivers of the protocol refuse them."""
    for address in addresses:
        try:
            return Sender(address, codec="mjpeg", **hello)
        except OSError as e:
            reason = e
    raise reason


def main():
    import mss
    parser = argparse.ArgumentParser(description="Shows this computer's screen on a P4 Cast board.")
    parser.add_argument("address", nargs="?", help="shown on the board; searched for when left out")
    parser.add_argument("--monitor", type=int, default=1)
    parser.add_argument("--fps", type=float, default=25)
    parser.add_argument("--quality", type=int, default=75)
    args = parser.parse_args()
    addresses = [args.address] if args.address else [b["ip"] for b in discover()]
    if not addresses:
        sys.exit("No board found. Is it on the same network? Its address is on its screen.")
    with mss.mss() as screens:
        area = screens.monitors[args.monitor]
        width, height = size_for(area["width"], area["height"])

        def grab():
            shot = screens.grab(area)
            return Image.frombytes("RGB", shot.size, shot.bgra, "raw", "BGRX")

        try:
            sender = connect(addresses, name="PC", width=width, height=height, fps=round(args.fps))
        except OSError as e:
            sys.exit(f"The board did not accept: {e}")
        print(f"Showing this screen on {sender.socket.getpeername()[0]}, Ctrl+C ends it")
        try:
            run(sender, grab, args.fps, args.quality)
            print("\nEnded on the board")
        except KeyboardInterrupt:
            print("\nStopped")
        except OSError as e:
            print(f"\nLost the board: {e}")
        finally:
            sender.close()


if __name__ == "__main__":
    main()
