import argparse
import base64
import io
import time
from pathlib import Path

MAX_SIZE = 256 * 1024

def fnv1a(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xffffffff
    return h

def receive(port, timeout=90):
    deadline = time.monotonic() + timeout
    seq = None
    data = bytearray()
    while time.monotonic() < deadline:
        line = port.readline().strip()
        if line.startswith(b'MUSE_JPEG_BEGIN '):
            try:
                _, s, n, h = line.split()
                seq, size, checksum = int(s), int(n), int(h, 16)
                if not 4 <= size <= MAX_SIZE:
                    raise ValueError('size')
                data = bytearray()
                print(f'Receiving JPEG {seq}: {size} bytes', flush=True)
            except ValueError:
                seq = None
        elif seq is not None and line.startswith(b'MUSE_DATA '):
            try:
                chunk = base64.b64decode(line.split(maxsplit=1)[1], validate=True)
                if not chunk or len(chunk) != min(384, size-len(data)):
                    raise ValueError('chunk size')
                data.extend(chunk)
            except (ValueError, IndexError):
                seq = None
        elif seq is not None and line.startswith(b'MUSE_JPEG_END '):
            if line == f'MUSE_JPEG_END {seq}'.encode() and len(data) == size and fnv1a(data) == checksum:
                return bytes(data), seq
            print('Corrupt transfer; waiting for next frame', flush=True)
            seq = None
        elif line.startswith(b'I ') or line.startswith(b'E ') or line.startswith(b'W '):
            print(line.decode(errors='replace'), flush=True)
    raise TimeoutError('No valid JPEG. Check COM port and firmware; close monitor.')

def validate_jpeg(data):
    from PIL import Image
    if not data.startswith(b'\xff\xd8') or not data.endswith(b'\xff\xd9'):
        raise ValueError('Missing JPEG markers')
    with Image.open(io.BytesIO(data)) as im:
        if im.format != 'JPEG' or im.size != (320, 240):
            raise ValueError(f'Unexpected image: {im.format} {im.size}')
        im.load()

def main():
    import serial
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', default='COM8')
    ap.add_argument('--baud', type=int, default=115200)
    ap.add_argument('--output', default='esp32_capture.jpg')
    args = ap.parse_args()
    print(f'Listening on {args.port} at {args.baud} baud...', flush=True)
    with serial.Serial(port=None, baudrate=args.baud, timeout=1) as port:
        port.dtr = False
        port.rts = False
        port.port = args.port
        port.open()
        data, seq = receive(port)
    validate_jpeg(data)
    Path(args.output).write_bytes(data)
    print(f'PASS: JPEG {seq}, {len(data)} bytes, 320x240, FNV-1a {fnv1a(data):08x}')
    print(f'Saved original ESP32 JPEG to {Path(args.output).resolve()}')

if __name__ == '__main__':
    main()
