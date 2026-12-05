"""MUSE Phase 4.2: receive NETPIE images and generate music in a bounded worker.
Requires existing mqtt_image_receiver.py and gemini_music.py in the same folder.
"""
import argparse
import hashlib
import json
import os
import queue
import threading
from getpass import getpass
from pathlib import Path

import gemini_music as music
from mqtt_image_receiver import Receiver, BROKER, PORT, CHUNK_TOPIC, ACK_TOPIC

ROOT = Path(__file__).resolve().parent
MELODY_TOPIC = "@msg/muse/melody"


def write_atomic(path, data):
    tmp = path.with_name(path.name + ".auto.tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def playback_packet(result, image_id):
    return {"v": 1, "image_id": image_id, "duration_ms": result["duration_ms"],
            "notes": [[n["frequency_hz"], n["duration_ms"]] for n in result["notes"]]}


class AutoComposer:
    def __init__(self, root, key, model, max_images=1, generator=None):
        self.root = Path(root)
        self.receiver = Receiver(self.root / "latest.jpg")
        self.key = key
        self.model = model
        self.max_images = max_images
        self.generate = generator or music.generate
        self.jobs = queue.Queue(maxsize=max_images)
        self.accepted = set()
        self.submitted = 0

    def accept(self, payload):
        # Called only by MQTT network thread. Receiver.accept() also returns
        # IDs for retransmissions of already completed images.
        image_id = self.receiver.accept(payload)
        if not image_id:
            return None, "partial"
        if image_id in self.accepted:
            return image_id, "duplicate"
        if self.submitted >= self.max_images:
            return image_id, "budget reached"
        # Snapshot bytes before any newer capture overwrites latest.jpg.
        data = self.receiver.latest.read_bytes()
        # Reuse previous phase's strict JPEG validation (Receiver already checked it).
        self.jobs.put_nowait((image_id, data))
        self.accepted.add(image_id)
        self.submitted += 1
        return image_id, "queued"

    def compose(self, image_id, data):
        print(f"AI_START id={image_id} model={self.model}", flush=True)
        melody, elapsed, usage = self.generate(data, self.key, self.model)
        melody = music.validate(melody)
        # Save each composition with the exact source image; immutable in normal runs.
        folder = self.root / "compositions" / image_id
        result = music.save_result(folder, data, melody, self.model, elapsed, usage)
        result["image_id"] = image_id
        assert result["image_sha256"] == hashlib.sha256(data).hexdigest()
        packet = playback_packet(result, image_id)
        packet_bytes = json.dumps(packet, separators=(",", ":")).encode("utf-8")
        result_bytes = json.dumps(result, ensure_ascii=False, indent=2).encode("utf-8")
        write_atomic(folder / "latest_playback.json", packet_bytes)
        write_atomic(folder / "latest_melody.json", result_bytes)
        # Compatibility with the existing manual generator. JSON is the final marker.
        for name in ("melody_source.jpg", "latest_melody.wav", "latest_playback.json", "latest_melody.json"):
            write_atomic(self.root / name, (folder / name).read_bytes())
        print(f"AI_OK id={image_id} title={result['title']} latency={elapsed}s "
              f"events={len(result['notes'])} duration={result['duration_ms']}ms", flush=True)
        print(f"SAVED compositions/{image_id}/; playback payload={len(packet_bytes)} bytes", flush=True)
        return packet_bytes


def main():
    import paho.mqtt.client as mqtt
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--max-images", type=int, default=1, choices=range(1, 11), metavar="1-10",
                        help="maximum Gemini attempts per process (default: 1)")
    parser.add_argument("--model", default=os.getenv("MUSE_GEMINI_MODEL", music.MODEL))
    parser.add_argument("--publish-melody", action="store_true", help="also publish compact melody to MQTT; off by default")
    args = parser.parse_args()
    print("TEST ONLY: MQTT port 1883 is unencrypted. Use non-personal objects.")
    print(f"Gemini call budget: {args.max_images}; no automatic retries.")
    client_id = input("Backend Client ID: ").strip()
    token = getpass("Backend Token: ").strip()
    key = os.getenv("GEMINI_API_KEY") or getpass("Gemini API Key: ").strip()
    if not client_id or not token or not key:
        raise SystemExit("Client ID, token and Gemini API key are required")
    auto = AutoComposer(ROOT, key, args.model, args.max_images)
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv311)
    client.username_pw_set(token)
    stop = threading.Event()

    def worker():
        while not stop.is_set():
            try:
                image_id, data = auto.jobs.get(timeout=0.25)
            except queue.Empty:
                continue
            try:
                payload = auto.compose(image_id, data)
                if args.publish_melody:
                    info = client.publish(MELODY_TOPIC, payload, qos=1, retain=False)
                    if info.rc == mqtt.MQTT_ERR_SUCCESS:
                        info.wait_for_publish(timeout=10)
                        print(f"MELODY_BROKER_ACK id={image_id} ok={info.is_published()}", flush=True)
                    else:
                        print(f"MELODY_PUBLISH_FAILED id={image_id} rc={info.rc}", flush=True)
            except Exception as exc:
                # Avoid printing SDK exceptions containing request details/secrets.
                print(f"AI_OR_OUTPUT_FAILED id={image_id} type={type(exc).__name__} "
                      f"status={getattr(exc, 'code', 'unknown')}; no automatic retry", flush=True)
                if isinstance(exc, music.MelodyValidationError):
                    print(f"MELODY_VALIDATION_FAILED id={image_id}: {exc}", flush=True)
                elif isinstance(exc, json.JSONDecodeError):
                    print(f"MELODY_JSON_FAILED id={image_id} line={exc.lineno} column={exc.colno}", flush=True)
            finally:
                auto.jobs.task_done()

    def on_connect(client, userdata, flags, reason_code, properties):
        print(f"Connection result: {reason_code}", flush=True)
        if reason_code == 0:
            client.subscribe(CHUNK_TOPIC, qos=1)

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if reason_codes and all(not code.is_failure for code in reason_codes):
            print(f"Listening on {CHUNK_TOPIC}; automatic composition ready", flush=True)
        else:
            print(f"Subscription failed: {reason_codes}", flush=True)

    def on_message(client, userdata, msg):
        if msg.topic != CHUNK_TOPIC or msg.retain:
            return
        try:
            image_id, status = auto.accept(msg.payload)
            if image_id:
                # Never wait for Gemini or PUBACK on the MQTT network thread.
                info = client.publish(ACK_TOPIC, image_id, qos=1, retain=False)
                print(f"IMAGE_ACK queued id={image_id} rc={info.rc}; AI={status}", flush=True)
        except (ValueError, TypeError, OSError, queue.Full) as exc:
            print(f"IMAGE_REJECTED: {type(exc).__name__}: {exc}", flush=True)

    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect(BROKER, PORT, 60)
    thread = threading.Thread(target=worker, name="muse-composer", daemon=True)
    thread.start()
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        print("Stopping; queued work will not be started.", flush=True)
    finally:
        stop.set()
        client.disconnect()
        # Let an in-flight generation finish writing its files if possible.
        thread.join()


if __name__ == "__main__":
    main()
