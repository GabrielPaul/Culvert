import argparse
import os
import secrets
import socket
import sys
import threading
import time

sys.dont_write_bytecode = True

from harness import Context, TestFailure, free_port


def malformed_server(ctx, control):
    payloads = [
        b"BAD\n",
        b"AUTH\n",
        b"AUTH site-a\n",
        b"AUTH site-a pw extra\n",
        b"AUTH site-a pw\n",
        b"\n",
        b"PULL\n",
        b"REQ\n",
        b"BEAT\n",
        b"A" * 600 + b"\n",
        b"AUTH " + b"a" * 600 + b"\n",
        b"site-a\n",
        b"AUTH\t site-a pw\n",
        b"AUTH site-a pw\r\n",
        b"AUTH site-a pw\n" * 3,
        b"PULL " + b"0" * 600 + b"\n",
        b"REQ " + b"9" * 100 + b"\n",
        b"BEAT " + b"x" * 600 + b"\n",
        b"AUTH site-a " + b"p" * 600 + b"\n",
        b"\x00\x01\x02\n",
    ]
    for payload in payloads:
        try:
            s = socket.create_connection(("127.0.0.1", control), timeout=2.0)
            s.sendall(payload)
            s.close()
        except OSError:
            pass
    # server must still accept a valid client/tunnel
    http_port = ctx.start_http()
    sid = "site-a"
    pw = secrets.token_hex(8)
    ini = ctx.write_server(control, [sid], {sid: pw}, name="good.ini")
    _, ports = ctx.start_server(ini, [sid], name="good-server")
    cini = ctx.write_client(control, sid, http_port, "good-client.ini")
    ctx.start_client(cini, pw, "good-client")
    ctx.assert_http(ports[sid])


def fake_server(ctx, client_ini, password):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(8)
    port = srv.getsockname()[1]
    stop = threading.Event()

    def run():
        srv.settimeout(0.2)
        while not stop.is_set():
            try:
                c, _ = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                c.settimeout(1.0)
                c.recv(512)
                c.sendall(b"AUTH_OK 50000 50001 "
                          b"0123456789abcdef0123456789abcdef\n")
                c.sendall(b"BAD\n")
                c.sendall(b"A" * 600 + b"\n")
                c.sendall(b"AUTH_OK 1 2 x\n")
                time.sleep(0.1)
            except OSError:
                pass
            finally:
                c.close()
        srv.close()

    t = threading.Thread(target=run, daemon=True)
    t.start()
    # rewrite client config to point at fake server
    text = open(client_ini, "r", encoding="utf-8").read()
    text = text.replace("port = ", "port = " + str(port) + " # ", 1)
    # easier: generator writes known control; replace the line
    lines = []
    for line in text.splitlines():
        if line.startswith("port = "):
            line = "port = %d" % port
        lines.append(line)
    with open(client_ini, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    r = ctx.spawn_client(client_ini, password, "fake-client")
    time.sleep(2.0)
    if r.proc.poll() is not None:
        raise TestFailure("client crashed on malformed fake server")
    r.stop()
    stop.set()
    t.join(timeout=2.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--build-dir", required=True)
    args = ap.parse_args()
    ctx = Context(os.path.abspath(args.binary), os.path.abspath(args.build_dir),
                  "a08")
    control = free_port()
    sid = "site-a"
    pw = secrets.token_hex(8)
    try:
        malformed_server(ctx, control)
        # client side: malformed downstream after a valid AUTH_OK
        http_port = ctx.start_http()
        cini = ctx.write_client(control, sid, http_port, "fake-client.ini")
        fake_server(ctx, cini, pw)
        print("A08_MALFORMED_OK")
        return 0
    except Exception as e:
        print("A08_FAIL: %s" % e)
        return 1
    finally:
        ctx.close()


if __name__ == "__main__":
    sys.exit(main())
