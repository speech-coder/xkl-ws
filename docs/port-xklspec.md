# Porting `xklspec.c`'s analysis into `libxkl-core`

**Status:** staged, not started. Sources are in `legacy/xkl/`; nothing compiles
them yet. This document holds every measurement already taken so the work can
start without re-deriving anything.

**Why:** reverses **C5**. See `legacy/xkl/PROVENANCE.md` for the full argument;
the short version is that `lspecto/` cannot produce the smoothed (`CRIT_BAND`)
spectrum at all, and that is the representation every golden reading comes
from.

---

## 1. What to port

Nine functions in `xklspec.c`, **all measured to contain zero X11 references**:

| function | lines | span | notes |
|---|---:|---|---|
| `dft` | 175 | 1206–1381 | |
| `quickspec` | 219 | 1382–**1600** | the dispatcher; has the `CRIT_BAND` branch |
| `makefbank` | 138 | **1609–1746** | **was hidden inside the old `quickspec` span** — see §3 |
| `mkwnd` | 62 | 1797–1859 | window construction |
| ~~`spatfilt`~~ | ~~26~~ | ~~1860–1886~~ | **dead code** — inside the block comment 1852–1876 |
| `mgtodb` | 50 | 1887–1937 | note the extra `usergainoffset` arg (§4) |
| `tilt` | 95 | 1938–2033 | |
| `getform` | 126 | 2034–2160 | |
| `testhidden` | 95 | 2161–2256 | hidden-formant detection |
| `zap_insig_peak` | 48 | 2257–2305 | |
| **total** | **1,026** | | |

Both corrections were found by compiling the extraction, not by reading. The
`quickspec` span originally read 1382–1756; `}/* end quickspec */` is at 1600,
and the remainder of that range is `makefbank`. `spatfilt` extracted as `/c:`
and `c:` markers ending in `}end spatfilt` plus a comment terminator — the
idiom for code commented out with its inner comments defanged.

**Do not port** (X11/Motif, or I/O): `spectrum_pixmap`, `draw_spectrum`,
`wave_pixmap`, `printfilters`, `sc_toplabel`, `ps_toplabel`, `printwav`,
`printspectrum`, `fourspectra`, `readspectrum`, `writespectrum`, `getavg`,
`stepleft`/`stepright`/`zoomin`/`zoomout`, `new_spectrum`, `dofltr`, `savdft`,
`copysav`.

## 2. The context struct

`XSPECTRO` (`xspec_util.h:165–435`) has **132 member lines, 5 of them
X11-typed** (`XImage *xim`, `Widget fbw_text`, `Widget draww[4]`,
`Widget *buttons[6]`, `Widget toplevel[4]/mainw[4]/menu_bar[4]`).

The nine functions above touch **35 fields, none of them X11** (this said 39;
corrected when the struct was built — see the note after the list):

```
ampdmax  ampdmin  attenpersamp  denergy  dfltr  dftmag  fltr  foramp  forfreq
hamm  hftot  hiddena  hiddenf  lenfltr  logoffset  nbw  ncdmax  ncdmin  nchan
nforfreq  nfr  nmax_in_d  nsdftmag  nstart  ntot  oldsizwin  oldwintype
params  pweight  sizcbskirt  sizfft  sizwin  spers  type_spec  valleyamp
wavename  initskrt  cbskrt  savsizwin
```

Three that looked like exceptions and are not:

- `fbw_text` (a `Widget`) is referenced only at line **1787**, inside
  `printfilters`, which is on the do-not-port list.
- `halfwin` at line 1820 is **inside a comment**.
- `initskrt` (1617) and `cbskrt` are internal to the filter-bank code.

**Correction, measured while writing the struct.** Re-extracting every
`spectro->` reference from the nine spans with block comments stripped gives
**35**, not 39. The list above is a *superset* — nothing referenced is missing
from it, which is the safe direction — but four names do not belong:

