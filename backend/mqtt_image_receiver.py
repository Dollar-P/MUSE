"""MUSE MQTT image receiver. Run separately from existing FastAPI server."""
import base64
import binascii
import json
import re
import time
from collections import OrderedDict
from getpass import getpass
from io import BytesIO
from pathlib import Path
from PIL import Image

BROKER = "mqtt.netpie.io"
PORT = 1883  # Temporary test only: no TLS.
CHUNK_TOPIC = "@msg/muse/image/chunk"
ACK_TOPIC = "@msg/muse/image/ack"
CHUNK_SIZE = 1024
MAX_BYTES = 256 * 1024
ROOT = Path(__file__).resolve().parent


def fnv1a(data):
    h = 2166136261
    for byte in data:
        h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    return f"{h:08x}"


class Receiver:
    def __init__(self, latest):
        self.latest = Path(latest)
        self.pending = OrderedDict()
        self.completed = OrderedDict()
        self.new_image = None  # immutable bytes only for a newly completed transfer

    def accept(self, payload):
        """Return image ID only after successful validation and save (or duplicate)."""
        self.new_image = None
        if len(payload) > 1700:
            raise ValueError("Payload too large")
        obj = json.loads(payload)
        if not isinstance(obj, dict):
            raise ValueError("Expected JSON object")
        image_id = obj.get("image_id")
        digest = obj.get("fnv1a")
        index, total, size = (obj.get(k) for k in ("chunk_index", "total_chunks", "size"))
        if not isinstance(image_id, str) or not re.fullmatch(r"[0-9a-f]{16}", image_id):
            raise ValueError("Invalid image ID")
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{8}", digest):
            raise ValueError("Invalid checksum")
        if any(type(v) is not int for v in (index, total, size)):
            raise ValueError("Invalid chunk metadata")
        if not 4 <= size <= MAX_BYTES or total != (size + CHUNK_SIZE - 1) // CHUNK_SIZE or not 0 <= index < total:
            raise ValueError("Invalid size or index")
        encoded = obj.get("data")
        if not isinstance(encoded, str):
            raise ValueError("Missing data")
        chunk = base64.b64decode(encoded, validate=True)
        if len(chunk) != min(CHUNK_SIZE, size - index * CHUNK_SIZE):
            raise ValueError("Chunk length mismatch")
        now = time.monotonic()
        for key, entry in list(self.pending.items()):
            if now - entry[0] > 180:
                del self.pending[key]
        meta = (total, size, digest)
        if image_id in self.completed:
            if self.completed[image_id] != meta:
                raise ValueError("Completed image metadata mismatch")
            return image_id
        if image_id not in self.pending:
            if len(self.pending) >= 8:
                self.pending.popitem(last=False)
            self.pending[image_id] = (now, meta, {})
        started, expected, chunks = self.pending[image_id]
        if meta != expected or (index in chunks and chunks[index] != chunk):
            del self.pending[image_id]
            raise ValueError("Conflicting chunks")
        chunks[index] = chunk
        print(f"CHUNK {image_id} {len(chunks)}/{total}", flush=True)
        if len(chunks) != total:
            return None
        del self.pending[image_id]
        image = b"".join(chunks[i] for i in range(total))
        if len(image) != size or fnv1a(image) != digest:
            raise ValueError("Image checksum mismatch")
        if image[:2] != b"\xff\xd8" or image[-2:] != b"\xff\xd9":
            raise ValueError("Missing JPEG markers")
        with Image.open(BytesIO(image)) as decoded:
            if decoded.format != "JPEG" or decoded.size != (320, 240):
                raise ValueError("Expected 320x240 JPEG")
            decoded.load()
        tmp = self.latest.with_suffix(".mqtt.tmp")
        tmp.write_bytes(image)
        tmp.replace(self.latest)
        self.new_image = image
        self.completed[image_id] = meta
        if len(self.completed) > 64:
            self.completed.popitem(last=False)
        print(f"IMAGE_OK id={image_id} bytes={size} checksum={digest} saved={self.latest.name}", flush=True)
        return image_id


def main():
    import paho.mqtt.client as mqtt
    print("TEST ONLY: port 1883 is unencrypted; use non-personal objects only.")
    client_id = input("Backend Client ID: ").strip()
    token = getpass("Backend Token: ").strip()
    if not client_id or not token:
        raise SystemExit("Client ID and Token required")
    receiver = Receiver(ROOT / "latest.jpg")
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv311)
    client.username_pw_set(token)

    def on_connect(client, userdata, flags, reason_code, properties):
        print(f"Connection result: {reason_code}", flush=True)
        if reason_code == 0:
            client.subscribe(CHUNK_TOPIC, qos=1)

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if all(not code.is_failure for code in reason_codes):
            print(f"Listening on {CHUNK_TOPIC}", flush=True)
        else:
            print(f"Subscription failed: {reason_codes}", flush=True)

    def on_message(client, userdata, msg):
        if msg.topic != CHUNK_TOPIC:
            return
        try:
            image_id = receiver.accept(msg.payload)
            if image_id:
                info = client.publish(ACK_TOPIC, image_id, qos=1, retain=False)
                print(f"IMAGE_ACK queued id={image_id} rc={info.rc}", flush=True)
        except (ValueError, TypeError, OSError, binascii.Error, Image.DecompressionBombError) as exc:
            print(f"REJECTED: {exc}", flush=True)

    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect(BROKER, PORT, 60)
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        client.disconnect()


if __name__ == "__main__":
    main()
