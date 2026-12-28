**Early release for evaluation and feedback only.** All features are subject to change.

`xkl-ws` is the analysis service of the mxklab desktop app, which starts it itself: you need these files
only to run the service on its own. None of them is signed yet, so your system will warn you.

| System | File |
|---|---|
| Windows 11, x64 | `xkl-ws-<version>-windows-x64.zip` |
| macOS 15 or later, Apple silicon | `xkl-ws-<version>-macos-arm64.tar.gz` |
| macOS 15 or later, Intel | `xkl-ws-<version>-macos-x64.tar.gz` |

Unpack, then from inside the `xkl-ws` folder run:

- macOS: `./xkl-ws --config config/config.yaml`
- Windows (PowerShell): `.\xkl-ws.exe --config config/config.yaml`

It listens on `127.0.0.1:3000`.

Each package holds the licences of the libraries built into it, in `licenses/`. One of them, the SoX
Resampler library (libsoxr), is under the LGPL: its source as built is `libsoxr-source.tar.gz` below.
`SHA256SUMS` lists the checksum of every file.