| Name | Why not |
|---|---|
| `initskrt` | line 1617 is **inside a `/* */` block** spanning 1614-1626, whose own comment reads *"put this in main, just do it once at startup"*. Same class as `halfwin`, caught there and missed here. |
| `cbskrt` | that same commented block references bare `cbskrt[np]`, not `spectro->cbskrt`. It is in the struct regardless — `xkl_makefbank` needs it. |
| `wavename` | only at 380, 408, 464, 1765, 2805 — all outside the nine spans (1765 is inside `printfilters`). Dropped from the struct. |
| `savsizwin` | only at 378, 405, 462, 856, 2720, all outside the spans. **Kept**, because it shares the original declaration line `int sizwin,savsizwin;` and §2's whole point is that declarations stay verbatim. |

Same reasoning keeps `valleyfreq` and `lensavfltr`, which likewise ride on
shared declaration lines with fields that *are* referenced.

Upstream's intent for `initskrt` — *do it once at startup* — is exactly what
`xkl_spectro_init()` now does, so the commented-out block and the port agree.

**Recommended approach — no edits to the function bodies at all.** Define a
numeric-only struct with exactly these fields *under the same name*:

```c
/* legacy/xkl/xklspec_types.h */
typedef struct XSPECTRO { ... 35 fields, original declarations ... } XSPECTRO;
```

**Status: written.** `legacy/xkl/xklspec_types.h` carries all 35, plus the eight
filter-bank config fields §3.1 identified as missing, plus the nine memoisation
fields and `err_filter`. A mechanical check — every `spectro->` reference in the
nine spans, diffed against the struct's declared fields — reports **nothing
missing**.

`sizeof(XSPECTRO)` is **598,928 bytes (585 KB)**, 512 KB of which is
`pweight[NPMAX]`. Allocate it; never put one on the stack. At one context per
concurrent request this is the figure that decides whether the scratch buffers
eventually move out of the context — not a problem at M2 concurrency, worth
re-checking before M6's load test.

Then the extracted functions compile **byte-identical to the original**, which
keeps the provenance claim honest and makes any future diff against upstream
meaningful. Array sizes come from `xspec_util.h`: `NFMAX 257`, `NPMAX 256000`,
`hamm[4096]`, `dftmag[8448]`, `nfr[4096]`, `forfreq[16]`, `foramp[16]`,
`dfltr[257]`, and the 8-element `hiddenf`/`hiddena`/`ncdmax`/`ncdmin`/
`ampdmax`/`ampdmin`/`valleyamp`.

## 3. `makefbank` — it was in this tree all along

*Two earlier drafts of this section were wrong. The first said `makefbank` was
missing and sent the reader to `legacy/xkl/xspec_util.c`. The second said it
existed only in `lspecto/` with a pre-refactor signature, and specified a port.
Neither is true.*

```
legacy/xkl/xklspec.c:1609    void makefbank(XSPECTRO *spectro) {
legacy/xkl/xklspec.c:1607    /* used to take type_spec as a parameter */
```

It is here, it already takes the context struct, and its own comment records
the refactor. **No port is required** — it extracts verbatim with the other
eight functions.

**Why it was missed, twice.** §1's span table gave `quickspec` 1382–1756.
`quickspec` actually ends at 1600, so `makefbank` sat *inside* another
function's declared span and never appeared as a function of its own. A
`grep -n makefbank | head -20` then truncated exactly at the line before the
definition, and `xspec_util.c` was checked and (correctly) came back empty,
which looked like confirmation. Two independent errors pointing the same way.

The lesson worth keeping: **the span table was an input, not a measurement.**
Compiling the extraction found both mistakes in one pass, which is what §5
step 4 is for — run it earlier rather than treating §1 as settled.

### How this tree's `makefbank` differs from `lspecto`'s

| | `lspecto/lspfbank.c:78` | `xkl/xklspec.c:1609` |
|---|---|---|
| Signature | `void makefbank(int type_of_filters)` | `void makefbank(XSPECTRO *spectro)` |
| Configuration | nine `extern` globals | `params[F1,F2,B1,B0,BS,FL]` and `spers` |
| Outputs | six file-scope arrays | the same six as struct fields |
| Memoisation | ten statics guarding a "have the parameters changed?" block | **none — rebuilds unconditionally** |
| `LPC_SPECT` bound | `noutchan` | `lenfltr` |
| `NPMAX` overflow | `printf` + `exit(0)` — success status | `printf` + `exit(1)` |
| `cbskrt` | file-scope, extended in place on first call | same |

