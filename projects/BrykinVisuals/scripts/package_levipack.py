#!/usr/bin/env python3
import argparse, json, os, zipfile
p = argparse.ArgumentParser()
p.add_argument("--library", required=True)
p.add_argument("--manifest", required=True)
p.add_argument("--output", required=True)
a = p.parse_args()
with open(a.manifest, encoding="utf-8") as f:
    manifest = json.load(f)
entry = manifest.get("entry", "")
if not entry or os.path.basename(entry) != entry:
    raise SystemExit("manifest entry must be a plain library filename")
if not os.path.isfile(a.library):
    raise SystemExit(f"native library not found: {a.library}")
if os.path.basename(a.library) != entry:
    raise SystemExit(f"library name mismatch: expected {entry}, got {os.path.basename(a.library)}")
os.makedirs(os.path.dirname(os.path.abspath(a.output)), exist_ok=True)
with zipfile.ZipFile(a.output, "w", compression=zipfile.ZIP_DEFLATED) as z:
    z.write(a.manifest, "manifest.json")
    z.write(a.library, entry)
with zipfile.ZipFile(a.output) as z:
    if not {"manifest.json", entry}.issubset(set(z.namelist())):
        raise SystemExit("levipack verification failed")
print(f"Created and verified {a.output}")
