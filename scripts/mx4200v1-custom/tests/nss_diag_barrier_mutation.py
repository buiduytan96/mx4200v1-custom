#!/usr/bin/env python3
"""Create one mutated nss_diag.h per barrier call, removing that single barrier."""
from pathlib import Path
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: nss_diag_barrier_mutation.py <nss_diag.h> <out_dir>")
src_path = Path(sys.argv[1])
out_dir = Path(sys.argv[2])
src = src_path.read_text(encoding="utf-8")
positions = []
for token in ("smp_wmb();", "smp_rmb();"):
    start = 0
    while True:
        pos = src.find(token, start)
        if pos < 0:
            break
        positions.append((pos, len(token), token))
        start = pos + len(token)
positions.sort()
if len(positions) != 4:
    raise SystemExit(f"expected 4 smp_wmb/smp_rmb call sites, got {len(positions)}")
for idx, (pos, length, token) in enumerate(positions):
    mutdir = out_dir / f"mut{idx}"
    mutdir.mkdir(parents=True, exist_ok=True)
    mut = src[:pos] + "/* barrier removed */" + src[pos + length:]
    (mutdir / "nss_diag.h").write_text(mut, encoding="utf-8", newline="\n")
    print(f"{idx} {token} offset={pos}")