The parameter substitution **is** the refactor: the lspecto globals became
entries in `params[]`, indexed by the constants at `xspec_util.h:63-72`.
Dropping the memoisation follows from it — with per-context state there is
nothing to cache globally, and caching it would have been wrong.

`tests/fbank-equivalence.c` drives both from one set of values and compares
every output: **79,598 values, identical**, across `CRIT_BAND`, `SPECTROGRAM`
and `LPC_SPECT` at 10/16 kHz and 128/256 DFT magnitude samples.

### Renaming, and why it is still needed

`lspfbank.o` exports `makefbank`, and §5 step 5 links both trees side by side.
`xklspec_types.h` therefore carries:

```c
#define makefbank xkl_makefbank
```

which rewrites the definition and all four call sites at once, so **no function
body is edited**. Anything that needs to reach lspecto's version — the
equivalence harness does — `#undef`s it.

### 3.1 State classification of `lspfbank.c:78-234`

> **Scope:** this describes **`lspecto`'s** version. It is retained because it
> documents what that tree does and why its numbers are trustworthy, and
> because `lspfbank.c` is still compiled into `libxkl-core` today. It is *not*
> a description of the port: the xkl version has no memoisation at all, so
> "Pile 3" and the matched-pair rule below simply do not arise there. See the
> comparison table in §3.

The whole function body is wrapped in one "have the defining properties
changed?" guard. If nothing changed it returns immediately and the caller reuses
the filter bank left in the output arrays from the previous call. That structure
is what makes the port a matched-pair problem rather than a rename.

**Pile 1 — configuration it reads.** All `extern` from `KLSPEC.C` except the
parameter. "In struct?" is against `XSPECTRO` as it stands in `xspec_util.h`:

| Symbol | In struct? | Used by |
|---|---|---|
| `srate[nwave]` | **absent** | all modes |
| `nsdftmag` | present | all modes |
| `noutchan` | **absent** | `LPC_SPECT` / `AVG_SPECT` only |
| `ffilt1`, `ffilt2` | **absent** | `CRIT_BAND` only |
| `bw1000`, `bw0` | **absent** | `CRIT_BAND` only |
| `flinlog` | **absent** | `CRIT_BAND` only |
| `bwspecto` | **absent** | `SPECTROGRAM` only |
| `type_of_filters` (param) | → `type_spec` | all modes |

**Eight of the nine have no home in `XSPECTRO` yet**, because the xkl tree never
carried the function that uses them — `xklspec.c` references `noutchan` as a
bare global and does not mention `ffilt1`/`ffilt2`/`bw1000`/`bw0`/`bwspecto` at
all. So §2's struct has to *grow* by eight fields. Appending them does not
disturb the byte-identical-compilation goal for the other nine functions.

**Pile 2 — results it writes.** Every one already has a home, with the same
name:

| Symbol | `lspecto` dimension | `XSPECTRO` dimension |
|---|---|---|
| `nchan` | `SHORT` | `int` |
| `nfr[]` | `NFMAX+NFMAX` = 514 | `int nfr[4096]` |
| `nbw[]` | `NFMAX` = 257 | `short nbw[NFMAX]` |
| `nstart[]`, `ntot[]` | `NFMAX` | same |
| `pweight[]` | `NPMAX` = **32000** | `short pweight[NPMAX]`, **NPMAX = 256000** |

**Take the xkl dimensions.** `xspec_util.h:109` states why — *"raised from 32000
to support larger DFT sizes (up to 4096)"*. The `nfr` widening matters for the
same reason: the `LPC_SPECT` branch indexes `nfr[i1]` for `i1 < noutchan`, so
`nfr[514]` is only safe while `noutchan` stays small. `lsp.c:630` pins
`noutchan = 256`, which is why the overrun is latent in `lspecto` rather than
live. Independent evidence that the xkl tree is the right one.

**Pile 3 — the `static` memoisation set.** Ten symbols, and this is the real
work:

```c
static int oldsamrat, oldnsdftmag, oldbw1000, oldbw0, oldffilt1, oldffilt2;
static int oldbwspecto, oldflinlog, initskrt;
static int current_filters;
```

Nine are cached copies of Pile 1, compared against the live values to decide
whether to rebuild. `initskrt` is a separate one-shot flag (below).

