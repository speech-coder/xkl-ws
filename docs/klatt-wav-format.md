# The Klatt-native `.wav` format

A specification of the waveform container used by the Klatt-lineage speech
tools (`xkl`, `lspecto`, `klrecord`, `klplay`, and the `kl2*`/`*2kl`
converters). It shares the `.wav` extension with Microsoft RIFF and is not
related to it.

**Why this document exists.** The format is not documented anywhere public. Its
only normative description is the code that reads it — `readWavHeader()` and
`writeWavHeader()` in `legacy/common/wavio.c`, inherited from the MIT Speech
Communication Group's tooling of the late 1980s. Anyone reading these files
today is reverse-engineering a C function. This is that reading, written down,
checked against every such file available (§7) and pinned by tests (§9).

Where this document and `wavio.c` disagree, **`wavio.c` is right** and this
document has a bug. It is the format's definition, not a description of it.

Scope: C17 records that the format is legacy and supported. New material should
be written as RIFF.

---

## 1. Identification

**The format has no magic number.** It cannot be positively identified. A
reader distinguishes it by elimination, which is what `getWavWaveform()`
(`wavio.c:99`) does and what `ProbeContainer()` in `src/io/audio_decode.cpp`
reproduces:

| First four bytes | Container |
|---|---|
| `RIFF` | Microsoft RIFF/WAVE |
| `FORM` | AIFF |
| *anything else* | **Klatt-native** |

A consequence worth stating plainly: **any file that is not RIFF or AIFF is
assumed to be this format**, and a corrupt or unrelated file will be parsed as
one. Errors surface as implausible field values, not as a failed match. §6.4
covers the checks that catch this.

## 2. Byte layout

All integers are **32-bit signed, little-endian** on every currently supported
target (§5). Sizes in bytes.

### Common prefix — all versions

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 4 | `usecSamples` | Whole microseconds between samples. See §3.1. |
| 4 | 4 | `numSamples` | Number of 16-bit samples that follow. Authoritative — see §3.3. |
| 8 | 4 | `version` | Format version. See §3.2. |

### Version-dependent remainder

| Version | Offset 12 | Padding | **Total header** |
|---|---|---|---|
| 0 (and any unrecognised value) | — | 242 × 2 = 484 bytes of zeros | **496** |
| 1 | — | 250 × 2 = 500 bytes of zeros | **512** |
| 2 | 4 bytes: `sampleRate` in Hz | 248 × 2 = 496 bytes of zeros | **512** |

Sample data begins immediately after the header.

The padding is **all zeros** in every file examined (§7); it carries no
metadata. `writeWavHeader()` writes 124 zero ints explicitly, and its comment
names the intent: *"put zeros in remainder of header (512 bytes total, 128 ints
- 4)"*.

## 3. Fields

### 3.1 Sampling rate — and why version 2 exists

Version 0 and 1 carry the rate only as a **whole number of microseconds
between samples**, so the rate is derived:

```
rate = 1000000 / usecSamples
```

**That division is lossy, and the loss is not always small.** Any rate whose
period is not a whole number of microseconds cannot be represented. Two
examples, both real:

| Rate | True period | Stored | Derived rate | Error |
|---|---|---|---|---|
| 16000 Hz | 62.5 µs | 62 | 16129 | +0.8 % |
| 44100 Hz | 22.68 µs | 22 | 45454 | **+3.1 %** |

The 16 kHz case is named in `writeWavHeader()`'s own comment: *"put in due to
bug in integer representation of usec: 16000Hz = 62.5 usec"*. The 44.1 kHz case
is not hypothetical either — `LDN_ettodi_kl.wav` is exactly it (§7).

**Version 2 exists to fix this** by storing the rate outright at offset 12.
When present, that field **wins**; the microsecond period is then redundant and
should be ignored.

A reader that derives the rate from `usecSamples` on a version-2 file will be
3 % out on 44.1 kHz material. Since every frequency the analysis reports scales
with the sampling rate, that is a 3 % error in every formant — around 80 Hz at
F3 — which is large enough to change a vowel's identity and small enough to
look plausible.

### 3.2 The version field

`writeWavHeader()` **always writes 2** (`WAVE_VERSION`). Versions 0 and 1 are
historical, produced by earlier tools.

`readWavHeader()` recognises `1` and `2`. **Any other value falls through to
the version-0 layout** — a 496-byte header. This is not defensive coding added
later; it is the `else` branch of the original function, and it is load-bearing:

`heavens.wav` has a version field of **65536** (`0x00010000`, bytes
`00 00 01 00`). It is not 0, 1 or 2. It reads correctly as version 0 — its
samples are byte-for-byte identical to `heavens_standard.wav`, the same
recording in RIFF (§7) — so the 496-byte interpretation is right for it.

Why the field holds 65536 is **unknown**. It has the shape of a `1` written
two bytes late, but that is a guess and nothing in the available sources
confirms it. What matters practically is that a reader handling only 0, 1 and 2
as *documented* values, and rejecting the rest, would fail on a real file that
parses perfectly.

### 3.3 Sample count versus file length

`numSamples` is **authoritative**. `readWav()` reads exactly that many samples
and ignores anything after them.

**The file may be longer than its header declares.** `heavens.wav` holds 22504
samples after its 496-byte header and declares 22500 — four trailing samples
that the original tools never read and no analysis has ever seen.

So the naive conversion — *strip the header, keep the rest* — is wrong. It
yields a signal four samples longer than the one the format describes. Every
other native file examined has no such excess (§7), which is precisely what
makes this trap easy to miss: it is invisible in five files out of six.

