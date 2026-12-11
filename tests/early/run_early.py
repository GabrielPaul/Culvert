import argparse
import concurrent.futures
import os
import secrets
import sys
import time

sys.dont_write_bytecode = True

from harness import Context, TestFailure, free_port


def case_t1(ctx):
    code, out, err = ctx.run_cmd([ctx.binary, "-V"], "version")
    if code != 0 or "culvert" not in out.lower():
        raise TestFailure("culvert -V failed: %s %s" % (out, err))
    code, out, err = ctx.run_cmd([ctx.binary, "client", "-h"], "client-help")
    if code != 0 or "client -c" not in out:
        raise TestFailure("client -h failed: %s %s" % (out, err))
    code, out, err = ctx.run_cmd([ctx.binary, "server", "-h"], "server-help")
    if code != 0 or "server -c" not in out:
        raise TestFailure("server -h failed: %s %s" % (out, err))


def case_t2(ctx):
    http_port = ctx.start_http()
    control = free_port()
    sid = "site-a"
    password = secrets.token_hex(8)
    ini = ctx.write_server(control, [sid], {sid: password})
    _, ports = ctx.start_server(ini, [sid])
    client_ini = ctx.write_client(control, sid, http_port, "client-a.ini")
    ctx.start_client(client_ini, password, "client-a")
    ctx.assert_http(ports[sid])


def _expect_client_exit(ctx, ini, password, name, timeout=25.0):
    r = ctx.spawn_client(ini, password, name)
    code = ctx.wait_client_exit(r, timeout=timeout)
    if code != 4:
        raise TestFailure("%s exit=%s, expected 4: %s" % (
            name, code, r.text(r.err_path)[-500:]))


def case_t3(ctx):
    http_port = ctx.start_http()
    control = free_port()
    a, b = "site-a", "site-b"
    pa, pb = secrets.token_hex(8), secrets.token_hex(8)
    ini = ctx.write_server(control, [a, b], {a: pa, b: pb})
    _, ports = ctx.start_server(ini, [a, b])

    wrong = ctx.write_client(control, a, http_port, "wrong.ini")
    _expect_client_exit(ctx, wrong, secrets.token_hex(8), "wrong")

    cross = ctx.write_client(control, a, http_port, "cross.ini")
    _expect_client_exit(ctx, cross, pb, "cross")

    unknown = ctx.write_client(control, "site-x", http_port, "unknown.ini")
    _expect_client_exit(ctx, unknown, secrets.token_hex(8), "unknown")

    ok = ctx.write_client(control, a, http_port, "ok.ini")
    ctx.start_client(ok, pa, "ok")
    ctx.assert_http(ports[a])


def case_t4(ctx):
    http_port = ctx.start_http()
    control = free_port()
    sid = "site-a"
    password = secrets.token_hex(8)
    ini = ctx.write_server(control, [sid], {sid: password})
    _, ports = ctx.start_server(ini, [sid])
    public = ports[sid]
    cini = ctx.write_client(control, sid, http_port, "client-a.ini")
    c1, p1 = ctx.start_client(cini, password, "client-1")
    if p1 != public:
        raise TestFailure("client got %d, server published %d" % (p1, public))
    ctx.assert_http(public)
    c1.stop()
    current = c1
    for i in range(3):
        time.sleep(0.3)
        current, p2 = ctx.start_client(cini, password, "client-2-%d" % i)
        if p2 != public:
            raise TestFailure("public port changed after reconnect %d: %d -> %d"
                              % (i + 1, public, p2))
        ctx.assert_http(public)


def case_t5(ctx):
    http_port = ctx.start_http()
    control = free_port()
    sid = "site-a"
    password = secrets.token_hex(8)
    ini = ctx.write_server(control, [sid], {sid: password})
    s1, ports1 = ctx.start_server(ini, [sid], name="server-1")
    p1 = ports1[sid]
    cini = ctx.write_client(control, sid, http_port, "client-a.ini")
    c, _ = ctx.start_client(cini, password, "client")
    ctx.assert_http(p1)
    s1.stop()
    time.sleep(0.3)
    s2, ports2 = ctx.start_server(ini, [sid], name="server-2")
    p2 = ports2[sid]
    if p2 == p1:
        raise TestFailure("server restart reused the same public port %d" % p1)
    p3 = ctx.wait_ready(c, min_ready=2, timeout=25.0)
    if p3 != p2:
        raise TestFailure("client reconnected to %d, expected %d" % (p3, p2))
    ctx.assert_http(p2)
    status, _ = ctx.http_get(p1)
    if status == 200:
        raise TestFailure("old public port %d still serves" % p1)


