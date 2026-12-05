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