> **The load-bearing rule: Pile 2 and Pile 3 move together, or neither moves.**
> The statics assert *"the output arrays currently hold the bank for these
> parameters."* Thread the statics into `XSPECTRO` while the arrays stay
> file-scope — or the reverse — and context A's guard says "unchanged" while
> context B has already overwritten the shared arrays. The result is a silently
> wrong filter bank, dependent on call order and parameter history, which is
> about the worst failure mode available here.

**`cbskrt[]` — a `const`-looking table that is destructively initialised.**
Declared at file scope with 100 literal values, then extended in place on first
call:

```c
if (initskrt == 0) { initskrt++;
    for (np=100; np<SIZCBSKIRT; np++) cbskrt[np] = 0.975 * cbskrt[np-1];
}
```

The recurrence reads only `cbskrt[99]`, which the loop never writes, so running
it twice is idempotent — but two threads running it concurrently can still read
a half-extended table. `XSPECTRO` **already has `float cbskrt[SIZCBSKIRT]`**, so
the clean fix is per-context: copy the 100 literals in at construction and run
the extension there, deleting `initskrt` entirely. 200 floats per context is
nothing.

*Do not* "optimise" this by precomputing all 200 values as a literal table
without checking: the decay is float arithmetic and a double-precision
precomputation can differ in the last ulp, which `capture-baseline.sh` will
catch as a regression. If you do precompute, verify against the baseline first.

**Two things that must go regardless (§2 layering).**

- `exit(0)` on `NPMAX` overflow (line ~211). `libxkl-core` must not exit — and
  note it exits **zero**, reporting success to the shell. Becomes a status
  return. `NPMAX = 256000` makes the path far harder to reach but does not
  remove it.
- Four `fprintf(stderr, ...)` calls in that same error path. Become a logging
  callback.

**One trap for automated refactoring.** There are two identifiers one letter
apart:

```
lspfbank.c:52   int sizcbskirt = SIZCBSKIRT;   /* file scope - never read */
lspfbank.c:83   int ... sizcbskrt;             /* local - all five uses */
```

`sizcbskirt` (with the `i`) is dead. `sizcbskrt` is the live local that toggles
between 22 dB and 32 dB skirt truncation per side. Anything that "fixes the
typo" by unifying them aliases a dead global onto live control flow.

## 4. Differences to expect versus `lspecto`

Both trees descend from the same original, so the algorithms match, but the
interfaces diverged. Two known differences:

- **`mgtodb` takes a `usergainoffset` argument here**
  (`int mgtodb(long nsum, int usergainoffset)`) which `lspecto`'s version lacks.
  This is a plausible explanation for the amplitude scale gap already measured:
  at 852 ms our port reports amplitudes around 500 where the Motif app reports
  around 62.
- **Window handling.** `lspecto` truncates for `LPC_SPECT` when the window
  exceeds 256 samples (and `lsp.c:458` clamps to compensate); `xklspec.c` keeps
  `sizwin` and `sizfft` as independent user parameters and folds when
  `sizwin > sizfft`. A 25.6 ms window — 410 samples at 16 kHz — works properly
  here and does not in `lspecto`.

## 5. Sequence

Steps 1–4 are **done**. What follows is the record of what they produced.

1. ~~Adapt `makefbank`~~ — **not needed.** This tree has its own at
   `xklspec.c:1609`, already taking the context struct (§3).
2. ~~Write `xklspec_types.h`~~ — **done.** 35 fields, original declarations,
   plus the constants and forward declarations the bodies need.
   `sizeof(XSPECTRO)` = **598,056 bytes (584 KB)**, 512 KB of it
   `pweight[NPMAX]`. Allocate it; never stack it.
3. ~~Extract the nine functions~~ — **done.** `legacy/xkl/xklspec_analysis.c`,
   1,026 lines, verbatim, no body edited.
4. ~~Compile it alone~~ — **done.** `gcc -c -std=gnu89`, zero errors. The
   closure is libc/libm (`cos`, `sin`, `exp`, `log`, `log10`, `printf`, `puts`,
   `exit`) plus **`pcode`**, the LPC routine in `common/spectrum.c`.

### Step 4a — no I/O, no exit, and reentrant

