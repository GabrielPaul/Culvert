import os
import re
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

IS_WINDOWS = os.name == "nt"
CREATE_NO_WINDOW = 0x08000000 if IS_WINDOWS else 0
BODY = b"hello-culvert\n"


class TestFailure(AssertionError):
    pass


def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]
    finally:
        s.close()


class _Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(BODY)))
        self.end_headers()
        self.wfile.write(BODY)

    def log_message(self, fmt, *args):
        pass


class Running:
    def __init__(self, proc, out_path, err_path, handles):
        self.proc = proc
        self.out_path = out_path
        self.err_path = err_path
        self._handles = handles

    def stop(self, timeout=5.0):
        if self.proc.poll() is None:
            try:
                self.proc.terminate()
            except Exception:
                pass
            try:
                self.proc.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                try:
                    self.proc.kill()
                except Exception:
                    pass
                try:
                    self.proc.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    pass
        for h in self._handles:
            try:
                h.close()
            except Exception:
                pass

    def text(self, path):
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                return f.read()
        except OSError:
            return ""


class Context:
    def __init__(self, binary, build_dir, case):
        self.binary = binary
        self.build_dir = build_dir
        self.case_dir = os.path.join(build_dir, "early", case)
        os.makedirs(self.case_dir, exist_ok=True)
        self.http_servers = []
        self.processes = []

    # ---------- process ----------
    def _spawn(self, args, name, env=None):
        out_path = os.path.join(self.case_dir, name + ".out")
        err_path = os.path.join(self.case_dir, name + ".err")
        out = open(out_path, "w", encoding="utf-8")
        err = open(err_path, "w", encoding="utf-8")
        e = os.environ.copy()
        if env:
            e.update(env)
        flags = CREATE_NO_WINDOW
        proc = subprocess.Popen(
            args, stdout=out, stderr=err, env=e,
            cwd=self.case_dir, creationflags=flags,
        )
        return Running(proc, out_path, err_path, [out, err])

    def run_cmd(self, args, name, timeout=20.0, env=None):
        r = self._spawn(args, name, env=env)
        try:
            r.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            r.stop()
            raise TestFailure("command timeout: %s" % " ".join(args))
        code = r.proc.returncode
        text_out = r.text(r.out_path)
        text_err = r.text(r.err_path)
        r.stop()
        return code, text_out, text_err

    # ---------- config ----------
    def write_server(self, control_port, clients, passwords, max_pairs=8,
                     name="server.ini"):
        path = os.path.join(self.case_dir, name)
        pass_path = os.path.join(self.case_dir, name + ".pass")
        with open(pass_path, "w", encoding="utf-8") as f:
            for cid in passwords:
                f.write("%s = %s\n" % (cid, passwords[cid]))
        lines = [
            "[server]",
            "listen_addr = 127.0.0.1",
            "control_port = %d" % control_port,
            "max_pairs = %d" % max_pairs,
            "",
            "[clients]",
        ]
        for cid in clients:
            lines.append("%s = 1" % cid)
        lines += [
            "",
            "[auth]",
            "password_file = %s" % os.path.basename(pass_path),
            "",
            "[log]",
            "level = warn",
            "file = %s.log" % name,
            "console = 0",
            "",
        ]
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines))
        return path

    def write_client(self, control_port, client_id, local_port, name):
        path = os.path.join(self.case_dir, name)
        lines = [
            "[server]",
            "addr = 127.0.0.1",
            "port = %d" % control_port,
            "client_id = %s" % client_id,
            "",
            "[auth]",
            "password_env = CV_PASSWORD",
            "",
            "[local]",
            "host = 127.0.0.1",
            "port = %d" % local_port,
            "",
            "[log]",
            "level = warn",
            "file = %s.log" % name,
            "console = 0",
            "",
        ]
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines))
        return path

    # ---------- http ----------
    def start_http(self):
        srv = ThreadingHTTPServer(("127.0.0.1", 0), _Handler)
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        self.http_servers.append(srv)
        return srv.server_address[1]

    def http_get(self, port, timeout=5.0):
        url = "http://127.0.0.1:%d/" % port
        try:
            with urllib.request.urlopen(url, timeout=timeout) as r:
                return r.status, r.read()
        except Exception as e:
            return None, str(e).encode("utf-8", "replace")

    def assert_http(self, port):
        status, body = self.http_get(port)
        if status != 200 or b"hello-culvert" not in body:
            raise TestFailure("HTTP %s:%d failed: %s %r" % (
                "127.0.0.1", port, status, body[:120]))

    # ---------- server ----------
    def start_server(self, ini, client_ids, name="server", timeout=10.0):
        r = self._spawn([self.binary, "server", "-c", ini], name)
        self.processes.append(r)
        deadline = time.time() + timeout
        ports = {}
        while time.time() < deadline:
            text = r.text(r.out_path)
            for cid in client_ids:
                m = re.search(r"CLIENT\s+%s\s+PUBLIC\s+(\d+)" % re.escape(cid),
                              text)
                if m:
                    ports[cid] = int(m.group(1))
            if len(ports) == len(client_ids):
                return r, ports
            if r.proc.poll() is not None:
                raise TestFailure("server exited %s: %s" % (
                    r.proc.returncode, r.text(r.err_path)[-800:]))
            time.sleep(0.05)
        raise TestFailure("server did not publish ports: %s" % (
            r.text(r.out_path)[-800:]))

    def start_server_expect_fail(self, ini, name="bad-server", timeout=8.0):
        r = self._spawn([self.binary, "server", "-c", ini], name)
        self.processes.append(r)
        try:
            r.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            r.stop()
            raise TestFailure("server should have failed but kept running")
        code = r.proc.returncode
        r.stop()
        return code

    # ---------- client ----------
    def spawn_client(self, ini, password, name):
        r = self._spawn([self.binary, "client", "-c", ini], name,
                        env={"CV_PASSWORD": password})
        self.processes.append(r)
        return r

    def start_client(self, ini, password, name, timeout=12.0,
                     min_ready=1):
        r = self.spawn_client(ini, password, name)
        deadline = time.time() + timeout
        while time.time() < deadline:
            text = r.text(r.out_path)
            ready = re.findall(r"CULVERT READY\s+\S+:(\d+)", text)
            if len(ready) >= min_ready:
                return r, int(ready[-1])
            if r.proc.poll() is not None:
                raise TestFailure("client exited %s: %s" % (
                    r.proc.returncode, r.text(r.err_path)[-800:]))
            time.sleep(0.05)
        raise TestFailure("client did not become ready: %s" % (
            r.text(r.err_path)[-800:]))

    def wait_ready(self, r, min_ready, timeout=20.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            ready = re.findall(r"CULVERT READY\s+\S+:(\d+)",
                               r.text(r.out_path))
            if len(ready) >= min_ready:
                return int(ready[-1])
            if r.proc.poll() is not None:
                raise TestFailure("client exited: %s" % (
                    r.text(r.err_path)[-800:]))
            time.sleep(0.05)
        raise TestFailure("client did not reconnect")

    def wait_client_exit(self, r, timeout=25.0):
        try:
            r.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            r.stop()
            raise TestFailure("client did not exit")
        code = r.proc.returncode
        r.stop()
        return code

    def close(self):
        for r in reversed(self.processes):
            r.stop()
        for s in self.http_servers:
            try:
                s.shutdown()
                s.server_close()
            except Exception:
                pass
