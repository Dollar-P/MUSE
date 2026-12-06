"""MUSE interactive studio: receive images, preview locally, compose only after approval."""
import argparse
import hashlib
import json
import os
import queue
import secrets
import time
import threading
from getpass import getpass
from pathlib import Path

import gemini_music as music
from mqtt_image_receiver import Receiver, BROKER, PORT, CHUNK_TOPIC, ACK_TOPIC

ROOT = Path(__file__).resolve().parent
MELODY_TOPIC = "@msg/muse/melody"
REVIEW_SECONDS = 60


class ReviewError(ValueError):
    pass


def write_atomic(path, data):
    tmp = path.with_name(path.name + ".auto.tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def playback_packet(result, image_id):
    return {"v": 1, "image_id": image_id, "duration_ms": result["duration_ms"],
            "notes": [[n["frequency_hz"], n["duration_ms"]] for n in result["notes"]]}


class AutoComposer:
    def __init__(self, root, key, model, max_images=1, generator=None, cancel=None):
        self.root = Path(root)
        self.receiver = Receiver(self.root / "latest.jpg")
        self.key = key
        self.model = model
        self.max_images = max_images
        self.generate = generator or music.generate
        self.cancel = cancel or (lambda image_id: None)
        self.jobs = queue.Queue(maxsize=1)
        self.lock = threading.RLock()
        self.capture = None
        self.active = False
        self.submitted = 0

    def _cancel(self, image_id):
        try:
            self.cancel(image_id)
        except Exception as exc:
            print(f"CANCEL_FAILED id={image_id} type={type(exc).__name__}", flush=True)

    def _expire_locked(self):
        cap = self.capture
        if cap and cap["state"] == "awaiting_confirmation" and time.monotonic() >= cap["deadline"]:
            cap["state"] = "expired"
            self._cancel(cap["image_id"])

    def accept(self, payload):
        # MQTT thread only; new_image is set only after a newly validated transfer.
        image_id = self.receiver.accept(payload)
        if not image_id:
            return None, "partial"
        data = self.receiver.new_image
        if data is None:
            return image_id, "duplicate"
        with self.lock:
            self._expire_locked()
            if self.capture and self.capture["state"] == "awaiting_confirmation":
                self._cancel(self.capture["image_id"])
            state = "awaiting_confirmation" if self.submitted < self.max_images else "budget_reached"
            self.capture = {"image_id": image_id, "review_id": secrets.token_hex(16),
                            "sha256": hashlib.sha256(data).hexdigest(), "data": data,
                            "deadline": time.monotonic() + REVIEW_SECONDS, "state": state}
            # Never queue or call Gemini on receipt. ACK is still sent by MQTT callback.
            return image_id, state

    def snapshot(self):
        with self.lock:
            self._expire_locked()
            cap = self.capture
            if not cap:
                return None
            return {**{k: cap[k] for k in ("image_id", "review_id", "sha256", "state")},
                    "url": f"/api/captures/{cap['review_id']}/image",
                    "remaining_seconds": max(0, int(cap["deadline"] - time.monotonic() + .999)),
                    "remaining_attempts": self.max_images - self.submitted,
                    "busy": self.active,
                    "delivery": cap.get("delivery")}

    def image(self, review_id):
        with self.lock:
            if not self.capture or self.capture["review_id"] != review_id:
                raise ReviewError("Capture changed; review the latest image")
            return self.capture["data"]

    def decide(self, review_id, sha256, confirm):
        with self.lock:
            self._expire_locked()
            cap = self.capture
            if not cap or cap["review_id"] != review_id or cap["sha256"] != sha256:
                raise ReviewError("Capture changed; review the latest image")
            if cap["state"] != "awaiting_confirmation":
                raise ReviewError("This capture is no longer awaiting confirmation")
            if not confirm:
                cap["state"] = "discarded"
                self._cancel(cap["image_id"])
                return self.snapshot()
            if self.active:
                raise ReviewError("Previous generation is still running")
            if self.submitted >= self.max_images:
                raise ReviewError("Gemini attempt budget reached")
            # Lock makes repeated/concurrent clicks atomic. Worker receives exact preview bytes.
            self.jobs.put_nowait((cap["review_id"], cap["image_id"], cap["data"]))
            self.active = True
            self.submitted += 1
            cap["state"] = "generating"
            return self.snapshot()

    def finish(self, review_id, state, delivery=None):
        with self.lock:
            self.active = False
            if self.capture and self.capture["review_id"] == review_id:
                self.capture["state"] = state
                self.capture["delivery"] = delivery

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
    parser.add_argument("--port", type=int, default=8000, help="local web studio port")
    args = parser.parse_args()
    print("TEST ONLY: MQTT port 1883 is unencrypted. Use non-personal objects.")
    print(f"Gemini call budget: {args.max_images}; requires web confirmation; no automatic retries.")
    client_id = input("Backend Client ID: ").strip()
    token = getpass("Backend Token: ").strip()
    key = os.getenv("GEMINI_API_KEY") or getpass("Gemini API Key: ").strip()
    if not client_id or not token or not key:
        raise SystemExit("Client ID, token and Gemini API key are required")
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv311)
    client.username_pw_set(token)
    stop = threading.Event()

    def cancel(image_id):
        payload = json.dumps({"v": 1, "image_id": image_id, "action": "cancel"}, separators=(",", ":"))
        info = client.publish(MELODY_TOPIC, payload, qos=1, retain=False)
        print(f"CANCEL_QUEUED id={image_id} rc={info.rc}", flush=True)

    auto = AutoComposer(ROOT, key, args.model, args.max_images, cancel=cancel)

    def worker():
        while not stop.is_set():
            auto.snapshot()  # expire abandoned reviews even without an open browser
            try:
                review_id, image_id, data = auto.jobs.get(timeout=0.25)
            except queue.Empty:
                continue
            try:
                payload = auto.compose(image_id, data)
                delivery = "browser_only"
                if args.publish_melody:
                    delivery = "publish_failed"
                    try:
                        info = client.publish(MELODY_TOPIC, payload, qos=1, retain=False)
                        if info.rc == mqtt.MQTT_ERR_SUCCESS:
                            info.wait_for_publish(timeout=10)
                            if info.is_published():
                                delivery = "broker_ack"
                    except Exception as exc:
                        print(f"MELODY_PUBLISH_FAILED id={image_id} type={type(exc).__name__}", flush=True)
                    print(f"MELODY_DELIVERY id={image_id} state={delivery}", flush=True)
                if delivery != "broker_ack":
                    auto._cancel(image_id)
                auto.finish(review_id, "completed", delivery)
            except Exception as exc:
                print(f"AI_OR_OUTPUT_FAILED id={image_id} type={type(exc).__name__}; no automatic retry", flush=True)
                if isinstance(exc, music.MelodyValidationError):
                    print(f"MELODY_VALIDATION_FAILED id={image_id}: {exc}", flush=True)
                auto._cancel(image_id)
                auto.finish(review_id, "failed")
            finally:
                auto.jobs.task_done()

    def on_connect(client, userdata, flags, reason_code, properties):
        print(f"Connection result: {reason_code}", flush=True)
        if reason_code == 0:
            client.subscribe(CHUNK_TOPIC, qos=1)

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if reason_codes and all(not code.is_failure for code in reason_codes):
            print(f"Listening on {CHUNK_TOPIC}; web confirmation required", flush=True)
        else:
            print(f"Subscription failed: {reason_codes}", flush=True)

    def on_message(client, userdata, msg):
        if msg.topic != CHUNK_TOPIC or msg.retain:
            return
        try:
            image_id, status = auto.accept(msg.payload)
            if image_id:
                info = client.publish(ACK_TOPIC, image_id, qos=1, retain=False)
                print(f"IMAGE_ACK queued id={image_id} rc={info.rc}; AI={status}", flush=True)
                if status == "budget_reached":
                    auto._cancel(image_id)
        except (ValueError, TypeError, OSError, queue.Full) as exc:
            print(f"IMAGE_REJECTED: {type(exc).__name__}: {exc}", flush=True)

    import uvicorn
    from server import app
    from starlette.middleware.trustedhost import TrustedHostMiddleware
    app.add_middleware(TrustedHostMiddleware, allowed_hosts=["127.0.0.1", "localhost"])
    app.state.composer = auto
    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect(BROKER, PORT, 60)
    client.loop_start()
    thread = threading.Thread(target=worker, name="muse-composer", daemon=True)
    thread.start()
    try:
        print(f"Open http://127.0.0.1:{args.port}/ to review images.", flush=True)
        uvicorn.run(app, host="127.0.0.1", port=args.port, workers=1,access_log=False)
    finally:
        stop.set()
        thread.join()
        client.disconnect()
        client.loop_stop()


if __name__ == "__main__":
    main()
