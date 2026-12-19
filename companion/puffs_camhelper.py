#!/usr/bin/env python3
"""
The cameras' heavy lifting, in its own Python (companion/.venv-faces): the bridge's Python is
too new for onnxruntime and av wheels (18 Dec). The bridge starts this once and talks to it in
JSON lines on stdin/stdout; nothing here touches the network except the camera's own WebRTC
media, and nothing leaves the Mac.

  {"id": 1, "cmd": "offer"}                                   -> {"id": 1, "sdp": "..."}
  {"id": 2, "cmd": "answer", "sdp": "...", "out": "/dir",
   "at": [0.5, 4], "after": 30}                               -> {"id": 2, "files": ["/dir/g0.jpg", ...]}
      frames at those seconds after the first picture arrives, answered at once; "after" (if
      given) is one more frame, saved later as /dir/after.jpg, then the stream is closed
  {"id": 3, "cmd": "faces", "images": [...], "folder": "..."} -> {"id": 3, "seen": [...], "stranger": false}
  {"id": 4, "cmd": "count", "image": "..."}                   -> {"id": 4, "n": 1}
  {"id": 5, "cmd": "reload"}                                   -> {"id": 5, "ok": true}

Faces: InsightFace buffalo_l (detection + ArcFace recognition), CoreML first, then CPU.
"""
from __future__ import annotations

import asyncio
import json
import sys
import threading
import time
from pathlib import Path

MATCH = 0.42   # ArcFace cosine similarity: this or more is the same person (buffalo_l)
WARMUP_S = 0.4  # the first decoded frames after a keyframe can be grey: skip this much


def reply(obj: dict) -> None:
    sys.stdout.write(json.dumps(obj) + "\n")
    sys.stdout.flush()


# ------------------------------------------------------------------ faces

class FaceIndex:
    def __init__(self):
        self.app = None
        self.known: dict[str, list] = {}   # folder -> [(name, embedding)]

    def _app(self):
        if self.app is None:
            from insightface.app import FaceAnalysis
            self.app = FaceAnalysis(name="buffalo_l", allowed_modules=["detection", "recognition"],
                                    providers=["CoreMLExecutionProvider", "CPUExecutionProvider"])
            self.app.prepare(ctx_id=0, det_size=(640, 640))
        return self.app

    def embed(self, path: str) -> list:
        import cv2
        img = cv2.imread(path)
        return [] if img is None else [f.normed_embedding for f in self._app().get(img)]

    def _load(self, folder: str) -> list:
        if folder not in self.known:
            out = []
            root = Path(folder).expanduser()
            for person in sorted(p for p in root.iterdir() if p.is_dir()) if root.is_dir() else []:
                for img in sorted(person.glob("*.jp*g")) + sorted(person.glob("*.png")):
                    out += [(person.name, e) for e in self.embed(str(img))]
            self.known[folder] = out
        return self.known[folder]

    def who(self, images: list[str], folder: str) -> dict:
        known = self._load(folder)
        seen, stranger = set(), False
        for img in images:
            for e in self.embed(img):
                best = max(((float(e @ k), n) for n, k in known), default=(0.0, ""))
                if best[0] >= MATCH:
                    seen.add(best[1])
                else:
                    stranger = True
        return {"seen": sorted(seen), "stranger": stranger, "known": len(known)}


# ------------------------------------------------------------------ the live view


def fix_candidates(sdp: str) -> str:
    """Google's answer writes its ICE candidates without a foundation ("a=candidate: 1 udp ...",
    found 18 Dec), which aiortc refuses ("Invalid candidate attribute: udp") and the live view
    stays dark. Give any such line a foundation so the component, protocol and the rest line up."""
    out = []
    for line in sdp.split("\n"):
        if line.startswith("a=candidate:"):
            bits = line[len("a=candidate:"):].split()
            if len(bits) > 1 and not bits[1].isdigit():
                line = "a=candidate:0 " + " ".join(bits) + ("\r" if line.endswith("\r") else "")
        out.append(line)
    return "\n".join(out)


