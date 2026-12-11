import argparse
import os
import secrets
import sys
import time

sys.dont_write_bytecode = True

from harness import Context, TestFailure, free_port


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--build-dir", required=True)
    args = ap.parse_args()
    ctx = Context(os.path.abspath(args.binary), os.path.abspath(args.build_dir),
                  "a18")
    sid = "site-a"
    pw = secrets.token_hex(8)
    control = free_port()
    http_port = ctx.start_http()
    ini = ctx.write_server(control, [sid], {sid: pw})
    srv, ports = ctx.start_server(ini, [sid], name="server")
    cini = ctx.write_client(control, sid, http_port, "client.ini")
    client, public = ctx.start_client(cini, pw, "client-0")
    ctx.assert_http(public)
    try:
        for i in range(3):
            client.stop()
            time.sleep(0.3)
            client, p = ctx.start_client(cini, pw, "client-%d" % (i + 1))
            if p != public:
                raise TestFailure("client reconnect changed public port")
            ctx.assert_http(public)
        srv.stop()
        time.sleep(0.5)
        srv, ports = ctx.start_server(ini, [sid], name="server-restarted")
        new_public = ports[sid]
        if new_public == public:
            raise TestFailure("server restart reused public port")
        got = ctx.wait_ready(client, min_ready=2, timeout=30.0)
        if got != new_public:
            raise TestFailure("client did not use new public port")
        ctx.assert_http(new_public)
        status, _ = ctx.http_get(public)
        if status == 200:
            raise TestFailure("old public port still serves")
        print("A18_RECONNECT_RESTART_OK")
        return 0
    except Exception as e:
        print("A18_FAIL: %s" % e)
        return 1
    finally:
        client.stop()
        ctx.close()


if __name__ == "__main__":
    sys.exit(main())