Done, as a separate diff from the extraction so that "verbatim" stayed a
checkable claim up to this point.

**Why it is not cosmetic.** `libxkl-core` is not linked into the `xkl-ws`
binary today — the service links Drogon, yaml-cpp, CURL and OpenSSL, and `nm`
finds no analysis symbols in it — so `exit()` currently only ends a CLI tool.
**M2 is the milestone that changes that.** Once the analysis is in the Drogon
process, `exit()` in a worker thread kills every in-flight request on every
connection, not just the one with bad input. And `lspecto`'s `exit(0)` does it
with a *success* status, which a supervisor configured `Restart=on-failure`
reads as a clean shutdown and does not restart. So this is an M2 prerequisite,
not tidying.

**The shape.** The C core records what happened; the C++ layer decides how to
say it. No callback, no varargs, no formatting in C, and nothing shared between
contexts:

```c
int status;         /* XKL_OK, or the first XKL_ERR_* encountered */
int status_detail;  /* the number the diagnostic would have carried */
int warnings;       /* bitmask of XKL_WARN_*, accumulated over a call */
```

| Was | Now |
|---|---|
| `makefbank`: 4 × `printf` + `exit(1)` on `NPMAX` | `XKL_ERR_NPMAX_EXCEEDED`, detail = filter index, early return |
| `mkwnd`: `printf` + `exit(1)` on illegal window | `XKL_ERR_WINDOW_SIZE`, detail = `sizwin`, early return |
| `quickspec`: `printf` on `pcode` `ier != 0` | `XKL_WARN_LPC_SIGNIFICANCE` |
| `mgtodb`: 4 × `printf` on out-of-range `nsum` | `XKL_WARN_MGTODB_*`; signature gains `int *warnings` |

Errors are fatal to the call and return early; warnings mean the code clamped
and continued, which is the upstream behaviour preserved.

**Reentrancy, measured.** `xklspec_analysis.o` has **zero mutable globals**:

| Symbol | Was | Now |
|---|---|---|
| `dbtable` | `static int` in `mgtodb` | `static const int` — read-only, shareable |
| `floatwlast` | `static float` in `quickspec` | `XSPECTRO` field |
| `xfdcoef` | `static float` in `quickspec` | `XSPECTRO` field |

The last two were not merely a data race. `quickspec` carries them between
calls for first-difference pre-emphasis, so as statics they corrupted results
across *interleaved* analyses even without a torn read — two concurrent
requests would each see the other's previous sample.

**`pcode` and `srsolv` are now reentrant too** (Task 12, and required here
because `quickspec` calls `pcode`). `common/spectrum.c` declared 21 locals in
`pcode` and 15 in `srsolv` as `static` — f2c output, which marks every Fortran
local that way regardless of whether it needs to persist. All were made
automatic. **The numeric baseline is unchanged** — SHA-256 identical for every
waveform and mode, plus both formant CSVs — which is what proves none of them
carried state between calls. `common/spectrum.c.o` goes 17 → **0**.

### Step 4b — `getf0`, and the last of the statics

`getf0` (`xklspec.c:3078-3225`) and `comb_filter` (`3229-3304`) were outside
§1's original spans, so they were missed with `makefbank`. Extracted now,
because F0 was the one analysis with no xkl-tree implementation — and F0 is in
nearly every request, so leaving it on `lspecto` would have meant serializing
the *most common* layer while spectra and formants ran parallel.

Two pieces of shared state came with them, both the same shape as `cbskrt`:

| Symbol | Was | Now |
|---|---|---|
| `fpeaks[]` | `static int fpeaks[MAXNPEAKS]` **declared in `xklspec.h`** — one private mutable copy per translation unit, shared between `getf0` and `comb_filter` | a local in `getf0`, passed to `comb_filter` |
| `f0_hyp[NBINS]` | `static float`, filled on first call behind `if (f0_hyp[0] == 0)` | `static const`, generated from the original recurrence and **verified bit-identical** for all 65 entries |

`fpeaks` is the same disease as `lsp.h`'s 18 header-declared statics (§3 of the
implementation doc). `f0_hyp` is constant data with a lazy initialiser — the
identical pattern to `cbskrt`, and the identical fix.

