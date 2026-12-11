# Culvert

[English](README.md) | **简体中文**

> 一个用 C99 编写的单可执行 TCP 隧道：访问者只访问服务端的固定公开端口，流量转发到客户端本机的 HTTP 服务。
> 访问者不安装 Culvert；客户端只主动出站。

**状态**：M6 交付（Linux / Windows 已构建与验收）
**许可**：[MIT](./LICENSE)
**分支**：`release` 是公开代码分支，不包含开发过程文档；过程文档保留在 `main` 分支。

---

## 1. 它解决什么问题

典型部署：

```text
访问者 ──HTTP──> 服务端 :<公开端口>
                     │
                     │ Culvert 控制/数据连接
                     ▼
                  客户端 ──HTTP──> 127.0.0.1:8080
```

- 服务端为每个 `client_id` 分配一个公开端口；
- 客户端启动后向服务端认证，输出自己的入口；
- 访问者只访问服务端，不需要安装任何东西；
- 客户端只发起出站连接，不需要公网入站端口。

---

## 2. 主要能力

- 单可执行 `culvert`，子命令 `client` / `server`；
- 构建时可裁剪为仅客户端或仅服务器；
- 服务端按 `client_id` 分 slot，每个 slot 固定公开端口；
- 每个客户端最多 8 条并发隧道，服务端最多 8 个客户端（8×8）；
- 客户端断线自动重连，服务端重启后自动获取新入口；
- 控制连接 + 每请求独立数据连接，原始字节双向转发；
- Linux（epoll）与 Windows（WSAPoll）双平台；
- 无第三方运行时依赖；仅构建期使用仓库内 iniparser。

---

## 3. 目录

```text
include/culvert/     公共头文件（client/config/log/platform/status）
src/platform/        POSIX / Win32 平台层
src/common/          配置、buffer
src/log/             日志
src/core/            协议、行缓冲、会话、配对
src/client/          客户端库
src/server/          服务端
src/cli/             main / 参数
configs/             示例配置（占位符）
examples/            客户端库示例
tests/early/         CTest + Python 早期集成测试
3rdparty/iniparser/  配置解析子模块
```

---

## 4. 构建

要求：

- CMake ≥ 3.20；
- C99 编译器；
- Git 子模块可获取（iniparser）；
- 跑测试需要 Python 3（仅标准库）。

```bash
git submodule update --init --recursive
```

### Linux

```bash
cmake -S . -B build -DCULVERT_MODE=FULL
cmake --build build -j
```

### Windows（MSYS2 UCRT64）

在 UCRT64 终端中：

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCULVERT_MODE=FULL `
      -DCMAKE_C_COMPILER=C:/msys64/ucrt64/bin/gcc.exe
cmake --build build
```

### 构建模式

| `CULVERT_MODE` | 产物 |
|---|---|
| `FULL`（默认） | `culvert client` + `culvert server` |
| `CLIENT` | 只有客户端 |
| `SERVER` | 只有服务端 |

### 可选目标

```bash
# 客户端库示例
cmake -S . -B build -DCULVERT_BUILD_EXAMPLES=ON

# 早期集成测试
cmake -S . -B build -DCULVERT_BUILD_TESTS=ON
```

---

## 5. 安装

```bash
cmake --install build --prefix /usr/local
```

安装内容：

- `bin/culvert`
- `etc/culvert/server.ini.example`
- `etc/culvert/client.ini.example`
- `etc/culvert/server.pass.example`
- `share/doc/culvert/README.md`
- `share/doc/culvert/LICENSE`
- `share/doc/culvert/LICENSE.iniparser`

---

## 6. 运行

### 6.1 服务端

复制并修改示例：

```bash
cp configs/server.ini.example server.ini
cp configs/server.pass.example server.pass
chmod 600 server.pass
```

`server.ini` 关键项：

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

`server.pass`：

```ini
site-a = <secret-site-a>
site-b = <secret-site-b>
```

