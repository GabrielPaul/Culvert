# Culvert

**English** | [简体中文](README.zh-CN.md)

> A single-binary TCP tunnel written in C99. Visitors only connect to the server's fixed public port; traffic is forwarded to an HTTP service on the client machine.
> Visitors do not install Culvert; the client only makes outbound connections.

**Status**: M6 delivery (built and accepted on Linux / Windows)
**License**: [MIT](./LICENSE)
**Branch**: `release` is the public code branch and does not contain development-process documents; process documents remain on `main`.

---

## 1. What It Solves

Typical deployment:

```text
visitor ──HTTP──> server :<public port>
                     │
                     │ Culvert control/data connections
                     ▼
                  client ──HTTP──> 127.0.0.1:8080
```

- The server assigns a public port to each `client_id`;
- The client authenticates to the server and prints its entry point;
- Visitors only access the server and install nothing;
- The client only makes outbound connections and needs no inbound public port.

---

## 2. Features

- Single executable `culvert` with `client` / `server` subcommands;
- Build-time trimming to client-only or server-only;
- One slot per `client_id` on the server, each with a stable public port;
- Up to 8 concurrent tunnels per client and 8 clients per server (8×8);
- Automatic client reconnect; new entry point after a server restart;
- Control connection plus one independent data connection per request; raw byte forwarding;
- Linux (epoll) and Windows (WSAPoll) support;
- No third-party runtime dependency; iniparser is used only at build time.

---

## 3. Layout

```text
include/culvert/     public headers (client/config/log/platform/status)
src/platform/        POSIX / Win32 platform layer
src/common/          configuration, buffers
src/log/             logging
src/core/            protocol, line buffer, session, pair
src/client/          client library
src/server/          server
src/cli/             main / arguments
configs/             example configuration (placeholders)
examples/            client-library example
tests/early/         CTest + Python early integration tests
3rdparty/iniparser/  configuration parser submodule
```

---

## 4. Build

Requirements:

- CMake ≥ 3.20;
- A C99 compiler;
- Git submodule access (iniparser);
- Python 3 for tests (standard library only).

```bash
git submodule update --init --recursive
```

### Linux

```bash
cmake -S . -B build -DCULVERT_MODE=FULL
cmake --build build -j
```

### Windows (MSYS2 UCRT64)

In a UCRT64 terminal:

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCULVERT_MODE=FULL `
      -DCMAKE_C_COMPILER=C:/msys64/ucrt64/bin/gcc.exe
cmake --build build
```

### Build Modes

| `CULVERT_MODE` | Output |
|---|---|
| `FULL` (default) | `culvert client` + `culvert server` |
| `CLIENT` | client only |
| `SERVER` | server only |

### Optional Targets

```bash
# client-library example
cmake -S . -B build -DCULVERT_BUILD_EXAMPLES=ON

# early integration tests
cmake -S . -B build -DCULVERT_BUILD_TESTS=ON
```

---

## 5. Install

```bash
cmake --install build --prefix /usr/local
```

Installed files:

- `bin/culvert`
- `etc/culvert/server.ini.example`
- `etc/culvert/client.ini.example`
- `etc/culvert/server.pass.example`
- `share/doc/culvert/README.md`
- `share/doc/culvert/LICENSE`
- `share/doc/culvert/LICENSE.iniparser`

---

## 6. Run

### 6.1 Server

Copy and edit the examples:

```bash
cp configs/server.ini.example server.ini
cp configs/server.pass.example server.pass
chmod 600 server.pass
```

Key entries in `server.ini`:

```ini
[server]
listen_addr = 0.0.0.0
control_port = 9000
max_pairs = 8

[clients]
site-a = 1
site-b = 1

[auth]
password_file = ./server.pass

[log]
level = info
file = ./culvert-server.log
console = 0
```

`server.pass`:

```ini
site-a = <secret-site-a>
site-b = <secret-site-b>
```

Start:

```bash
./culvert server -c /absolute/path/server.ini
```

Example output:

```text
CLIENT site-a PUBLIC 41295
CLIENT site-b PUBLIC 43005
```

Public ports are allocated randomly at server startup. They change after a server restart, and clients automatically receive the new entry point.

### 6.2 Client

```bash
cp configs/client.ini.example client.ini
export CULVERT_SITE_A_PASSWORD='<secret-site-a>'
./culvert client -c /absolute/path/client.ini
```

Alternatively, use `password_file = ./site-a.pass` with a single password line in the file.

Successful startup output:

```text
CULVERT READY 203.0.113.10:41295
```

### 6.3 Access

```bash
curl http://<server-address>:<public-port>/
```

If the local HTTP service on the client is `127.0.0.1:8080`, visitors need no Culvert installation.

### 6.4 Client-Library Example

```bash
cmake -S . -B build -DCULVERT_BUILD_EXAMPLES=ON
cmake --build build
./build/culvert_api_client <server_addr> <server_port> \
    <client_id> <password> <local_host> <local_port>
```

Credentials are passed through API arguments; they are not read from environment variables or credential files.

---

## 7. Configuration

### Server

| Key | Description |
|---|---|
| `server:listen_addr` | control-port listen address |
| `server:control_port` | control port, default 9000 |
| `server:max_pairs` | max pairs per client, 1–8, default 8 |
| `clients:<client_id>` | `1` enabled, `0` disabled |
| `auth:password_file` | credential file, `client_id = password` |
| `log:level` | `debug/info/notice/warn/error/fatal` |
| `log:file` | log file path |
| `log:console` | `1` writes to console |

### Client

| Key | Description |
|---|---|
| `server:addr` | server address |
| `server:port` | server control port |
| `server:client_id` | client ID |
| `auth:password_env` | read password from an environment variable |
| `auth:password_file` | read password from a file (mutually exclusive with env) |
| `local:host` | local service address, default 127.0.0.1 |
| `local:port` | local service port |
| `log:level` / `log:file` / `log:console` | same as server |

Each client uses its own password. Duplicate `client_id`, missing credentials, or duplicate passwords cause server startup to fail.

---

## 8. Tests

```bash
cmake -S . -B build -DCULVERT_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build -L early --output-on-failure
```

Coverage:

- T1 CLI/build smoke test;
- T2 single-client E2E;
- T3 wrong password / cross-client password / unknown client;
- T4 client reconnect (same public port);
- T5 server restart (new public port);
- T6 8 clients × 8 pairs = 64 concurrent requests;
- T7 configuration/credential failures;
- T8 10 client start/stop cycles.

See [tests/early/README.md](./tests/early/README.md).

---

## 9. Known Limitations

- **No TLS**: control and data traffic use plaintext TCP; passwords and payloads are not encrypted. Use only on trusted networks or inside an existing secure tunnel.
- Authentication compares `client_id + password` in plaintext and has no challenge-response.
- Single process, no daemon/service installation; log rotation, systemd/Windows services, rate limiting, and dynamic reload are future work.
- The server keeps a slot thread and a public-port listener for every enabled client, even when the client is offline.
- Public ports are allocated randomly at server startup and change after a restart.
- Default limit is 8 clients × 8 pairs.
- IPv6 is not supported.
- Windows Ctrl+C lifecycle was verified manually; automation uses process termination.

---

## 10. License

Released under the [MIT](./LICENSE) license. The iniparser license is at [3rdparty/iniparser/LICENSE](./3rdparty/iniparser/LICENSE).
