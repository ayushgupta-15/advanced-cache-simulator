#!/usr/bin/env python3
"""Generate a synthetic memory trace: strided scans, a hot working set and random accesses."""
import random
import sys

n = int(sys.argv[1]) if len(sys.argv) > 1 else 2_000_000
out = sys.argv[2] if len(sys.argv) > 2 else "traces/synthetic.trace"
rng = random.Random(7)

hot = [rng.randrange(0, 1 << 16) * 64 for _ in range(512)]   # ~32 KB hot set
stride_base, lines = 0x1000000, []
for i in range(n):
    p = rng.random()
    if p < 0.45:                       # hot working set
        addr = rng.choice(hot) + rng.randrange(0, 64)
    elif p < 0.80:                     # strided scan over a large array
        stride_base += 64
        addr = stride_base
    else:                              # random over 64 MB
        addr = 0x4000000 + rng.randrange(0, 1 << 26)
    op = "W" if rng.random() < 0.3 else "R"
    lines.append(f"{op} 0x{addr:08X}")

with open(out, "w") as f:
    f.write("# Synthetic trace: hot set + strided scan + random\n")
    f.write("\n".join(lines) + "\n")
print(f"wrote {n} accesses to {out}")