The corresponding rule in RIFF is the same in shape: the `data` chunk's own
size field is authoritative, and a RIFF file may carry further chunks after
`data`. **In neither format is the file length the sample count.** The
difference is that RIFF's structure is self-describing and standardised, while
here the declared count is the only structure there is.

## 4. Sample data

16-bit signed PCM, one channel, little-endian, immediately after the header.
No interleaving, no compression, no per-sample framing.

Full scale for **display** is not 32767: `xkl` shows amplitudes as
`value / 32767.0 * 9997.56` (`help.h:37`), which is why its waveform axis reads
6000 rather than 19660. That is a presentation convention of the application,
not a property of the stored data.

## 5. Byte order

Little-endian, in practice always.

`wavio.c` takes a `swap` flag on every entry point and defines `SWAP` as 1 only
`#ifdef sgi` — big-endian MIPS. Every current caller passes 0:
`src/io/audio_decode.cpp` and `tests/characterize.c` both do. No big-endian
file is available to test against, so **byte-swapped reading is untested here**
and should be treated as unverified rather than supported.

## 6. Reading algorithm

Normative because it is what `readWavHeader()` does.

```
1. Read 4 bytes. If "RIFF" -> RIFF reader. If "FORM" -> AIFF reader.
   Otherwise continue; this is a Klatt-native file.

2. Read three int32 LE: usecSamples, numSamples, version.

3. Select the layout:
     version == 1              -> header 512, rate = 1000000 / usecSamples
     version == 2              -> read int32 rate at offset 12
                                  header 512, rate = that field
     anything else             -> header 496, rate = 1000000 / usecSamples

4. Seek to `header`. Read exactly numSamples int16 LE.
   Ignore any bytes beyond that point.
```

### 6.4 Validation a reader should apply

The format's lack of a magic number means a wrong guess produces numbers rather
than a failure. Worth checking:

- `usecSamples > 0` — otherwise the rate division is undefined.
- `numSamples > 0`.
- The file is at least `header + numSamples * 2` bytes. **Fewer samples than
  declared is a truncated or misidentified file**; more is the ordinary case in
  §3.3.
- A derived rate that is not a plausible audio rate suggests the file is not
  this format at all.

## 7. The evidence

Every non-RIFF file in `xkl/src/xkl_linux/WAVEFORMS`, surveyed directly:

| File | Version | µs | Derived | Explicit | Declared | On disk | Excess |
|---|---|---|---|---|---|---|---|
| `LDN_100_v1_10_kHz_kl.wav` | 2 | 100 | 10000 | 10000 | 29022 | 29022 | 0 |
| `LDN_1_v1_10_kHz_kl.wav` | 2 | 100 | 10000 | 10000 | 33707 | 33707 | 0 |
| `LDN_ettodi_kl.wav` | 2 | 22 | 45454 | **44100** | 17719 | 17719 | 0 |
| `il_fato_ancora_10kHz_kl.wav` | 2 | 100 | 10000 | 10000 | 25635 | 25635 | 0 |
| `il_fatto_ancora_10kHz_kl.wav` | 2 | 100 | 10000 | 10000 | 30279 | 30279 | 0 |
| `heavens.wav` | **65536** | 100 | 10000 | *(none)* | 22500 | **22504** | **4** |

Two of the format's traps appear exactly once each in six files, in different
files. Neither would have been found by testing the common case.

**The strongest available check needs no reading of `wavio.c` at all.**
`heavens.wav` and `heavens_standard.wav` are the same recording in the two
containers. Decoded through `POST /audio`, both return the same digest:

```
X-Xkl-Pcm-Sha256: 93d6b5573fb1e1c2e39737e6fbaf765e7077d7ab8b808a0638ef8e18ec8baf1c
```

A wrong header size, a wrong byte order, or an off-by-one sample count each
break that immediately, and it compares against a file the original toolchain
wrote rather than against this document's own reasoning.

## 8. Writing

`writeWavHeader()` always emits **version 2**, 512 bytes: the four int32s then
124 zero ints. `usecSamples` is written as `(int)(1000000.0 / rate)` — lossy,
per §3.1 — and the explicit rate alongside it.

Per C17, new material should be RIFF. This section describes what the legacy
writer does, for reading files it produced.

## 9. What is tested

| Claim | Test |
|---|---|
| Both containers hold the same signal | `tests/python/test_audio_containers.py::test_both_yield_the_same_samples` |
| The two are recognised as *different* containers | `…::test_the_two_containers_are_recognised_as_different` |
| Declared count wins over file length (§3.3) | `…::test_the_declared_count_wins_over_the_file_length` |
| Explicit rate wins over the µs period (§3.1) | `tests/python/test_klatt_format.py::test_version_2_rate_beats_the_period` |
| Unrecognised version reads as version 0 (§3.2) | `…::test_unknown_version_reads_as_version_zero` |
| Header sizes per version (§2) | `…::test_header_sizes` |
| Padding carries nothing (§2) | `…::test_padding_is_zero` |
| Served samples match the analysis manifest | `test_audio_containers.py::test_the_manifest_agrees_with_what_was_served` |

## 10. Open questions

- **Why `heavens.wav`'s version field is 65536.** Its data is correct under the
  version-0 layout, so the value is a curiosity rather than a defect — but its
  origin is unexplained, and no other file exhibits it.
- **Version 1 in the wild.** No version-1 file is available. The 512-byte
  layout comes from `readWavHeader()` and is untested against a real file.
- **Big-endian files.** None available; the `swap` path is unverified (§5).
- **Whether any writer other than `writeWavHeader()` produced these files.**
  The 65536 version field and the four trailing samples in `heavens.wav`
  suggest at least one other tool wrote at least one of them.
