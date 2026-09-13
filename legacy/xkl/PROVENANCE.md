# `legacy/xkl/` — the Motif application's own analysis

Copied verbatim from `speech-coder/xkl`, `src/xkl_linux/xkl/`, on 2026-07-28.
**Not yet compiled into anything.** Staged for the port described in
[`../../docs/port-xklspec.md`](../../docs/port-xklspec.md).

| File | Lines | Why it is here |
|---|---|---|
| `xklspec.c` | 3,306 | contains the analysis the Motif app actually displays |
| `xspec_util.h` | ~570 | defines `XSPECTRO`, the context struct |
| `xklspec.h` | ~75 | prototypes |
| `xspec_util.c` | 4,213 | dependency closure not yet resolved — may hold `makefbank` |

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
