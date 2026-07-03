# xkl-ws

An HTTP web service that exposes xkl's core acoustic analysis functionality
(and eventually synthesis) over a modern REST/WebSocket API, backed by an
S3-compatible object store for waveform and analysis-state persistence.

This is a standalone service, developed separately from the original
[xkl](https://github.com/speech-coder/xkl) desktop application.

## `legacy/`

Working DSP source copied from `speech-coder/xkl` (`src/xkl_linux/`), kept
here as the reference material this service's C++ code is being distilled
from — not built directly as part of this project:

- `common/` — spectrum analysis and WAV I/O primitives
- `lspecto/` — formant/LPC spectrum/F0 analysis
- `syn/` — the KLSYN93 synthesizer

Licensed GPLv2 (see `LICENSE`), same as the original xkl repository.

## Status

MVP in progress: Drogon-based HTTP service reading/writing waveform analysis
state documents to an S3-compatible endpoint (local dev via
[S2](https://github.com/mojatter/s2), production via Garage).
