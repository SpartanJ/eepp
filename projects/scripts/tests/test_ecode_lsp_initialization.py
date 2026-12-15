"""Exercise tab replacement during language-server startup in a live editor."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[3]
ECODE = ROOT / "bin/ecode"
INSPECT = ROOT / "projects/scripts/eepp-inspect.py"
SERVER = Path(__file__).with_name("fixtures") / "delayed_lsp.py"


@unittest.skipUnless(sys.platform == "linux" and ECODE.is_file(),
                     "Requires a Linux release build of ecode")
class LSPInitializationTest(unittest.TestCase):
    def test_close_and_immediately_reopen_during_initialization(self):
        for release_after_reopen in (False, True):
            with self.subTest(release_after_reopen=release_after_reopen):
                with tempfile.TemporaryDirectory(prefix="ecode-lsp-init-") as tmp:
                    self.run_case(Path(tmp), release_after_reopen)

    def run_case(self, root, release_after_reopen):
        profile = root / "profile"
        plugins = profile / "plugins"
        plugins.mkdir(parents=True)
        project = root / "project"
        project.mkdir()
        source = project / "document.cpp"
        source.write_text("int original_symbol;\n\n\n\n\n")
        fixture = root / "server.py"
        shutil.copyfile(SERVER, fixture)
        fixture.chmod(0o700)
        (profile / "config.cfg").write_text("""[plugins]
git=0
linter=0
spellchecker=0
xmltools=0
autocomplete=0
lspclient=1
autoformatter=0
debugger=0
aiassistant=0

[editor]
code_folding_enabled=1

[workspace]
session_snapshot=0
check_for_updates_at_startup=0
""")
        (plugins / "lspclient.json").write_text(json.dumps({
            "config": {"semantic_highlighting": True},
            "servers": [{"name": "clangd", "language": "cpp", "file_patterns": ["%.cpp$"],
                         "command": str(fixture), "command_parameters": ""}],
        }))
        log = root / "ecode.log"
        events = root / "lsp.log"
        release = root / "initialize"
        token = "ecode-lsp-initialization-test"
        env = dict(os.environ, EEPP_RUNTIME="headless", EEPP_MSAA="0",
                   EEPP_INSPECTOR="1", EEPP_INSPECTOR_PORT="0", EEPP_INSPECTOR_TOKEN=token,
                   ECODE_TEST_LSP_LOG=str(events), ECODE_TEST_LSP_READY=str(release))
        with log.open("w") as output:
            child = subprocess.Popen([str(ECODE), "--log-level=debug", "--verbose",
                                      "--disable-file-logs", "--profile", str(profile),
                                      "--folder", str(project), "--file", str(source)],
                                     env=env, stdout=output, stderr=output)

        def journal():
            return events.read_text().splitlines() if events.exists() else []

        def wait_for(predicate, description):
            deadline = time.monotonic() + 8
            while child.poll() is None and time.monotonic() < deadline:
                if predicate():
                    return
                time.sleep(.025)
            self.fail(f"{description}\nLSP events: {journal()}\n{log.read_text()[-5000:]}")

        try:
            wait_for(lambda: "initialize" in journal() and "App Ready" in log.read_text(),
                     "The initial editor and delayed server should start")
            endpoint = next(json.loads(line.split("=", 1)[1])
                            for line in log.read_text().splitlines()
                            if line.startswith("EEPP_INSPECTOR="))

            def inspect(*args, closing=False):
                result = subprocess.run(
                    [sys.executable, str(INSPECT), "--port", str(endpoint["port"]),
                     "--token", token, *args], text=True, capture_output=True, timeout=5)
                if closing and "inspector disconnected" in result.stderr:
                    return None
                self.assertEqual(result.returncode, 0, result.stderr)
                return json.loads(result.stdout)["result"]

            inspect("key", "w", "--modifiers", "Ctrl")
            source.write_text("int reopened_symbol;\n\n\n\n\n")
            if not release_after_reopen:
                release.touch()
            inspect("key", "t", "--modifiers", "Ctrl", "Alt", "Shift")
            if release_after_reopen:
                wait_for(lambda: log.read_text().count(f'Document "{source}" loaded') >= 2,
                         "The closed file should reopen while initialization is delayed")
                self.assertEqual(journal(), ["initialize"])
                release.touch()

            wait_for(lambda: "open reopened_symbol" in journal(), "The server should see the reopen")
            inspect("key", "p", "--modifiers", "Ctrl", "Shift")
            wait_for(lambda: any(node.get("text") == "reopened_symbol" for node in
                                 inspect("query", "#locate_bar_table *", "--properties",
                                         "content.text")["nodes"]),
                     "The symbol picker should show the reopened document")
            wait_for(lambda: {"foldingRange reopened_symbol", "full reopened_symbol"}
                     .issubset(journal()), "The reopened document should receive both providers")
            wait_for(lambda: "LSPDocumentClient::highlight took" in log.read_text(),
                     "Semantic tokens should be applied to the reopened editor")
            messages = journal()
            closed = messages.index("close original_symbol")
            self.assertLess(messages.index("open original_symbol"), closed)
            self.assertLess(closed, messages.index("open reopened_symbol"))
            self.assertFalse(any(event.startswith("rejected ") for event in messages), messages)
            inspect("key", "Escape")
            inspect("key", "q", "--modifiers", "Ctrl", "Shift", closing=True)
            self.assertEqual(child.wait(timeout=8), 0, log.read_text()[-5000:])
        finally:
            release.touch()
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
