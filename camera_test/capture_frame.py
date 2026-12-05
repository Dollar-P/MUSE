import argparse
import base64
import time
from pathlib import Path

WIDTH, HEIGHT = 320, 240
FRAME_BYTES = WIDTH * HEIGHT * 2


def fnv1a(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def decode_rgb565(raw, byteorder="big"):
    if len(raw) != FRAME_BYTES:
        raise ValueError("Invalid frame length")
    rgb = bytearray(WIDTH * HEIGHT * 3)
    for i in range(0, len(raw), 2):
        a, b = raw[i:i+2]
        value = (a << 8 | b) if byteorder == "big" else (b << 8 | a)
        r, g, bl = value >> 11, (value >> 5) & 63, value & 31
        j = (i // 2) * 3
        rgb[j:j+3] = bytes((r * 255 // 31, g * 255 // 63, bl * 255 // 31))
    return bytes(rgb)


def receive_frame(port, timeout=100):
    deadline = time.monotonic() + timeout
    seq, expected_hash, data = None, None, bytearray()
    while time.monotonic() < deadline:
        line = port.readline().strip()
        if line.startswith(b"MUSE_FRAME_BEGIN "):
            try:
                _, new_seq, size, checksum = line.split()
                if int(size) != FRAME_BYTES:
                    raise ValueError("wrong size")
                seq, expected_hash = int(new_seq), int(checksum, 16)
                data = bytearray()
                print(f"Receiving frame {seq} ({FRAME_BYTES} bytes)...", flush=True)
            except ValueError:
                seq = None
        elif seq is not None and line.startswith(b"MUSE_DATA "):
            try:
                chunk = base64.b64decode(line.split(maxsplit=1)[1], validate=True)
                if len(chunk) != 384 or len(data) + len(chunk) > FRAME_BYTES:
                    raise ValueError("invalid chunk")
                data.extend(chunk)
                if len(data) % (384 * 100) == 0:
                    print(f"  {len(data) / FRAME_BYTES:.0%}", flush=True)
            except (ValueError, IndexError):
                seq = None
        elif seq is not None and line.startswith(b"MUSE_FRAME_END "):
            if line == f"MUSE_FRAME_END {seq}".encode() and len(data) == FRAME_BYTES and fnv1a(data) == expected_hash:
                return bytes(data), seq, expected_hash
            print("Incomplete or corrupted transfer; looking for next frame.", flush=True)
            seq = None
    raise TimeoutError("No valid frame. Check COM port, baud, firmware and close idf.py monitor.")


def main():
    import serial
    from PIL import Image
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM8")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--output", default="capture")
    parser.add_argument("--byteorder", choices=("big", "little"), default="big")
    args = parser.parse_args()
    print(f"Listening on {args.port} at {args.baud} baud...", flush=True)
    with serial.Serial(port=None, baudrate=args.baud, timeout=1) as port:
        port.dtr = False
        port.rts = False
        port.port = args.port
        port.open()
        raw, seq, checksum = receive_frame(port)
    base = Path(args.output)
    base.with_suffix(".rgb565").write_bytes(raw)
    image = Image.frombytes("RGB", (WIDTH, HEIGHT), decode_rgb565(raw, args.byteorder))
    image.save(base.with_suffix(".png"))
    image.save(base.with_suffix(".jpg"), quality=92, subsampling=0)
    print(f"PASS: frame {seq}, {len(raw)} bytes, FNV-1a {checksum:08x}")
    print(f"Saved {base.with_suffix('.png').resolve()} and JPEG + raw RGB565")


if __name__ == "__main__":
    main()