def case_t6(ctx):
    http_port = ctx.start_http()
    control = free_port()
    ids = ["site-a", "site-b", "site-c", "site-d",
           "site-e", "site-f", "site-g", "site-h"]
    passwords = {cid: secrets.token_hex(8) for cid in ids}
    ini = ctx.write_server(control, ids, passwords, max_pairs=8)
    _, ports = ctx.start_server(ini, ids)

    clients = {}
    for cid in ids:
        cini = ctx.write_client(control, cid, http_port, "client-%s.ini" % cid)
        c, p = ctx.start_client(cini, passwords[cid], "client-" + cid)
        if p != ports[cid]:
            raise TestFailure("%s port %d != %d" % (cid, p, ports[cid]))
        clients[cid] = c

    jobs = [(cid, ports[cid]) for cid in ids for _ in range(8)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=64) as ex:
        results = list(ex.map(lambda item: ctx.http_get(item[1]), jobs))
    bad = [(jobs[i][0], results[i][0], results[i][1][:80])
           for i in range(len(results))
           if results[i][0] != 200 or b"hello-culvert" not in results[i][1]]
    if bad:
        raise TestFailure("8x8 failures: %r" % bad[:5])

    clients[ids[0]].stop()
    time.sleep(0.7)
    status, _ = ctx.http_get(ports[ids[0]], timeout=3.0)
    if status == 200:
        raise TestFailure("stopped client %s still serves" % ids[0])
    for cid in ids[1:]:
        ctx.assert_http(ports[cid])


def case_t7(ctx):
    control = free_port()
    a, b = "site-a", "site-b"
    pa, pb = secrets.token_hex(8), secrets.token_hex(8)
    missing = ctx.write_server(control, [a, b], {a: pa},
                               name="missing.ini")
    code = ctx.start_server_expect_fail(missing, name="missing")
    if code == 0:
        raise TestFailure("missing credential server exited 0")

    duplicate = ctx.write_server(control, [a, b],
                                 {a: pb, b: pb},
                                 name="duplicate.ini")
    code = ctx.start_server_expect_fail(duplicate, name="duplicate")
    if code == 0:
        raise TestFailure("duplicate password server exited 0")

    dup_clients = os.path.join(ctx.case_dir, "dup-clients.ini")
    with open(os.path.join(ctx.case_dir, "duplicate.ini.pass"), "r",
              encoding="utf-8") as f:
        dup_pass = f.read()
    with open(os.path.join(ctx.case_dir, "dup-clients.pass"), "w",
              encoding="utf-8") as f:
        f.write(dup_pass)
    with open(dup_clients, "w", encoding="utf-8") as f:
        f.write("[server]\nlisten_addr = 127.0.0.1\n")
        f.write("control_port = %d\n" % free_port())
        f.write("[clients]\nsite-a = 1\nsite-a = 1\n")
        f.write("[auth]\npassword_file = dup-clients.pass\n")
    code = ctx.start_server_expect_fail(dup_clients, name="dup-clients")
    if code == 0:
        raise TestFailure("duplicate client_id config exited 0")

    good = ctx.write_server(control, [a], {a: pa}, name="good.ini")
    ctx.start_server(good, [a], name="good-server")
    unknown = ctx.write_client(control, "site-x", free_port(), "unknown.ini")
    _expect_client_exit(ctx, unknown, secrets.token_hex(8), "unknown-client")


def case_t8(ctx):
    http_port = ctx.start_http()
    control = free_port()
    sid = "site-a"
    password = secrets.token_hex(8)
    ini = ctx.write_server(control, [sid], {sid: password})
    _, ports = ctx.start_server(ini, [sid])
    cini = ctx.write_client(control, sid, http_port, "client.ini")
    for i in range(10):
        c, p = ctx.start_client(cini, password, "client-%d" % i)
        if p != ports[sid]:
            raise TestFailure("iteration %d got port %d, expected %d"
                              % (i, p, ports[sid]))
        ctx.assert_http(ports[sid])
        c.stop()
        time.sleep(0.1)


CASES = {
    "t1": case_t1,
    "t2": case_t2,
    "t3": case_t3,
    "t4": case_t4,
    "t5": case_t5,
    "t6": case_t6,
    "t7": case_t7,
    "t8": case_t8,
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--case", required=True, choices=sorted(CASES))
    ap.add_argument("--binary", default=None)
    ap.add_argument("--build-dir", default="build")
    args = ap.parse_args()

    binary = args.binary
    if binary is None:
        exe = "culvert.exe" if os.name == "nt" else "culvert"
        binary = os.path.join(args.build_dir, exe)
    if not os.path.isfile(binary):
        print("binary not found: %s" % binary)
        return 1

    ctx = Context(os.path.abspath(binary), os.path.abspath(args.build_dir),
                  args.case)
    try:
        CASES[args.case](ctx)
        print("PASS %s" % args.case)
        return 0
    except Exception as e:
        print("FAIL %s: %s" % (args.case, e))
        print("logs: %s" % ctx.case_dir)
        for name in sorted(os.listdir(ctx.case_dir)):
            if name.endswith(".err"):
                path = os.path.join(ctx.case_dir, name)
                try:
                    with open(path, "r", encoding="utf-8",
                              errors="replace") as f:
                        text = f.read().strip()
                    if text:
                        print("--- %s ---\n%s" % (name, text[-1500:]))
                except OSError:
                    pass
        return 1
    finally:
        ctx.close()


if __name__ == "__main__":
    sys.exit(main())