class Grabber:
    def __init__(self, loop: asyncio.AbstractEventLoop):
        self.loop, self.pc = loop, None

    async def offer(self) -> str:
        from aiortc import RTCPeerConnection
        if self.pc:
            await self.pc.close()
        self.pc = pc = RTCPeerConnection()
        # Google wants audio, video and a data channel, in that order
        pc.addTransceiver("audio", direction="recvonly")
        pc.addTransceiver("video", direction="recvonly")
        pc.createDataChannel("dataSendChannel")
        self.video = asyncio.Queue()

        @pc.on("track")
        def on_track(track):
            if track.kind == "video":
                self.video_track = track

        await pc.setLocalDescription(await pc.createOffer())
        while pc.iceGatheringState != "complete":
            await asyncio.sleep(0.05)
        return pc.localDescription.sdp

    async def answer(self, sdp: str, out: str, at: list[float], after: float | None, timeout: float = 15) -> list[str]:
        from aiortc import RTCSessionDescription
        pc, self.video_track = self.pc, None
        await pc.setRemoteDescription(RTCSessionDescription(sdp=fix_candidates(sdp), type="answer"))
        t_end = time.monotonic() + timeout
        while self.video_track is None and time.monotonic() < t_end:
            await asyncio.sleep(0.05)
        if self.video_track is None:
            raise RuntimeError("no video from the camera")
        track, files, first = self.video_track, [], None
        Path(out).mkdir(parents=True, exist_ok=True, mode=0o700)
        want = sorted(at)
        while want and time.monotonic() < t_end + max(want):
            frame = await asyncio.wait_for(track.recv(), timeout=8)
            now = time.monotonic()
            first = first or now
            if now - first >= WARMUP_S + want[0]:
                p = Path(out) / f"g{len(files)}.jpg"
                save(frame, p)
                files.append(str(p))
                want.pop(0)
        if after:
            asyncio.ensure_future(self._after(pc, track, first or time.monotonic(), after, Path(out) / "after.jpg"))
        else:
            await pc.close()
        return files

    async def _after(self, pc, track, first: float, after: float, path: Path) -> None:
        try:
            while True:
                frame = await asyncio.wait_for(track.recv(), timeout=8)
                if time.monotonic() - first >= after:
                    save(frame, path)
                    break
        except Exception:
            pass
        finally:
            await pc.close()


def save(frame, path: Path) -> None:
    img = frame.to_image()   # PIL
    if img.width > 1280:
        img = img.resize((1280, round(img.height * 1280 / img.width)))
    tmp = path.with_suffix(".tmp")
    img.save(tmp, "JPEG", quality=85)
    tmp.chmod(0o600)
    tmp.replace(path)


def main() -> None:
    loop = asyncio.new_event_loop()
    threading.Thread(target=loop.run_forever, daemon=True).start()
    faces, grab = FaceIndex(), Grabber(loop)
    lock = threading.Lock()

    def handle(req: dict) -> dict:
        cmd = req.get("cmd")
        if cmd == "offer":
            return {"sdp": asyncio.run_coroutine_threadsafe(grab.offer(), loop).result(20)}
        if cmd == "answer":
            fut = asyncio.run_coroutine_threadsafe(
                grab.answer(req["sdp"], req["out"], list(req.get("at") or [0.5]), req.get("after")), loop)
            return {"files": fut.result(60)}
        if cmd == "faces":
            with lock:
                return faces.who(list(req.get("images") or []), req["folder"])
        if cmd == "count":
            with lock:
                return {"n": len(faces.embed(req["image"]))}
        if cmd == "reload":
            faces.known.clear()
            return {"ok": True}
        if cmd == "ping":
            return {"ok": True}
        return {"error": f"unknown {cmd!r}"}

    for line in sys.stdin:
        try:
            req = json.loads(line)
        except ValueError:
            continue
        try:
            out = handle(req)
        except Exception as e:   # one bad request never ends the helper
            out = {"error": f"{type(e).__name__}: {e}"[:300]}
        reply({"id": req.get("id"), **out})


if __name__ == "__main__":
    main()
