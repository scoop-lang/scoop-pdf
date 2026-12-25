"""Temporary inputs for the native PDF tests. No private material enters the checkout."""

import http.server
import json
import os
import re
import shutil
import subprocess
import tempfile
import threading
from contextlib import ExitStack, contextmanager
from pathlib import Path
from uuid import uuid4


@contextmanager
def identity(project):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        shutil.copyfile(
            project / "src/scoop.pdf.signature/tests/original.pdf",
            root / "original.pdf",
        )
        subprocess.run(
            [
                "openssl",
                "req",
                "-x509",
                "-newkey",
                "rsa:2048",
                "-days",
                "1",
                "-subj",
                "/CN=Ephemeral PDF integration",
                "-passout",
                "pass:ephemeral",
                "-keyout",
                "key.pem",
                "-out",
                "cert.pem",
            ],
            check=True,
            cwd=root,
            stderr=subprocess.PIPE,
        )
        yield str(root)


@contextmanager
def origin(project):
    data = (project / "src/scoop.pdf.remote/tests/linearized.pdf").read_bytes()
    transfers = []

    class RangeServer(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            match = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
            if self.headers.get("Accept-Encoding") != "identity":
                return self.send_error(400, "expected identity encoding")
            if self.path == "/ignore" or not match:
                self.send_response(200)
                payload = data
            else:
                start, end = map(int, match.groups())
                end = min(end, len(data) - 1)
                if not 0 <= start <= end:
                    return self.send_error(416)
                if start and self.headers.get("If-Match") != '"v1"':
                    return self.send_error(428)
                if start and self.path == "/changed":
                    return self.send_error(412)
                self.send_response(206)
                payload = data[start : end + 1]
                if self.path == "/wrong":
                    start += 1
                if self.path == "/truncated":
                    payload = payload[:-1]
                self.send_header("ETag", 'W/"v1"' if self.path == "/weak" else '"v1"')
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
                if self.path == "/file":
                    transfers.append(len(payload))
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), RangeServer) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}"
        finally:
            server.shutdown()
            thread.join()
        if not 0 < sum(transfers) < len(data):
            raise AssertionError(f"first page did not use sparse reads: {transfers}")
        print(f"HTTP first page: {sum(transfers)} / {len(data)} bytes")


@contextmanager
def test_environment(project):
    with identity(project) as pem, origin(project) as url:
        yield dict(os.environ, SCOOP_PDF_TEST_IDENTITY=pem, SCOOP_PDF_TEST_ORIGIN=url)


def run_android_tests(device, products):
    """Run the linked suites with a device loopback port and disposable PEM files."""

    def adb(*args, **kwargs):
        return subprocess.run(
            ["adb", "-s", device, *args], check=True, text=True, **kwargs
        )

    folder = "/data/local/tmp/scoop-pdf-" + uuid4().hex
    with identity(Path.cwd()) as pem, origin(Path.cwd()) as url, ExitStack() as cleanup:
        host_port = url.rsplit(":", 1)[1]
        port = int(
            adb("reverse", "tcp:0", f"tcp:{host_port}", capture_output=True).stdout
        )
        cleanup.callback(adb, "reverse", "--remove", f"tcp:{port}")
        adb("shell", "mkdir", folder)
        cleanup.callback(adb, "shell", "rm", "-r", folder)
        adb("push", pem + "/.", folder)
        for binary in products:
            adb("push", binary, folder + "/suite")
            try:
                adb(
                    "shell",
                    f"cd {folder} && chmod 700 suite && "
                    f"SCOOP_PDF_TEST_IDENTITY={folder} "
                    f"SCOOP_PDF_TEST_ORIGIN=http://127.0.0.1:{port} "
                    f"SCOOP_TEST_RUN_DIR={folder} SCOOP_TEST_NOCAPTURE=1 ./suite",
                    timeout=300,
                )
            except subprocess.CalledProcessError:
                adb("shell", "cat", folder + "/events.jsonl")
                raise
            events = adb("shell", "cat", folder + "/events.jsonl", capture_output=True)
            cases = [json.loads(line) for line in events.stdout.splitlines()]
            count = sum(e["event"] == "end" for e in cases)
            if not count or cases[-1]["event"] != "complete":
                raise AssertionError(f"Incomplete test run: {binary.name}")
            print(f"{binary.name}: {count} tests passed", flush=True)
        # The signing case skips when the host fixture is not installed.
        adb("shell", "test", "-s", folder + "/countersigned.pdf")
