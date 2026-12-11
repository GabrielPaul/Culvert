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
                  "a07")
    sid = "site-a"
    password = secrets.token_hex(8)
    control = free_port()
    http_port = ctx.start_http()
    ini = ctx.write_server(control, [sid], {sid: password})
    srv, ports = ctx.start_server(ini, [sid], name="server-0")
    cini = ctx.write_client(control, sid, http_port, "client.ini")
    client, public = ctx.start_client(cini, password, "client")
    ctx.assert_http(public)
    last_public = public
    ready_count = 1
    try:
        for i in range(3):
            srv.stop()
            print("cycle %d: server down for 10s" % (i + 1))
            time.sleep(10.0)
            t0 = time.time()
            srv, ports = ctx.start_server(ini, [sid],
                                           name="server-%d" % (i + 1))
            new_public = ports[sid]
            if new_public == last_public:
                raise TestFailure("server restart reused public port %d"
                                  % new_public)
            ready_count += 1
            got = ctx.wait_ready(client, min_ready=ready_count, timeout=30.0)
            elapsed = time.time() - t0
            print("cycle %d: ready=%d elapsed=%.2fs old=%d new=%d"
                  % (i + 1, got, elapsed, last_public, new_public))
            if got != new_public:
                raise TestFailure("client did not use new public port")
            if elapsed > 30.0:
                raise TestFailure("reconnect took %.2fs > 30s" % elapsed)
            ctx.assert_http(new_public)
            last_public = new_public
        print("A07_RECONNECT_OK")
        return 0
    except Exception as e:
        print("A07_FAIL: %s" % e)
        return 1
    finally:
        client.stop()
        ctx.close()


if __name__ == "__main__":
    sys.exit(main())
