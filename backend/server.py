from pathlib import Path
from io import BytesIO
from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import Response
from PIL import Image, UnidentifiedImageError

app = FastAPI(title="MUSE Camera Backend")
ROOT = Path(__file__).resolve().parent
LATEST = ROOT / "latest.jpg"
MAX_BYTES = 256 * 1024

@app.get("/health")
def health():
    return {"status": "ok", "service": "MUSE"}

@app.post("/upload")
async def upload(request: Request):
    if request.headers.get("content-type", "").split(";")[0].strip().lower() != "image/jpeg":
        raise HTTPException(415, "Expected image/jpeg")
    image = bytearray()
    async for chunk in request.stream():
        if len(image) + len(chunk) > MAX_BYTES:
            raise HTTPException(413, "Image too large")
        image.extend(chunk)
    try:
        with Image.open(BytesIO(image)) as decoded:
            if decoded.format != "JPEG" or decoded.size != (320, 240):
                raise HTTPException(400, "Expected a 320x240 JPEG")
            decoded.load()
    except (UnidentifiedImageError, OSError, ValueError, Image.DecompressionBombError):
        raise HTTPException(400, "Invalid JPEG")
    tmp = LATEST.with_suffix(".tmp")
    tmp.write_bytes(image)
    tmp.replace(LATEST)
    return {"status": "ok", "bytes": len(image), "width": 320, "height": 240}

@app.get("/latest.jpg")
def latest():
    try:
        data = LATEST.read_bytes()
    except FileNotFoundError:
        raise HTTPException(404, "No image received yet")
    return Response(data, media_type="image/jpeg", headers={"Cache-Control": "no-store"})


# MUSE Web API. Reads completed compositions, never invokes Gemini.
import json
import hashlib
import re
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles

WEB = ROOT.parent / "web"
COMPOSITIONS = ROOT / "compositions"
ID_PATTERN = re.compile(r"[0-9a-fA-F]{16}")
ASSETS = {"image": ("melody_source.jpg", "image/jpeg"),
          "audio": ("latest_melody.wav", "audio/wav")}


def read_composition(folder):
    if not ID_PATTERN.fullmatch(folder.name) or folder.is_symlink():
        return None
    try:
        data = json.loads((folder / "latest_melody.json").read_text(encoding="utf-8"))
        if data.get("image_id") != folder.name or not isinstance(data.get("notes"), list):
            return None
        for name, _ in ASSETS.values():
            if not (folder / name).is_file():
                return None
        return {**data, "image_url": f"/api/compositions/{folder.name}/image",
                "audio_url": f"/api/compositions/{folder.name}/audio"}
    except (OSError, ValueError, TypeError, AttributeError):
        return None


def compositions():
    if not COMPOSITIONS.is_dir():
        return []
    records = [read_composition(p) for p in COMPOSITIONS.iterdir() if p.is_dir()]
    return sorted((r for r in records if r), key=lambda r: str(r.get("created_at", "")), reverse=True)


@app.get("/api/dashboard")
def dashboard():
    records = compositions()
    try:
        image_hash = hashlib.sha256(LATEST.read_bytes()).hexdigest()
    except OSError:
        image_hash = None
    latest = records[0] if records else None
    matches = next((r for r in records if r.get("image_sha256") == image_hash), None) if image_hash else None
    return {"latest_capture": {"sha256": image_hash, "url": f"/latest.jpg?v={image_hash}"} if image_hash else None,
            "latest_composition": latest, "matching_composition_id": matches["image_id"] if matches else None,
            "gallery": [{k: r.get(k) for k in ("image_id", "title", "mood", "key", "bpm", "duration_ms", "created_at", "image_url")} for r in records]}


@app.get("/api/compositions/{image_id}")
def composition(image_id: str):
    if not ID_PATTERN.fullmatch(image_id):
        raise HTTPException(404, "Composition not found")
    result = read_composition(COMPOSITIONS / image_id)
    if result is None:
        raise HTTPException(404, "Composition not found")
    return result


@app.get("/api/compositions/{image_id}/{kind}")
def composition_asset(image_id: str, kind: str):
    if not ID_PATTERN.fullmatch(image_id) or kind not in ASSETS:
        raise HTTPException(404, "Asset not found")
    folder = COMPOSITIONS / image_id
    if read_composition(folder) is None:
        raise HTTPException(404, "Asset not found")
    name, media_type = ASSETS[kind]
    return FileResponse(folder / name, media_type=media_type)


@app.get("/", include_in_schema=False)
def studio():
    if not (WEB / "index.html").is_file():
        raise HTTPException(404, "Install the MUSE web directory")
    return FileResponse(WEB / "index.html", headers={"Cache-Control": "no-store"})

if WEB.is_dir():
    app.mount("/studio", StaticFiles(directory=WEB), name="studio")