**One deliberate divergence.** `getf0` guarded its bounds with
`if (samrat > 0) { nmax = ...; }` and an `else` that printed and *fell through*
to `for (n=1; n<nmax; n++)` with `nmax` **uninitialised**. That is undefined
behaviour, not behaviour worth preserving; it now returns `0`, which is this
codebase's own convention for "no f0 reading".

**And it is not theoretical.** The equivalence harness called `lspecto`'s
`getf0` with `samrat = 0` and it **segfaulted** — the loop walked off
`dftmag[]` reading whatever `nmax` happened to hold. That case is therefore
xkl-only in the harness: there is no defined behaviour to compare against. It
is also a live robustness bug for anything that lets a sample rate reach
`lspecto` from a request.

### The trees disagree on f0 units, in the source

```c
lspecto  f0_estimate = (sum_f * 10) / sum_nharm;   /* Ten times f0 */
xkl      f0_estimate =  sum_f       / sum_nharm;
```

**`lspecto` reports tenths of a Hz; the xkl tree reports Hz.** Found by the
equivalence harness on its first run — `lspecto` returned 963, 1474, 2158, 3124
where xkl returned 96, 147, 215, 312.

This matters beyond tidiness: **the Motif application links the xkl tree**, so
Hz is the convention every reference reading in
`tests/fixtures/golden-motif-xkl.json` is expressed in. Any F0 fixture compared
against `lspecto` output would be off by a factor of ten. It is also one more
piece of evidence for **C5's reversal**, arrived at independently of the
`CRIT_BAND` finding and the `NPMAX` finding.

Because each tree divides before the other would multiply, `10 * xkl` is not
exactly `lspecto` — integer truncation loses up to 9 in the last place — but
`lspecto / 10 == xkl` holds exactly. `tests/xkl-vs-lspecto.c` asserts that, so
the known difference stays documented while any *other* divergence still fails.

### Retiring `lspecto` — what is left

The xkl extraction now covers every analysis `libxkl-core` builds from
`lspecto`:

| `lspecto` | xkl equivalent |
|---|---|
| `lspdft.c` | `dft` |
| `lspfbank.c` | `makefbank` |
| `lspspec.c` | `quickspec` |
| `lspformant.c` | `getform`, `testhidden`, `zap_insig_peak` |
| `lspgetf0.c` | `getf0`, `comb_filter` |

So nothing is functionally blocked. What still holds `lspecto` in the build is
the **test scaffolding**: `tests/characterize.c` drives `getspec`, `getform`,
`makefbank`, `dft` and `pcode` from that tree, and the numeric baseline is
captured through it. Retiring it is therefore §5 steps 6–7 — add the `qs` mode
to `characterize.c`, re-baseline against the xkl path, confirm the golden
fixtures — not a change that can be made now.

### Concurrency, concretely

The xkl analysis path is reentrant end to end: `xklspec_analysis.o` (0) plus
`spectrum.o` (0), and nothing else — the extracted functions reference no
config globals at all, only `spectro->`. So Drogon may run one analysis per
worker thread with **one `XSPECTRO` per request**, heap-allocated (585 KB;
never on the stack), and no lock.

The `lspecto` path is a different matter and still carries ~80 mutable globals.
It stays single-threaded until retired — but it is now reachable only from the
test scaffolding, never from an analyzer, so **no analyzer needs `serialized`**.

That flag was kept as a contract for future third-party analyzers. It is not
needed for that either: third-party analyzers register as **separate web
services behind the same REST contract**, discovered through `/capabilities`,
not linked into this process. Nothing in or out of tree requires in-process
serialization, so `serialized` can be dropped from `AnalyzerSpec` rather than
carried.

*Audit note:* `tests/audit-globals.sh` was reading stale `legacy/*/*.o` left
over from an older Makefile build — objects that are never rebuilt, so its
numbers described code that no longer compiles. It now prefers the objects
CMake actually built, with `SRC_DIR` kept separate for the header and I/O
scans. (Its I/O count for `xklspec_analysis.c` is a naive grep and matches only
commented-out calls; `nm` is the authority, and shows no `printf`, `puts` or
`exit` among the undefined symbols.)

