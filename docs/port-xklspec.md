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
| `quickspec` | 374 | 1382–1756 | the dispatcher; has the `CRIT_BAND` branch |
| `mkwnd` | 62 | 1797–1859 | window construction |
| `spatfilt` | 26 | 1860–1886 | |
| `mgtodb` | 50 | 1887–1937 | note the extra `usergainoffset` arg (§4) |
| `tilt` | 95 | 1938–2033 | |
| `getform` | 126 | 2034–2160 | |
| `testhidden` | 95 | 2161–2256 | hidden-formant detection |
| `zap_insig_peak` | 48 | 2257–2305 | |
| **total** | **1,051** | | |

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

## 3. `makefbank` — resolved

*Earlier drafts of this section said `makefbank` was missing and told you to go
looking in `legacy/xkl/xspec_util.c`. It is not there — verified — and the
function is not missing. It is already in the tree, in the other one.*

`quickspec` calls `makefbank(spectro)` at lines 1405, 1412 and 1438, and
`xklspec.c:26` says the file is *"a collection of the functions that were in
makefbank + quickspec"*. The xkl tree inlined most of `makefbank` into
`xklspec.c`; the three surviving call sites reference a version that was never
copied across. But the pre-refactor original is here:

```
legacy/lspecto/lspfbank.c:78    void makefbank(type_of_filters) int type_of_filters;
legacy/xkl/xklspec.c:1405       makefbank(spectro);        /* XSPECTRO * */
```

**Same function, two eras**, on four independent pieces of evidence:

| | |
|---|---|
| Mode constants | `CRIT_BAND 1`, `SPECTROGRAM 2`, `LPC_SPECT 3` — byte-identical in `lspfbank.c:67-69` and `xklspec.h:22-24` |
| Call-site comment | `lspspec.c:135` and `xklspec.c:1438` both carry `/* Actually just set nfr[] */`, verbatim |
| Output arrays | `lspfbank.c:75` declares `nbw[NFMAX]`, `nfr[NFMAX+NFMAX]`, `nstart[NFMAX]`, `ntot[NFMAX]` at file scope |
| Destination | `XSPECTRO` (`xspec_util.h:165-435`) already carries all four under the same names |

The difference is only how state is passed. `lspecto`'s version reads its
configuration from globals and writes results into file-scope arrays, with a
dozen `static` locals tracking what it last computed (`oldsamrat`,
`oldnsdftmag`, `oldbwspecto`, `current_filters`, `initskrt`, ...). The xkl
version takes the context struct — which is the refactor this whole port is
built around.

### What the task actually is

Not archaeology. A mechanical re-signature:

```c
void makefbank(int type_of_filters)   ->   void xkl_makefbank(XSPECTRO *spectro)
```

- **Configuration** comes from `spectro->type_spec`, `->sizfft`, `->nchan` and
  the sample rate, rather than from globals.
- **Results** go into `spectro->nfr[4096]`, `->nbw[NFMAX]`, `->nstart[NFMAX]`,
  `->ntot[NFMAX]`, `->lenfltr`. Every one of those fields already exists in
  `XSPECTRO` with the same name and the same dimension, so this is field
  assignment, not redesign.
- **The `static` locals become struct fields too.** They are a memoisation
  cache — "have the filter parameters changed since last call?" — and are
  exactly the reentrancy hazard §3 of the implementation doc exists to remove.
  Threading them into `XSPECTRO` is the fix, and it is the same work Task 15
  wanted, so it pays down debt rather than adding to it.

### Rename it, or step 5 will not link

§5 step 5 adds the ported sources to `libxkl-core` **alongside** the `lspecto`
sources rather than replacing them, so both paths can be run against the same
input and compared. `lspfbank.c` already exports `makefbank`. Two definitions of
that symbol in one archive is a duplicate-symbol link error.

So the ported function is **`xkl_makefbank`**, and the same caution applies to
any other name the two trees share — step 4's compile-alone pass is what
surfaces the full list. Prefix the ported tree, do not rename `lspecto`.

### One documented trap

`xklspec.h:15` carries the comment *"DFT_SPEC is different in makefbank &
quickspec"*. `DFT_SPEC` is `0` in both trees (`lsp.h:34`, `xklspec.h:17`), so
the divergence is in *interpretation*, not in the constant. Whatever that
difference is, it has to be understood before the `DFT_MAG` path is trusted —
note that `xklspec.c:1398` has the `DFT_MAG` call site **commented out**
(`/*makefbank(spectro);*/`) while `CRIT_BAND` and `SPECTROGRAM` call it live.
That asymmetry is probably the difference the comment is warning about.

### 3.1 State classification of `lspfbank.c:78-234`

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

## 5. Suggested sequence

1. ~~**Adapt `makefbank`** (§3)~~ — **done.** `legacy/xkl/xklfbank.c` plus the
   struct it needs in `legacy/xkl/xklspec_types.h`. Compiles standalone under
   `-std=gnu89 -Wall -Wextra` with `exp`/`log` the only undefined symbols and
   **zero mutable globals** (`lspfbank.o` has 18: 10 function-local statics and
   8 file-scope, exactly the classification in §3.1). `tests/fbank-equivalence.c`
   compares it against `lspecto`'s `makefbank` across `CRIT_BAND`,
   `SPECTROGRAM` and `LPC_SPECT` at two sample rates and two DFT sizes —
   **outputs identical**. Wired into `tests/run-all.sh`.
2. **Write `xklspec_types.h`** — the 39-field struct (§2).
3. **Extract the nine functions** verbatim into
   `legacy/xkl/xklspec_analysis.c`, including only the new header.
4. **Compile it alone** — `gcc -c -std=gnu89` — and iterate on the undefined
   symbols until only libc/libm remain, exactly as was done for `lspecto`
   (see `tests/audit-globals.sh` and the §3 audit in the implementation doc).
5. **Add to `libxkl-core`** *alongside* the `lspecto` sources, not replacing
   them, so both paths can be run against the same input and compared.
6. **Add a `qs` mode to `tests/characterize.c`** driving `quickspec` with a
   `type_spec` and window given on the command line.
7. **Point the golden test at it.** `tests/python/test_golden_caldo_ghiaccio.py`
   has three `expectedFailure` cases; the full-peak comparison should start
   passing. When it does, unittest reports an *unexpected success* — which is
   the signal that the port is correct.
8. **Then** decide whether `lspecto` stays. Keeping both is useful while the
   numbers are being validated; afterwards it is dead weight.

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
