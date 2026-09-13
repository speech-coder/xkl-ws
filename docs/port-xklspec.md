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

The nine functions above touch **39 fields, none of them X11**:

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

**Recommended approach — no edits to the function bodies at all.** Define a
numeric-only struct with exactly these fields *under the same name*:

```c
/* legacy/xkl/xklspec_types.h */
typedef struct XSPECTRO { ... 39 fields, original declarations ... } XSPECTRO;
```

Then the extracted functions compile **byte-identical to the original**, which
keeps the provenance claim honest and makes any future diff against upstream
meaningful. Array sizes come from `xspec_util.h`: `NFMAX 257`, `NPMAX 256000`,
`hamm[4096]`, `dftmag[8448]`, `nfr[4096]`, `forfreq[16]`, `foramp[16]`,
`dfltr[257]`, and the 8-element `hiddenf`/`hiddena`/`ncdmax`/`ncdmin`/
`ampdmax`/`ampdmin`/`valleyamp`.

## 3. The one unresolved dependency

`quickspec` calls `makefbank(spectro)` at lines 1405, 1412, 1438 — but there is
no `makefbank` definition in `xklspec.c`, and the comment at line 26 says
*"this is a collection of the functions that were in makefbank + quickspec"*.

**First task of the port: find it.** Candidates, in order:

1. `legacy/xkl/xspec_util.c` (4,213 lines, already copied) — most likely.
2. A K&R-style definition the `^[a-z]` grep missed, e.g.
   `void makefbank(spectro) XSPECTRO *spectro;`.
3. `xkl.c`, which also references it.

Try: `grep -n 'makefbank' legacy/xkl/xspec_util.c`. Whatever it is, it must be
X11-checked and added to the port list before anything will link.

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

1. **Resolve `makefbank`** (§3). Nothing links until this is done.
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
