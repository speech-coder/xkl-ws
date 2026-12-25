"""Shared helpers for the xkl-ws Python tests.

Stdlib only, deliberately: pytest is not installable on this machine without
`sudo apt install python3.14-venv`, and these tests are worth having now.
They are written as unittest.TestCase, which pytest discovers and runs
unchanged once it is available (M2, when pyarrow/duckdb are needed anyway).
"""
from __future__ import annotations

import csv
import io
import subprocess
import unittest
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CHARACTERIZE = REPO / "build" / "characterize"
FIXTURES = REPO / "tests" / "fixtures"
SCREENSHOTS = Path.home() / "xkl" / "src" / "xkl_linux" / "screenshots"

# One file per container format - RIFF and the native Klatt-lineage header.
# See docs/xkl-ws-implementation.md §9.2.
WAVE_DIR = Path.home() / "xkl" / "src" / "xkl_linux" / "WAVEFORMS"
# heavens.wav (native) and heavens_standard.wav (RIFF) are one recording and live in this
# repository (tests/fixtures/waves), so CI has both containers without the xkl corpus;
# the other waveforms come from WAVE_DIR and their tests skip where it is absent.
WAVE_RIFF = FIXTURES / "waves" / "heavens_standard.wav"
WAVE_NATIVE = FIXTURES / "waves" / "heavens.wav"
WAVE_CALDO = WAVE_DIR / "xkl-caldo-ghiaccio.wav"

# Sample rates are per-file, not global: the corpus spans 10, 16 and 44.1 kHz
# (see C10). Anything frequency-bounded must use the rate of the file under
# test - caldo-ghiaccio's F5 sits at ~6.9 kHz, which is above the Nyquist of
# the 10 kHz files entirely.
SAMPLE_RATE_HZ = {
    WAVE_RIFF: 10_000,
    WAVE_NATIVE: 10_000,
    WAVE_CALDO: 16_000,
}

MAX_INDEX = 8                    # lspformant.c MAX_INDEX - forfreq[8]/foramp[8]


def nyquist_hz(wave: Path) -> int:
    return SAMPLE_RATE_HZ[wave] // 2


def ms_to_samples(ms: float, wave: Path) -> int:
    return round(ms * SAMPLE_RATE_HZ[wave] / 1000.0)


def require_characterize() -> None:
    """Skip rather than fail when the C harness has not been built."""
    if not CHARACTERIZE.exists():
        raise unittest.SkipTest(
            f"{CHARACTERIZE} not built - run: cmake --build build --target characterize"
        )


def require_wave(path: Path) -> None:
    if not path.exists():
        raise unittest.SkipTest(f"waveform not found: {path}")


def run_characterize(wave: Path, mode: str, incr: int | None = None) -> str:
    """Run the harness and return its stdout as CSV text."""
    require_characterize()
    require_wave(wave)
    cmd = [str(CHARACTERIZE), str(wave), mode]
    if incr is not None:
        cmd.append(str(incr))
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    if proc.returncode != 0:
        raise AssertionError(
            f"characterize failed ({proc.returncode}): {proc.stderr.strip()}"
        )
    return proc.stdout


@dataclass(frozen=True)
class Formant:
    """One formant estimate.

    `freq` in lspformant.c is signed: a negative value marks a *hidden*
    formant, one inferred from the derivative (a slope max/min pair of the
    same sign) rather than located as an actual spectral peak. The magnitude
    is the frequency estimate either way - see lspformant.c:137,

        forfreq[nforfreq++] = -hiddenf[nhf++];

    so consumers must take abs() to read a frequency, and may use the sign to
    tell how it was found.
    """

    t_samples: int
    n_formants: int
    index: int
    signed_freq: int
    amp: int

    @property
    def freq_hz(self) -> int:
        return abs(self.signed_freq)

    @property
    def is_hidden(self) -> bool:
        return self.signed_freq < 0


def parse_formants(text: str) -> list[Formant]:
    rows = list(csv.DictReader(io.StringIO(text)))
    return [
        Formant(
            t_samples=int(r["t_samples"]),
            n_formants=int(r["nforfreq"]),
            index=int(r["index"]),
            signed_freq=int(r["freq"]),
            amp=int(r["amp"]),
        )
        for r in rows
    ]


def group_by_frame(formants: list[Formant]) -> dict[int, list[Formant]]:
    frames: dict[int, list[Formant]] = {}
    for f in formants:
        frames.setdefault(f.t_samples, []).append(f)
    for rows in frames.values():
        rows.sort(key=lambda f: f.index)
    return frames


@dataclass(frozen=True)
class SpectralFrame:
    t_samples: int
    n_channels: int
    values: list[int]


def parse_spectra(text: str) -> list[SpectralFrame]:
    rows = list(csv.DictReader(io.StringIO(text)))
    frames: dict[int, list[tuple[int, int]]] = {}
    nchan: dict[int, int] = {}
    for r in rows:
        t = int(r["t_samples"])
        frames.setdefault(t, []).append((int(r["index"]), int(r["value"])))
        nchan[t] = int(r["noutchan"])
    out = []
    for t in sorted(frames):
        pairs = sorted(frames[t])
        out.append(
            SpectralFrame(
                t_samples=t,
                n_channels=nchan[t],
                values=[v for _, v in pairs],
            )
        )
    return out
