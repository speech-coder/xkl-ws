# `legacy/xkl/` — the Motif application's own analysis

Copied verbatim from `speech-coder/xkl`, `src/xkl_linux/xkl/`, on 2026-07-28,
and staged for the port described in
[`../../docs/port-xklspec.md`](../../docs/port-xklspec.md). The port has begun:
step 1 (the filter bank) is complete, everything else is still staged only.

**Licence and credit.** These files come from the xkl project
(https://github.com/lucadn/xkl, upstream of `speech-coder/xkl`), which is
released under the MIT License, Copyright (c) 2026 lucadn. The copies under
`legacy/` remain that project's work; this repository's `LICENSE` does not name
the upstream holder, so this credit is the notice that carries it. Copyright
notices inside the files themselves are kept as they are.

| File | Lines | Origin | Why it is here |
|---|---|---|---|
| `xklspec.c` | 3,306 | verbatim | contains the analysis the Motif app actually displays |
| `xspec_util.h` | ~570 | verbatim | defines `XSPECTRO`, the context struct |
| `xklspec.h` | ~75 | verbatim | prototypes |
| `xspec_util.c` | 4,213 | verbatim | dependency closure not yet resolved; nothing extracted from it |

## Local additions — not upstream files

| File | Derived from | Local deltas |
|---|---|---|
| `xklspec_types.h` | `xspec_util.h:165-435` | numeric-only `XSPECTRO`: Motif members (`Widget`, `XImage`, `Dimension`) and display/PostScript/averaging state removed. Carries the 35 fields the analysis functions reference, with original names, types, dimensions and comments, plus `initskrt` (needed only so a commented-out block compiles). Also gathers the constants those bodies need, from `xklspec.h` and `xspec_util.h:59-76`, and forward declarations for the mutually-calling functions. |
| `xklspec_analysis.c` | `xklspec.c`, nine spans | **verbatim extraction, no body edited.** `dft`, `quickspec`, `makefbank`, `mkwnd`, `mgtodb`, `tilt`, `getform`, `testhidden`, `zap_insig_peak` — 1,026 lines. Adds only includes. A diff against upstream should be empty. |
| `xkl_cbskrt.h` | `lspfbank.c:52-76` | the filter-skirt table as `static const`. Upstream declared 100 literals and extended the array to 200 in place on first call; the recurrence reads only `cbskrt[99]`, which it never writes, so the table is constant data. **Generated, not transcribed** — emitted at `%#.9g` from the original literals run through the original recurrence, and verified bit-identical to the runtime result for all 200 entries. |

`xklfbank.c`, a port of `lspecto/lspfbank.c`'s `makefbank`, existed briefly and
was **removed**: this tree has its own `makefbank` at `xklspec.c:1609`, which
extracts verbatim like everything else. See `docs/port-xklspec.md` §3.

Two corrections to `port-xklspec.md` §1's span table, both found by compiling
rather than reading: `quickspec` ends at **1600**, not 1756 (the remainder of
that span was `makefbank`), and `spatfilt` is **dead code** inside the block
comment at 1852–1876.

## Who wrote this, and under what licence

The code under `legacy/` descends from the speech tools Dennis H. Klatt built at MIT, and reached this repository
through the xkl project. In order:

| Part | Who | What the files say |
|---|---|---|
| The linear-prediction routines `pcode()` and `srsolv()` (`common/spectrum.c`) | M. R. Portnoff, MIT, 1974 (the file spells the name two ways: Portinoff, Portnoff) | The original algorithms. `srsolv`'s header says it was "adapted from IBM SSP/V3 matrix factoring subroutine": IBM's Scientific Subroutine Package. |
| The same two routines, as `LPCSUBS.FOR` | Dennis H. Klatt, MIT (`PCODE.FOR` and `SRSOLV.FOR`, "VERSION 1, 12/20/78"; combined 5-Mar-84) | Klatt's own adaptation, the version xkl carries. |
| Their translation from Fortran to C | a contributor named in the RCS logs only as "krishna" (1998) | `common/spectrum.c` is the f2c-style translation; `common/getargs.*`, `wavaudio.*`, `wavdata.*`, `wavio.*`, `lspecto/lsp.*` carry the same RCS logs (1998 to 2000). |
| `lspecto/` and the `xkl/` analysis | Dennis H. Klatt and the xkl developers at MIT | `lspecto/lspscrip.c`: "Copyright 1987 by Dennis H. Klatt". The headers of the other files carry history, not a licence. |
| The xkl project as published | MIT and Sapienza University of Rome; Luca De Nardis publishes it as `lucadn` (https://github.com/lucadn/xkl) | MIT License, Copyright (c) 2026 lucadn. |
| xkl and xkl-ws, since June 2026 | Giovanni Flammia (speech-coder@pm.me), current maintainer of both | xkl-ws is his port of xkl's analysis to a web service; his xkl fork is https://github.com/speech-coder/xkl. |

The KLSYN88/93 synthesiser (`syn/`: `synparwav.c` "Copyright 1988 by Dennis H. Klatt", `synscrip.c` 1987) was copied
into this repository once, never built, and has been removed; it is in xkl under `src/xkl_linux/syn/`.

**Licence.** The repository owner states (this is a statement, not a document: see the last sentence) that all the authors of the xkl project agree to its MIT licence: its
maintainer, Luca De Nardis; the MIT Technology Licensing Office, for Klatt's work at MIT; and Sapienza University of
Rome. The files here are copies of xkl's, so they are covered by whatever covers xkl's, which the owner states includes
the Portnoff and IBM-derived routines as they are in xkl. Still to do: archive the written grant from the MIT Technology Licensing Office in this
repository (or say where it is kept), so that the statement above has its document next to it.

**Differences from xkl.** Two files differ from xkl's, both by a few lines and both meant to change no number:
`common/spectrum.c` makes the local variables of `pcode()` and `srsolv()` automatic instead of `static` (so that two
analyses can run at once), and `common/wavio.c` makes two lookup tables `const`. The rest is byte-identical, checked
against xkl on 2026-12 (repeat it with `diff -r legacy/common ~/xkl/src/xkl_linux/common`, and the same for `lspecto`). `xkl/xkl_cbskrt.h`, `xkl/xklspec_analysis.c` and `xkl/xklspec_types.h` are new; see the table
above.

## Why this tree and not `lspecto/`

`C5` in `docs/xkl-ws-implementation.md` chose `lspecto/` on the reasoning that
it carries no X11 dependency while `xkl/` is "Motif throughout". The first half
is true; the second is true of the *file* but not of the *analysis inside it*,
and the consequences of picking `lspecto` turned out to be severe:

| | `lspecto/` (in use) | `xkl/xklspec.c` (staged) |
|---|---|---|
| analysis lines | ~1,670 | ~1,050 |
| mutable globals to thread by hand | 74 | 0 — takes `XSPECTRO *` |
| X11 in the analysis functions | none | none (measured, all nine) |
| `CRIT_BAND` smoothed spectrum | **absent** | present |
| window larger than the FFT | truncates | folds |
| window / FFT size | globals | `params[WD]` / `params[SD]`, user-settable |

The decisive point is `CRIT_BAND`. It is the "Smoothed spectrum" the Motif app
displays, and the representation its FREQ/AMP peak list — every golden reading
in `tests/fixtures/golden-motif-xkl.json` — is read from. `lspecto`'s
`getspec()` has no branch for it and `sizfft` is a `static` local, so asking
for it runs `mkwnd` and `dft` with a zero-point FFT: measured 0 non-zero values
across 116,352 rows. It cannot be reached from that tree at any parameter
setting.

`xklspec.c`'s `quickspec()` has the branch:

```c
else if (spectro->type_spec == CRIT_BAND) {
    spectro->lenfltr = spectro->sizfft / 2;
    makefbank(spectro);
    spectro->lenfltr = spectro->nchan;
}
```

The build line visible in `screenshots/spectrum-slice-3.jpg` confirms the two
are separate implementations — `xkl` links no `lspecto` object, and the only
code they share is `common/spectrum.c` (`pcode`/`srsolv`).

## Rules for editing these files

Same discipline as the rest of `legacy/` (see
`docs/xkl-ws-implementation.md` §3): original names and comments preserved,
every local edit wrapped in

```c
/* xkl-ws: <what and why> — see commit <sha> */
```

and the three commit prefixes kept distinct — `legacy(port):` for mechanical
changes needed to compile, `legacy(fix):` for genuine bugs (needs approval and
a test), `legacy(perf):` for optimisation.