启动：

```bash
./culvert server -c /absolute/path/server.ini
```

输出示例：

```text
CLIENT site-a PUBLIC 41295
CLIENT site-b PUBLIC 43005
```

公开端口在服务端启动时随机分配；服务端重启后会变化，客户端会自动获取新入口。

### 6.2 客户端

```bash
cp configs/client.ini.example client.ini
export CULVERT_SITE_A_PASSWORD='<secret-site-a>'
./culvert client -c /absolute/path/client.ini
```

也可以使用 `password_file = ./site-a.pass`，文件内容只放一行密码。

启动成功输出：

```text
CULVERT READY 203.0.113.10:41295
```

### 6.3 访问

```bash
curl http://<服务端地址>:<公开端口>/
```

如果客户端本机 HTTP 服务是 `127.0.0.1:8080`，访问者无需安装 Culvert。

### 6.4 客户端库示例

```bash
cmake -S . -B build -DCULVERT_BUILD_EXAMPLES=ON
cmake --build build
./build/culvert_api_client <server_addr> <server_port> \
    <client_id> <password> <local_host> <local_port>
```

凭据由 API 参数传入，不读环境变量或凭据文件。

---

## 7. 配置

### 服务端

| 键 | 说明 |
|---|---|
| `server:listen_addr` | 控制端口监听地址 |
| `server:control_port` | 控制端口，默认 9000 |
| `server:max_pairs` | 每客户端最大配对数，1–8，默认 8 |
| `clients:<client_id>` | `1` 启用，`0` 禁用 |
| `auth:password_file` | 凭据文件，`client_id = password` |
| `log:level` | `debug/info/notice/warn/error/fatal` |
| `log:file` | 日志文件路径 |
| `log:console` | `1` 输出到控制台 |

### 客户端

| 键 | 说明 |
|---|---|
| `server:addr` | 服务端地址 |
| `server:port` | 服务端控制端口 |
| `server:client_id` | 客户端 ID |
| `auth:password_env` | 从环境变量读取密码 |
| `auth:password_file` | 从文件读取密码（与 env 二选一） |
| `local:host` | 本地服务地址，默认 127.0.0.1 |
| `local:port` | 本地服务端口 |
| `log:level` / `log:file` / `log:console` | 同服务端 |

每个客户端使用独立密码；重复 `client_id`、缺失凭据、重复密码都会使服务端启动失败。

---

## 8. 测试

```bash
cmake -S . -B build -DCULVERT_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build -L early --output-on-failure
```

覆盖：

- T1 CLI/构建冒烟；
- T2 单客户端 E2E；
- T3 错误密码/跨 client/未知 client；
- T4 客户端重连（公开端口不变）；
- T5 服务端重启（新公开端口）；
- T6 8 客户端 × 8 配对 = 64 并发；
- T7 配置/凭据失败；
- T8 10 次客户端启动/停止。

详见 [tests/early/README.md](./tests/early/README.md)。

---

## 9. 已知限制

- **无 TLS**：控制/数据均为明文 TCP；密码和流量不加密，只适用于可信网络或已有安全隧道；
- 认证是 `client_id + password` 明文比较，不做挑战—响应；
- 单进程、无守护化/服务安装；日志轮转、systemd/Windows 服务、限流、动态重载属于后续版本；
- 服务端为每个启用 client 常驻 slot 线程和公开端口 listener；客户端离线时资源仍占用；
- 公开端口在服务端启动时随机分配，重启后变化；
- 默认最多 8 客户端 × 8 配对；
- 客户端/服务端不支持 IPv6；
- Windows 的 Ctrl+C 生命周期已手工确认，自动化以进程终止为主。

---

## 10. 许可

代码以 [MIT](./LICENSE) 发布；`3rdparty/iniparser` 的许可见 [iniparser LICENSE](./3rdparty/iniparser/LICENSE)。
