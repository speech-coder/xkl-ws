#!/usr/bin/env python3
"""Regenerate the sizing tables in docs/xkl-ws-implementation.md §1.4-§1.6, §7.

These tables get re-derived every time the canonical rate or n_fft changes, and
hand arithmetic has been wrong at least once. Run this instead:

    python3 tests/sizing-model.py [--rate 10000] [--nfft 512]

Sizes use decimal KB/MB/GB (1 KB = 1000 B), matching the docs.
"""
import argparse

p = argparse.ArgumentParser()
p.add_argument("--rate", type=int, default=10_000, help="canonical sample rate, Hz")
p.add_argument("--nfft", type=int, default=512, help="FFT size")
p.add_argument("--mel", type=int, default=40, help="mel filterbank channels")
p.add_argument("--lpc-order", type=int, default=14)
args = p.parse_args()

KB = 1000
SR, BINS = args.rate, args.nfft // 2 + 1
F32 = 4

# frames/second is set by hop in ms, NOT by sample rate - only wave.pcm scales
# with the canonical rate.
layers = {
    "wave.pcm":         SR * F32,
    "spec.stft.wb f32": 1000 * BINS * F32,            # 1 ms hop
    "spec.stft.nb f32":  200 * BINS * F32,            # 5 ms hop
    f"fbank.mel ({args.mel})":   100 * args.mel * F32,  # 10 ms hop
    f"lpc.coef ({args.lpc_order})": 100 * (args.lpc_order + 1) * F32,
    "formants":          100 * 4 * F32,
    "f0":                100 * F32,
    "energy":            100 * F32,
    "zcr":               100 * F32,
    "tier.*":            100,
}

print(f"canonical {SR} Hz, n_fft {args.nfft} -> {BINS} bins "
      f"({SR/args.nfft:.1f} Hz resolution)\n")
print(f"{'layer':22} {'KB/s':>9} {'per 10 s':>11}")
for name, per_s in layers.items():
    per10 = per_s * 10
    unit = f"{per10/KB:.0f} KB" if per10 < KB * KB else f"{per10/KB/KB:.1f} MB"
    print(f"{name:22} {per_s/KB:9.1f} {unit:>11}")

total = sum(layers.values())
print(f"{'TOTAL f32':22} {total/KB:9.1f} {total*10/KB/KB:8.1f} MB")

wb_u8, nb_u8 = 1000 * BINS, 200 * BINS
total_u8 = total - layers["spec.stft.wb f32"] - layers["spec.stft.nb f32"] + wb_u8 + nb_u8
spec_share = (layers["spec.stft.wb f32"] + layers["spec.stft.nb f32"]) / total

print(f"\nquantized (u8_db): wb {wb_u8*10/KB/KB:.1f} MB/10s, "
      f"nb {nb_u8*10/KB/KB:.1f} MB/10s, file total {total_u8*10/KB/KB:.1f} MB/10s")
print(f"spectrograms are {spec_share*100:.0f}% of the f32 file")

no_spec = total_u8 - wb_u8 - nb_u8
print(f"\ncorpus (quantized), per 10 s utterance: "
      f"{total_u8*10/KB/KB:.1f} MB full, {no_spec*10/KB/KB:.2f} MB without spec.*")
for n in (1_000, 10_000):
    print(f"  {n:>6} x 10 s: {n*total_u8*10/1e9:6.1f} GB full | "
          f"{n*no_spec*10/1e9:5.2f} GB without spec.*")

for frames in (128, 256):
    print(f"\nchunk of {frames} frames = {frames*BINS/KB:.0f} KB u8; "
          f"10 s wideband = {10_000/frames:.0f} rows")
print(f"90 min wideband u8 = {wb_u8*5400/1e9:.1f} GB")
