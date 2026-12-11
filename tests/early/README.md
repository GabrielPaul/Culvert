# Early integration tests

CTest + Python 3 standard library only. No pytest, no third-party packages.

## Run

```bash
cmake -S . -B build -DCULVERT_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build -L early --output-on-failure
```

Single case:

```bash
ctest --test-dir build -R early_t2 --output-on-failure
```

Directly:

```bash
python tests/early/run_early.py --case t2 --binary build/culvert --build-dir build
```

Windows:

```powershell
python tests/early/run_early.py --case t6 --binary build\culvert.exe --build-dir build
```

## Cases

| Case | Coverage |
|---|---|
| T1 | binary/version/client/server CLI smoke |
| T2 | single-client HTTP E2E |
| T3 | wrong password, cross-client password, unknown client |
| T4 | client reconnect, same public port |
| T5 | server restart, new public port, client recovery |
| T6 | 8 clients × 8 pairs = 64 concurrent requests; one client offline |
| T7 | missing/duplicate credentials, unknown client |
| T8 | 10 client start/stop cycles |

## M6 acceptance scripts

These are run manually (not registered as CTest because they are long/stress):

```bash
python tests/early/stress_a06.py --binary build/culvert --build-dir build
python tests/early/reconnect_a07.py --binary build/culvert --build-dir build
python tests/early/malformed_a08.py --binary build/culvert --build-dir build
python tests/early/reconnect_a18.py --binary build/culvert --build-dir build
```

- `stress_a06.py`: 1 × 100 MB stream + 63 request/s for 10 s;
- `reconnect_a07.py`: 3 × server down 10 s / client recovery;
- `malformed_a08.py`: 20 malformed control messages + fake-server bad replies;
- `reconnect_a18.py`: 3 client reconnects then server restart.

## Layout

```text
tests/early/
  run_early.py      # case entry
  harness.py        # process/config/HTTP helpers
```

Each case writes logs and temporary configs under
`<build>/early/<case>/`; the directory is kept after a failure for diagnosis.

The tests do not read repository `configs/`; they generate configs and choose
free loopback ports dynamically. The binary path comes from `--binary`
(CTest passes `$<TARGET_FILE:culvert>`).
