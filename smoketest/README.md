# xkl-ws smoke test

Verifies the MVP walking skeleton end-to-end: service boots, config loads,
and a waveform state document round-trips through S3 (S2 locally).

## 1. Start s2-server (local S3-compatible endpoint)

```sh
S2_SERVER_USER=devkey S2_SERVER_PASSWORD=devsecret123 S2_SERVER_BUCKETS=xkl-dev \
    ~/go/bin/s2-server &
```

Listens on `:9000` (S3 API) and `:9001` (web console). Credentials must match
`custom_config.s3` in `config/config.yaml`.

## 2. Build and start xkl-ws

```sh
cmake -S . -B build
cmake --build build -j
./build/xkl-ws &
```

Listens on `:3000` (see `config/config.yaml`).

## 3. Run the smoke test

```sh
./smoketest/run.sh
```

Runs all 5 checks (health, PUT valid, GET valid, PUT invalid, GET missing)
headlessly via curl and exits non-zero if any assertion fails. Set `BASE_URL`
to point at a different host/port if needed.

Alternatively, open `smoketest/requests.http` in an editor with the VS Code
"REST Client" extension or a JetBrains IDE's built-in HTTP Client to run the
same sequence interactively, one request at a time.
