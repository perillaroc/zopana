"""Check the active translations, including each plural form."""
from pathlib import Path
import xml.etree.ElementTree as ET

catalogs = Path(__file__).resolve().parents[3] / "translations"
for path in sorted(catalogs.glob("zopana_*.ts")):
    count = 0
    for message in ET.parse(path).iter("message"):
        translation = message.find("translation")
        if translation is None or translation.get("type") == "unfinished":
            raise SystemExit(f"Unfinished entry in {path}: {message.findtext('source')}")
        if translation.get("type") in {"obsolete", "vanished"}:
            continue
        forms = translation.findall("numerusform") if message.get("numerus") == "yes" else [translation]
        if not forms or any(not (form.text or "").strip() for form in forms):
            raise SystemExit(f"Empty translation in {path}: {message.findtext('source')}")
        count += 1
    if not count:
        raise SystemExit(f"Empty catalog: {path}")
    print(f"PASS {path.name}: {count} active entries")
