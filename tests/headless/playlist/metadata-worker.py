"""Check the application's pipe protocol with a tagged local clip and a missing file."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as temp:
    clip = Path(temp) / "未播放 第02集.mp4"
    subprocess.run([
        "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "lavfi",
        "-i", "color=size=960x540:rate=25:duration=2", "-c:v", "libx264", "-threads", "2",
        "-metadata", "title=测试媒体标题", str(clip),
    ], check=True)
    requests = ({"path": str(path), "media": True} for path in (clip, clip.with_name("missing.mp4")))
    payload = "".join(json.dumps(req, ensure_ascii=False) + "\n" for req in requests)
    worker = subprocess.run([sys.argv[1], "--playlist-metadata-worker"], input=payload.encode(),
                            stdout=subprocess.PIPE, timeout=15, check=True)
    first, missing = (json.loads(line)["media"] for line in worker.stdout.splitlines())
    if not (first["read"] and first["title"] == "测试媒体标题" and first["width"] == 960
            and first["height"] == 540 and first["duration"] > 0 and not missing["read"]):
        raise SystemExit(f"Unexpected worker response: {first!r}, {missing!r}")
