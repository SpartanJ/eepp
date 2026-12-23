"""Close eefm tabs while their listings and item counts are still arriving in a live window."""

import contextlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[3]
EEFM = ROOT / "bin/eefm"


@unittest.skipUnless(sys.platform in ("linux", "darwin") and EEFM.is_file(),
                     "Requires a release build of eefm")
class CloseTabTest(unittest.TestCase):
    def test_close_tab_with_pending_updates(self):
        with tempfile.TemporaryDirectory(prefix="eefm-close-tab-") as tmp:
            root = Path(tmp)
            files = root / "files"
            for index in range(1000):
                folder = files / f"Folder {index}"
                folder.mkdir(parents=True)
                (folder / "file.txt").write_text("text")
            pending = 0
            # Each delay lands the close at another point of the listing and its item counts.
            for delay in ("0ms", "2ms", "4ms", "8ms", "16ms"):
                with self.subTest(delay=delay):
                    pending += self.run_case(root, files, delay)
            self.assertGreater(pending, 0, "Every tab was closed after all of its updates")

    def run_case(self, root, files, delay):
        """Returns how many tabs were closed with a listing or an item count pending."""
        modifier = "Meta" if sys.platform == "darwin" else "Ctrl"
        env = dict(os.environ, EEPP_INSPECTOR="1", EEPP_INSPECTOR_TOKEN="close-tab-test",
                   EEPP_MSAA="0", LANG="C.UTF-8")
        env.update({"EEPP_RUNTIME": "native", "EEPP_WINDOW_HIDDEN": "1"}
                   if sys.platform == "darwin" else {"EEPP_RUNTIME": "headless"})
        log = root / "eefm.log"
        with tempfile.TemporaryDirectory(dir=root) as profile, log.open("w") as output:
            app = subprocess.Popen([EEFM, "--profile", profile, files], env=env,
                                   stdout=output, stderr=output)
            try:
                with self.connect(app, log) as connection, connection.makefile("rw") as stream:
                    self.call(stream, "session.connect", protocolVersion=1,
                              token="close-tab-test")
                    tabs = {"selector": ".pane_tabs tab", "limit": 1}
                    initial = self.call(stream, "ui.query", **tabs)["total"]
                    self.assertGreater(initial, 0)
                    pending = 0
                    for _ in range(5):
                        result = self.call(stream, "session.batch", commands=[
                            {"method": "input.key", "delay": delay, "return": False,
                             "params": {"key": "T", "modifiers": [modifier]}},
                            {"name": "opened", "method": "ui.query", "params": tabs},
                            {"name": "status", "method": "ui.query",
                             "params": {"selector": ".pane.active .pane_status"}},
                            {"name": "cells", "method": "ui.query",
                             "params": {"selector": ".pane.active tableview::cell *",
                                        "limit": 1000}},
                            {"method": "input.key", "return": False,
                             "params": {"key": "W", "modifiers": [modifier]}},
                            {"method": "session.nextFrame", "return": False,
                             "params": {"count": 5}},
                            {"name": "closed", "method": "ui.query", "params": tabs}])["results"]
                        self.assertEqual(result["opened"]["total"], initial + 1)
                        self.assertEqual(result["closed"]["total"], initial)
                        cells = [cell.get("text", "") for cell in result["cells"]["nodes"]]
                        folders = sum(bool(re.fullmatch(r"Folder \d+", cell)) for cell in cells)
                        counts = sum(bool(re.fullmatch(r"\d+ items?", cell)) for cell in cells)
                        loading = "Loading" in result["status"]["nodes"][0]["text"]
                        pending += loading or counts < folders
                    # The last tab of the first pane is replaced with those of the second one, and
                    # closing the last tab of the window quits.
                    with contextlib.suppress(EOFError, ConnectionError):
                        for _ in range(2):
                            self.call(stream, "session.batch", commands=[
                                {"method": "input.key", "return": False,
                                 "params": {"key": "W", "modifiers": [modifier]}},
                                {"method": "session.nextFrame", "return": False,
                                 "params": {"count": 5}}])
                self.assertEqual(app.wait(timeout=10), 0, log.read_text())
                return pending
            except (EOFError, ConnectionError):
                app.wait(timeout=10)
                self.fail(f"eefm exited with {app.returncode}:\n{log.read_text()}")
            finally:
                if app.poll() is None:
                    app.terminate()
                app.wait(timeout=10)

    def connect(self, app, log):
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and app.poll() is None:
            if match := re.search(r"EEPP_INSPECTOR=(\{.*\})\n", log.read_text()):
                endpoint = json.loads(match[1])
                return socket.create_connection((endpoint["host"], endpoint["port"]), timeout=20)
            time.sleep(0.05)
        self.fail(f"The inspector did not start:\n{log.read_text()}")

    def call(self, stream, method, **params):
        stream.write(json.dumps({"id": 1, "method": method, "params": params}) + "\n")
        stream.flush()
        while line := stream.readline():
            response = json.loads(line)
            if response.get("id") == 1:
                self.assertNotIn("error", response)
                return response["result"]
        raise EOFError


if __name__ == "__main__":
    unittest.main()
