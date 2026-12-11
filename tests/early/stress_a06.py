import argparse
import http.client
import os
import secrets
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.dont_write_bytecode = True

from harness import Context, TestFailure, free_port


class Server(ThreadingHTTPServer):
    request_queue_size = 128


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/big"):
            size = 100 * 1024 * 1024
            self.send_response(200)
            self.send_header("Content-Length", str(size))
            self.end_headers()
            chunk = b"x" * (64 * 1024)
            left = size
            while left > 0:
                n = min(left, len(chunk))
                self.wfile.write(chunk[:n])
                left -= n
        else:
            body = b"hello-culvert\n"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    def log_message(self, fmt, *args):
        pass


def get(port, path, timeout=15.0):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
    try:
        conn.request("GET", path)
        r = conn.getresponse()
        body = r.read()
        return r.status, body
    finally:
        conn.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--build-dir", required=True)
    args = ap.parse_args()

    ctx = Context(os.path.abspath(args.binary), os.path.abspath(args.build_dir),
                  "a06")
    httpd = Server(("127.0.0.1", 0), Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    local_port = httpd.server_address[1]
    ids = ["site-a", "site-b", "site-c", "site-d",
           "site-e", "site-f", "site-g", "site-h"]
    passwords = {cid: secrets.token_hex(8) for cid in ids}
    control = free_port()
    try:
        ini = ctx.write_server(control, ids, passwords, max_pairs=8)
        _, ports = ctx.start_server(ini, ids)
        for cid in ids:
            cini = ctx.write_client(control, cid, local_port,
                                    "client-%s.ini" % cid)
            ctx.start_client(cini, passwords[cid], "client-" + cid)

        stop = threading.Event()
        results = []
        lock = threading.Lock()

        def slow():
            try:
                st, body = get(ports[ids[0]], "/big", timeout=30.0)
                with lock:
                    results.append(("slow", st, len(body)))
            except Exception as e:
                with lock:
                    results.append(("slow", None, str(e)))

        def worker(index):
            port = worker_ports[index]
            ok = 0
            for _ in range(10):
                try:
                    st, body = get(port, "/", timeout=10.0)
                    if st == 200 and b"hello-culvert" in body:
                        ok += 1
                except Exception:
                    pass
                time.sleep(1.0)
            with lock:
                results.append(("worker", index, ok))

        worker_ports = [ports[ids[0]]] * 7
        for cid in ids[1:]:
            worker_ports.extend([ports[cid]] * 8)
        slow_t = threading.Thread(target=slow)
        slow_t.start()
        workers = [threading.Thread(target=worker, args=(i,))
                   for i in range(63)]
        for t in workers:
            t.start()
        slow_t.join()
        for t in workers:
            t.join()

        slow_results = [r for r in results if r[0] == "slow"]
        worker_results = [r for r in results if r[0] == "worker"]
        ok = sum(r[2] for r in worker_results)
        print("slow=%r workers_ok=%d/630" % (slow_results, ok))
        if not slow_results or slow_results[0][1] != 200 or \
           slow_results[0][2] != 100 * 1024 * 1024:
            raise TestFailure("100MB transfer failed: %r" % slow_results)
        if ok != 630:
            raise TestFailure("worker requests failed: %d/630" % ok)
        print("A06_STRESS_OK")
        return 0
    finally:
        ctx.close()
        httpd.shutdown()
        httpd.server_close()


if __name__ == "__main__":
    sys.exit(main())
