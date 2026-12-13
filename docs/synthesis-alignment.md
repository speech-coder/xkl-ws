# Synthesis-based alignment — design note

**Status:** an idea with a plan, deliberately set aside. Nothing here is
scheduled. Written down so the reasoning survives, and because two decisions it
depends on (W8 provenance, W9's DSP boundary) are already made and would be
expensive to reverse.

## The idea

Label an unlabelled recording whose text is known, by synthesising a *labelled*
reference from that text and warping it onto the recording:

```
text ──▶ phoneme sequence ──▶ parameter track ──▶ synthetic signal
                                    │                    │
                              boundaries known           │
                                    │              DTW / DP alignment
                                    │                    │
                                    └────── warp ───────▶├──▶ labelled tiers
                                                          ▲
                                        unlabelled recording
```

Synthesis gives the labels **for free**: the boundaries are known because we
specified them. No acoustic model, no training corpus, and no dependence on
anyone having built an aligner for the language in question — which matters
here, since the corpus is Italian.

## What exists, and what does not

`syn/` (upstream xkl, `src/xkl_linux/syn/`; it was copied into `legacy/syn/` and removed from this repository because nothing built it) is **KLSYN88/93: parameters to waveform, and nothing else.**
~5,250 lines. It consumes a `.doc` parameter track — the 60 controls in
`default60.con`, each marked `C` (constant) or `v` (varies per frame) — and
produces audio. `sample_text.doc` contains the string "Happy birthday John",
but nothing reads it: there is no grapheme-to-phoneme, no allophonic rule set,
no duration model, no F0 contour generation. That was KlattTalk's front end and
it is not in this tree.

So the naive plan — "revive KLSYN93, then build a TTS front end" — has a second
half far larger than the first. The rest of this note is about not needing it.

## Why DTW makes it tractable

**The warping path is the duration model.** Recovering timing from the real
signal is the entire job of the alignment step, so the synthetic side does not
need good durations — it needs correct segment *identity and order*, plausible
spectral targets, and a monotonic path. Uniform durations are a legitimate
starting point.

That reduces the front end to:

1. **Text to phonemes.** Italian's shallow orthography makes this largely
   rule-based. Far easier than English.
2. **Phonemes to parameter targets.** A table plus interpolation. Klatt
   published these in the 1980 JASA paper the synthesiser implements. Italian's
   seven-vowel system is a much smaller table than English's.
3. **Durations.** Anything plausible; DTW corrects it.

A lookup table and an interpolator, not a TTS system.

### The template-only shortcut

**Alignment may not need synthesised audio at all.** What DTW consumes is a
feature-space template — a predicted formant or spectral trajectory — and that
can be emitted straight from the same phoneme-target table, skipping the
synthesiser. This is cheaper, and it avoids the largest technical risk below.

Consequence worth stating plainly: **synthesis and alignment do not block each
other.** Reviving KLSYN93 is worth doing for its own sake; alignment need not
wait for it, and vice versa.

## The alignment step

**Feature choice is the main risk.** Klatt synthesis has a distinctive source,
and synthetic-to-natural DTW is materially harder than natural-to-natural. Raw
spectra will carry that mismatch straight into the distance metric.

**Formant tracks transfer across vocal tracts far better than spectral
envelopes do** — and they are exactly what the analysis chain already produces,
hidden-formant convention intact (negative frequency, `abs()` for the value).
Mel-cepstra with cepstral mean normalisation are the obvious alternative.

Four things that are cheap now and awkward to retrofit:

- **Band-constrain the path** (Sakoe–Chiba or Itakura) so it cannot wander.
- **Anchor both endpoints.**
- **Iterate once**: align, re-estimate durations from the path, re-synthesise,
  re-align. One pass usually recovers most of what a duration model would give.
- **Emit a per-boundary confidence** from the local path cost. An aligner that
  cannot say which boundaries it is unsure of forces a human to check all of
  them.

## Two voices

The parameters that matter are already in `default60.con`, and they are not
merely F0 and formant scaling:

| | |
|---|---|
| `SS` | source switch — 1 impulse, 2 natural, **3 LF model** |
| `OQ` | open quotient, voicing open-time per period, % |
| `SQ` | speed quotient, rise/fall time, LF model |
| `TL` | extra tilt of the voicing spectrum, dB down at 3 kHz |
| `AH` | amplitude of aspiration |
| `FL`, `DI` | flutter and diplophonia — random f0 fluctuation, alternating periods |

**A convincing female voice is the harder of the two.** Klatt's source model
was developed on male speech; scaling F0 and formants upward is not sufficient.
The levers are glottal — breathiness via `AH`, spectral tilt via `TL`, and the
open quotient — and the LF source (`SS=3`) is the right one to use. Klatt added
that model himself on 22-Feb-88, per the edit log in `synparwav.c`.

**Note the units:** `F0` in this table is *in tenths of a Hz*, the same
convention `lspecto`'s `getf0` uses and the xkl tree's does not. Anything
moving f0 between analysis and synthesis has to be explicit about which scale
it is on — see the f0 units entry in `CONTINUING.md`.

## Where it lives

Settled by decisions already made, not open:

- **`xkl-workshop` W9** draws the line: tier CRUD, import/export and search are
  orchestrator work; **forced alignment and automatic annotation are DSP**.
- Third-party and additional analyzers register as **separate web services**
  behind the same REST contract, discovered through `GET /capabilities`.

So an aligner is its own service. Not in `xkl-ws`, not in the orchestrator.
`POST /synthesize` (`xkl-ws-implementation.md` §4.7) stays in `xkl-ws`, because
it is KLSYN93 and KLSYN93 is legacy DSP.

## Provenance was already designed for this

`nb-ws-collaboration.md` §2.2 requires per-annotation provenance, and its
stated reason is merge policy — *"prefer the phonetician's boundary over the
aligner's."* **The data model anticipated a machine aligner before one
existed.** W8's `created_by`, `tool` and `modified_by` fields are what let a
human correct aligner output without losing which boundaries were machine
placed, and W8's stable per-interval ids are what make that correction
survivable across a merge.

Nothing extra is needed to store aligner output. It is annotation tiers with
`tool: "xkl-align/<version>"`, and the confidence above belongs beside it.

## Sequencing, if it is ever picked up

Roughly independent, and in rough order of value per unit of effort:

1. **Phoneme-target table for Italian**, emitting a feature-space template.
   Unlocks alignment without touching `syn/` (upstream xkl).
2. **DTW aligner** over formant tracks, band-constrained, with confidences.
   Output is tiers per W8.
3. **Port KLSYN93** — same discipline as `port-xklspec.md`: verbatim
   extraction, no X11 (`syngrid.c` is the graphics, exclude it), status returns
   instead of `printf`/`exit`, and per-context state instead of the 115
   file-scope globals `syn.c` currently carries.
4. **Two voices**, LF source, female second because it is harder.
5. **Iterate the alignment** using the synthesiser rather than the template.

Step 3 carries the licensing note in W20: `syn/synparwav.c` (upstream xkl, not in this repository) is the file with the
1988 Dennis Klatt copyright, and it is the one thing `POST /synthesize` cannot
ship without.