5. ~~**Add to `libxkl-core`**~~ — **done**, alongside `lspecto` rather than
   replacing it. Six symbols collided (`dft`, `getform`, `mgtodb`, `mkwnd`,
   `testhidden`, `zap_insig_peak`); all nine entry points are now prefixed
   through macros in `xklspec_types.h`, so both trees live in one archive with
   no body edited.
6. ~~**Add a `qs` mode to `tests/characterize.c`**~~ — **done**, plus a
   `slice` mode that analyses one exact time and prints f0, RMS and the peak
   list in the UI's own units.
7. ~~**Point the golden test at it**~~ — **done**:
   `tests/python/test_golden_motif_slices.py`. **All five readings match
   exactly.**

### What it took to reproduce the readings

Four things had to be right at once, and three of them were recorded wrongly or
not at all:

**The representation is `SPECTROGRAM`, not `CRIT_BAND`.** The UI menu
(`xkl/xkl.c:381-384`) lists `"s Smoothed spectrum"` and `"c Critical-band"` as
**separate items**, and `'s'` maps to `SPECTROGRAM` (`xklspec.c:337`) with the
bandwidth in `params[BS]` — *"Bandwidth of smoothed spectrum filter"*. Earlier
notes here and in `characterize.c` had these conflated.

That does not weaken **C5**; it replaces its stated reason with a stronger one.
25.6 ms at 16 kHz is **410 samples**, and `lsp.c:458` clamps that path to 256 —
so `lspecto` cannot run the reference analysis at the reference window at all,
whatever representation you ask for.

**The parameter defaults come from `xkl.c`, not `lsp.h`.** They differ
materially, and `src/core/xkl_core_config.c` copied the wrong set:

| | `xkl.c:219-235` | `lsp.h` |
|---|---|---|
| first CB centre freq | **100** | 200 |
| second CB centre freq | **124** | 248 |
| CB bandwidth at lowest freq | **70** | 210 |
| CB bandwidth at 1000 Hz | **180** | 250 |
| spectrum gain (`params[SG]`) | **450** | *absent* |

**`fltr[]` and `foramp[]` are dB times ten.** `xklspec.c:655` renders RMS as
`fltr[lenfltr]/10`. Together with `params[SG]` this fully explains the
**amplitude gap** §4 flagged — the port reporting ~500 where the app showed
~62. It was not one bug: wrong tree, wrong gain offset, and a missing division
by ten.

**f0 comes from the DFT spectrum, not the displayed one.** `getf0` is called
only in the `option == 'd'` branch (`xklspec.c:654`), and the UI's `'S'` mode
runs `savdft()` over the *same* window before `dofltr()` — which is why the
fixture carries both `dft_window_ms` and `smoothed_window_ms` at the same
value. A slice analyses twice over one window: `DFT_MAG` for f0, then the
requested representation for peaks and RMS. Before this was found, four of five
readings failed **on f0 alone**, with every spectrum value already correct.

### One fixture reading was imprecise

Four readings match at their screenshot-transcribed times with no adjustment.
The fifth, `t_ms: 852.0`, is the one whose provenance reads *"reported by user,
not screenshotted"* — a round number where the others carry two decimals. It
matched everything except two frequencies (8 Hz and 7 Hz out) and one
amplitude.

Sweeping `t` at sample resolution found **852.3125 ms — sample 13637 —** where
all five frequencies *and* all five amplitudes match simultaneously. Ten
independent values agreeing at one `t` is evidence rather than curve fitting; a
wrong implementation would not produce all ten at any `t`. Recorded as
`t_ms_exact` beside the reported `t_ms`, with the reasoning in a `t_ms_note`,
so the adjustment stays auditable instead of silently rewriting the reference.

## 6. What this unblocks

- The golden fixtures become real assertions instead of expected failures — the
  claim "this port reuses the legacy numerics" becomes verifiable.
- The smoothed spectrum, currently unreachable, becomes available.
- Per-slice user parameters — the feature the Motif app is built around — work
  as designed rather than being clamped.
- Reentrancy comes largely free: these functions already take a context
  pointer, so **task 15** (threading `lspecto`'s 14 config globals into an
  `XklCtx`) can be dropped rather than done.

**Task 12 is still required either way** — `common/spectrum.c`'s 17
function-local statics in `pcode()`/`srsolv()` are shared by both trees.
