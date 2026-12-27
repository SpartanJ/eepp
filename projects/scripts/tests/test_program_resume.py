"""Drive OSC 7577 through an eterm PTY, window snapshot and restored shell."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

from test_harness_session_recovery import BINARY, ROOT, SESSION, descriptor

ECODE = ROOT / 'bin/ecode'
# Built-in trusted rules for the simple UUID form.
TRUSTED_RULES = {'trusted-pi': ('pi', '--session'), 'trusted-omp': ('omp', '-r'),
                 'trusted-claude': ('claude', '--resume'),
                 'trusted-codex': ('codex', 'resume'), 'trusted-codex-standalone': ('codex', 'resume'),
                 'trusted-agy': ('agy', '--conversation'), 'trusted-october': ('october', '--session')}
TRUSTED_EXTENDED = ('october-session-dir', 'docker-agent', 'docker-agent-data-dir',
                    'dsh-daemon', 'dsh-direct')
REJECTED_EXTENDED = ('october-relative-dir', 'docker-agent-extra', 'docker-agent-invalid-id',
                     'dsh-extra-env', 'dsh-wrong-home', 'dsh-wrong-entry', 'dsh-partial-id')
TRUSTED_UUID = '19596d7a-c874-4d6b-8ab5-f7293e98a6cf'
DOCKER_INSTANCE = '0123456789abcdef0123456789abcdef'


def panes(value):
    if isinstance(value, dict):
        if 'working_directory' in value:
            yield value
        for child in value.values():
            yield from panes(child)
    elif isinstance(value, list):
        for child in value:
            yield from panes(child)


@unittest.skipUnless(BINARY.exists() and sys.platform == 'linux' and shutil.which('fish'),
                     'Requires a built eterm, fish and Linux window shutdown signals')
class ProgramResumeTest(unittest.TestCase):
    def test_native_resume_and_legacy_fallback(self):
        for case in ('native', 'native-only', 'clear', 'reject', 'forged', 'disabled',
                     'public-snapshot', 'disguised-record'):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as tmp:
                self.run_case(Path(tmp).resolve(), case)

    def test_trusted_program_policy(self):
        for case in (*TRUSTED_RULES, 'trusted-default', 'wrong-program', 'wrong-path',
                     'extra-args', 'wrong-standalone-program', 'session-path', 'policy-changed'):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as tmp:
                self.run_case(Path(tmp).resolve(), case)

    def test_extended_resume_commands(self):
        for case in (*TRUSTED_EXTENDED, *REJECTED_EXTENDED):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as tmp:
                self.run_case(Path(tmp).resolve(), case)

    def run_case(self, root, case):
        profile = root / 'profile'
        profile.mkdir()
        work = root / 'project space'
        work.mkdir()
        (root / 'transcript').write_text('fixture')
        trusted_cases = (*TRUSTED_RULES, 'wrong-program', 'wrong-path', 'extra-args',
                         'wrong-standalone-program', 'session-path', *TRUSTED_EXTENDED, *REJECTED_EXTENDED)
        if case == 'trusted-default':
            policy = ''
        elif case in trusted_cases:
            policy = 'recover_trusted_programs=true\nrecover_other_programs=false'
        else:
            enabled = str(case != 'disabled').lower()
            policy = f'recover_trusted_programs={enabled}\nrecover_other_programs={enabled}'
        (profile / 'config.cfg').write_text(f'''[terminal]
shell={shutil.which('fish')}
{policy}
recover_harness_sessions={str(case != 'native-only').lower()}
restore_last_session=true
close_on_exit=false
use_custom_working_directory=true
default_working_directory={root}
''')
        launcher_dir = root / 'bin'
        launcher_dir.mkdir()
        fish_config = root / 'xdg' / 'fish'
        fish_config.mkdir(parents=True)
        (fish_config / 'config.fish').write_text('set -gx PATH "$TEST_BIN" $PATH\n'
                                              'function resume-fixture; return 99; end\n'
                                              'if test "$TEST_CAPTURE" = 1\n'
                                              '    command "$TEST_PYTHON" "$TEST_PRODUCER"\n'
                                              'else\n'
                                              '    function __resume_test_prompt --on-event fish_prompt\n'
                                              '        printf ready > "$TEST_PROMPT"\n'
                                              '    end\n'
                                              'end\n')
        for program in ('resume-fixture', 'claude', 'pi', 'omp', 'codex', 'agy', 'october', 'docker-agent', 'dsh'):
            executable = launcher_dir / program
            executable.write_text(f'#!{sys.executable}\n' + '''import hashlib, json, os, sys, time
from pathlib import Path
token = os.environ.get('OSC7577_TOKEN', '')
Path(os.environ['TEST_RESUMED']).write_text(json.dumps({
    'program': Path(sys.argv[0]).name, 'args': sys.argv[1:], 'cwd': os.getcwd(),
    'new_token': bool(token) and hashlib.sha256(token.encode()).hexdigest() != os.environ['TEST_TOKEN_HASH'],
}))
time.sleep(30)
''')
            executable.chmod(0o700)
        argv = ['resume-fixture', '', 'a b', "\"' é ; $(touch injected)"]
        trusted_bin = root / 'trusted-bin'
        trusted_bin.mkdir()
        if case in (*trusted_cases, 'trusted-default'):
            # Shell startup shadows the program on the application's PATH. Only the app's
            # executable should run.
            if case in (*TRUSTED_EXTENDED, *REJECTED_EXTENDED):
                name = 'docker-agent' if case.startswith('docker-agent') else case.split('-')[0]
                option = '--session'
            else:
                default_rule = 'trusted-codex' if case == 'extra-args' else 'trusted-pi'
                name, option = TRUSTED_RULES.get(case, TRUSTED_RULES[default_rule])
            shutil.copy2(launcher_dir / name, trusted_bin / name)
            (launcher_dir / name).write_text('#!/bin/sh\nexit 99\n')
            program = str(launcher_dir / name) if case == 'wrong-path' else name
            if case != 'wrong-program':
                argv = [program, option, TRUSTED_UUID]
            if case == 'extra-args':
                argv += ['--extension', '/tmp/extension.js']
            if case in ('trusted-codex-standalone', 'wrong-standalone-program'):
                argv.append('--no-daemon')
            if case == 'session-path':
                argv[2] = './session.jsonl'
            if name == 'october' and case != 'trusted-october':
                directory = './sessions' if case == 'october-relative-dir' else str(work)
                argv[1:1] = ['--session-dir', directory]
            if name == 'docker-agent':
                argv = [str(trusted_bin / name), 'run', '--resume-instance', DOCKER_INSTANCE]
                if case == 'docker-agent-data-dir':
                    argv[1:1] = ['--data-dir', str(work)]
                if case == 'docker-agent-extra':
                    argv += ['--exec']
                if case == 'docker-agent-invalid-id':
                    argv[-1] = DOCKER_INSTANCE[:-1]
            if name == 'dsh':
                node = trusted_bin / 'node'
                node.write_text(f'#!{sys.executable}\nimport os, sys\nos.execv(sys.argv[1], sys.argv[1:])\n')
                node.chmod(0o700)
                dsh_home = root / 'dsh home'
                dsh_home.mkdir()
                backend = 'direct' if case == 'dsh-direct' else 'daemon'
                argv = ['/usr/bin/env', 'DSH_HOME=' + str(dsh_home), 'DSH_PI_TUI_BACKEND=' + backend,
                        str(node), str(trusted_bin / name), '--profile', 'pi-tui', '--session',
                        'session-' + (TRUSTED_UUID if case == 'dsh-direct' else DOCKER_INSTANCE)]
                if case == 'dsh-extra-env':
                    argv.insert(3, 'EXTRA_FIXTURE=1')
                if case == 'dsh-wrong-home':
                    argv[1] = 'DSH_HOME=' + str(work)
                if case == 'dsh-wrong-entry':
                    argv[4] = str(launcher_dir / name)
                if case == 'dsh-partial-id':
                    argv[-1] = 'session-01234567'
        producer = root / 'producer.py'
        producer.write_text('''import base64, hashlib, json, os, re, sys, time
from pathlib import Path
token = os.environ.get('OSC7577_TOKEN', '')
case = os.environ['TEST_CASE']
if case != 'native-only':
    record = json.loads(os.environ['TEST_FALLBACK'])
    record['owner_pid'] = os.getpid()
    (Path(os.environ['ETERM_HARNESS_DIRECTORY']) / 'active.json').write_text(json.dumps(record))
encode = lambda arg: base64.b64encode(arg.encode()).decode()
now = int(time.time())
def send(fields, at=now, key=token):
    body = f'pid={os.getpid()}:time={at}:{fields}'
    mac = hashlib.sha256((body + ':' + key).encode()).hexdigest()
    # Split the ST so this exercises the PTY parser across write boundaries.
    sys.stdout.write(f'\\x1b]7577;{body}:mac={mac}\\x1b')
    sys.stdout.flush()
    time.sleep(.02)
    print('\\\\', end='', flush=True)
args = ','.join(map(encode, json.loads(os.environ['TEST_ARGV'])))
fields = f'argv={args}:cwd={encode(os.environ["TEST_WORK"])}:future=ignored'
if case == 'forged':
    send(fields, key='different-token')
elif case != 'disabled':
    send(fields)
    send('clear=1', key='different-token')
    send('clear=1', at=now-120)
    if case == 'clear': send('clear=1')
    if case == 'reject': send('argv=invalid:need=future')
Path(os.environ['TEST_READY']).write_text(json.dumps({
    'token_present': bool(token), 'token_valid': bool(re.fullmatch(r'[A-Za-z0-9_-]{22,64}', token)),
    'token_hash': hashlib.sha256(token.encode()).hexdigest(),
}))
time.sleep(30)
''')
        ready, resumed, log_path = (root / name for name in ('ready', 'resumed', 'log'))
        prompt = root / 'prompt'
        env = {key: value for key, value in os.environ.items()
               if not key.startswith('ETERM_HARNESS_') and key not in (
                   'ETERM_RESUME_SESSION', 'ETERM_SHELL_INTEGRATION', 'CLAUDE_CODE_PLUGIN_DIRS')}
        env.update(ETERM_CONFIG_PATH=str(profile), EEPP_RUNTIME='headless',
                   PATH=str(trusted_bin) + os.pathsep + env['PATH'],
                   XDG_CONFIG_HOME=str(root / 'xdg'), OSC7577_TOKEN='inherited-token',
                   TEST_CASE=case, TEST_CAPTURE='1', TEST_BIN=str(launcher_dir), TEST_READY=str(ready),
                   TEST_RESUMED=str(resumed), TEST_PROMPT=str(prompt), TEST_WORK=str(work),
                   TEST_PYTHON=sys.executable,
                   TEST_PRODUCER=str(producer), TEST_ARGV=json.dumps(argv),
                   TEST_FALLBACK=json.dumps(descriptor(root, kind='claude')))
        if case.startswith('dsh-'):
            env['DSH_HOME'] = str(dsh_home)

        def run_until(path):
            with log_path.open('w') as log:
                child = subprocess.Popen([str(BINARY)], env=env, stdout=log, stderr=log)
                try:
                    deadline = time.monotonic() + 8
                    while not path.exists() and child.poll() is None and time.monotonic() < deadline:
                        time.sleep(.02)
                    self.assertTrue(path.exists(), log_path.read_text()[-3000:])
                    # Let the worker drain the report before closing the window.
                    time.sleep(.15)
                    child.send_signal(signal.SIGTERM)
                    child.wait(timeout=8)
                    self.assertEqual(child.returncode, 0, log_path.read_text()[-3000:])
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait()

        run_until(ready)
        token = json.loads(ready.read_text())
        if case == 'disabled' or (case == 'trusted-default' and os.geteuid() == 0):
            self.assertFalse(token['token_present'])
        else:
            self.assertTrue(token['token_valid'])
        snapshot = profile / 'session.json'
        self.assertEqual(snapshot.stat().st_mode & 0o077, 0)
        session = json.loads(snapshot.read_text())
        pane, = panes(session)
        resumed_natively = (case in ('native', 'native-only', *TRUSTED_RULES, *TRUSTED_EXTENDED) or
                            (case == 'trusted-default' and os.geteuid() != 0))
        if resumed_natively or case in ('public-snapshot', 'disguised-record', 'policy-changed'):
            self.assertEqual(pane['program_resume']['argv'], argv)
            self.assertEqual(pane['program_resume']['cwd'], str(work))
            self.assertNotIn('harness_session', pane)
        else:
            self.assertNotIn('program_resume', pane)
            self.assertEqual(pane['harness_session']['session_id'], SESSION)
        if case == 'public-snapshot':
            # An older or manually edited snapshot with unsafe mode may restore its layout
            # and legacy descriptor, but must not execute the saved argv.
            pane['harness_session'] = descriptor(root, kind='claude')
            snapshot.write_text(json.dumps(session))
            snapshot.chmod(0o644)
        elif case == 'disguised-record':
            pane['harness_session'] = pane.pop('program_resume')
            snapshot.write_text(json.dumps(session))
            snapshot.chmod(0o644)
        elif case == 'policy-changed':
            pane['harness_session'] = descriptor(root, kind='claude')
            snapshot.write_text(json.dumps(session))
            config = profile / 'config.cfg'
            text = config.read_text()
            old = next(line for line in text.splitlines() if line.startswith('recover_other_programs='))
            config.write_text(text.replace(old, 'recover_other_programs=false'))
        env.update(TEST_CAPTURE='0', TEST_TOKEN_HASH=token['token_hash'])
        if case == 'disguised-record':
            run_until(prompt)
            self.assertFalse(resumed.exists())
            return
        run_until(resumed)
        result = json.loads(resumed.read_text())
        if resumed_natively:
            launched = argv[4:] if case.startswith('dsh-') else argv
            self.assertEqual(result, dict(program=Path(launched[0]).name, args=launched[1:], cwd=str(work),
                                          new_token=True))
            self.assertFalse((work / 'injected').exists())
        else:
            self.assertEqual(result['program'], 'claude')
            self.assertEqual(result['args'], ['--resume', SESSION])


@unittest.skipUnless(ECODE.exists() and sys.platform == 'linux' and shutil.which('fish'),
                     'Requires a built ecode, fish and Linux window shutdown signals')
class EcodeProgramResumeTest(unittest.TestCase):
    def test_project_resume_uses_only_the_matching_private_snapshot(self):
        for case in ('resume', 'trusted-pi', 'changed-layout', 'public-records'):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as tmp:
                self.run_case(Path(tmp).resolve(), case)

    def run_case(self, root, case):
        profile = root / 'profile'
        project = root / 'project'
        work = project / 'reported cwd'
        work.mkdir(parents=True)
        profile.mkdir()
        fish_config = root / 'xdg' / 'fish'
        fish_config.mkdir(parents=True)
        policy = 'recover_trusted_programs=true' if case == 'trusted-pi' else \
            'recover_trusted_programs=true\nrecover_other_programs=true'
        (profile / 'config.cfg').write_text(f'''[terminal]
shell={shutil.which('fish')}
{policy}
warn_before_closing_tab=false
[workspace]
check_for_updates_at_startup=false
''')
        (fish_config / 'config.fish').write_text('''if test "$TEST_CAPTURE" = 1
    command "$TEST_PYTHON" "$TEST_PRODUCER"
else
    function __resume_test_prompt --on-event fish_prompt
        printf ready > "$TEST_PROMPT"
    end
end
''')
        argv = [sys.executable, '-c', 'import json, os, sys; open(os.environ["TEST_RESULT"], "w")'
                '.write(json.dumps([os.getcwd(), sys.argv[1:]]))', '', 'a; $(echo é)']
        if case == 'trusted-pi':
            pi = root / 'pi'
            pi.write_text(f'#!{sys.executable}\n{argv[2]}\n')
            pi.chmod(0o700)
            argv = [str(pi), '--session', '19596d7a-c874-4d6b-8ab5-f7293e98a6cf']
        producer = root / 'producer.py'
        producer.write_text('''import base64, hashlib, json, os, time
from pathlib import Path
token = os.environ['OSC7577_TOKEN']
encode = lambda text: base64.b64encode(text.encode()).decode()
args = ','.join(map(encode, json.loads(os.environ['TEST_ARGV'])))
body = f'pid={os.getpid()}:time={int(time.time())}:argv={args}:cwd={encode(os.environ["TEST_WORK"])}'
mac = hashlib.sha256((body + ':' + token).encode()).hexdigest()
print(f'\\x1b]7577;{body}:mac={mac}\\x07', end='', flush=True)
Path(os.environ['TEST_READY']).touch()
time.sleep(30)
''')
        ready, prompt, result, log_path = (root / name for name in ('ready', 'prompt', 'result', 'log'))
        env = {key: value for key, value in os.environ.items()
               if not key.startswith('ETERM_') and key != 'CLAUDE_CODE_PLUGIN_DIRS'}
        env.update(ECODE_CONFIG_PATH=str(profile), EEPP_RUNTIME='headless',
                   PATH=str(root) + os.pathsep + env['PATH'],
                   EEPP_INSPECTOR='1', EEPP_INSPECTOR_PORT='0', EEPP_INSPECTOR_TOKEN='ecode-resume-test',
                   XDG_CONFIG_HOME=str(root / 'xdg'), TEST_CAPTURE='1', TEST_PYTHON=sys.executable,
                   TEST_PRODUCER=str(producer), TEST_ARGV=json.dumps(argv), TEST_WORK=str(work),
                   TEST_READY=str(ready), TEST_RESULT=str(result), TEST_PROMPT=str(prompt))

        def run_window(expected, open_terminal=False):
            with log_path.open('w') as log:
                child = subprocess.Popen([str(ECODE), '--folder', str(project)],
                                         env=env, stdout=log, stderr=log)

                def wait_for(predicate):
                    deadline = time.monotonic() + 10
                    while child.poll() is None and time.monotonic() < deadline:
                        if predicate():
                            return
                        time.sleep(.025)
                    self.fail(log_path.read_text()[-3500:])

                try:
                    if open_terminal:
                        def inspector():
                            for line in log_path.read_text().splitlines():
                                if line.startswith('EEPP_INSPECTOR='):
                                    return json.loads(line.split('=', 1)[1])
                            return None

                        wait_for(inspector)
                        run = subprocess.run([sys.executable, str(ROOT / 'projects/scripts/eepp-inspect.py'),
                            '--port', str(inspector()['port']), '--token', env['EEPP_INSPECTOR_TOKEN'],
                            'raw', json.dumps(dict(method='input.key', params=dict(key='t',
                                                       modifiers=['Ctrl', 'Shift'])))],
                            capture_output=True, text=True, timeout=10)
                        self.assertEqual(run.returncode, 0, run.stderr)
                    wait_for(expected.exists)
                    time.sleep(.2)
                    child.send_signal(signal.SIGTERM)
                    child.wait(timeout=10)
                    self.assertEqual(child.returncode, 0, log_path.read_text()[-3500:])
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait()

        run_window(ready, open_terminal=True)
        records, = (profile / 'projects').glob('*.cfg.resume.json')
        self.assertEqual(records.stat().st_mode & 0o077, 0)
        self.assertEqual(json.loads(records.read_text())['records'][0]['argv'], argv)
        layout = records.with_name(records.name.removesuffix('.resume.json'))
        self.assertNotIn('$(echo é)', layout.read_text())
        if case == 'changed-layout':
            text = layout.read_text()
            self.assertIn('"program_resume_index":0', text)
            layout.write_text(text.replace('"program_resume_index":0',
                                           '"title":"Changed","program_resume_index":0'))
        elif case == 'public-records':
            records.chmod(0o644)
        env['TEST_CAPTURE'] = '0'
        expected_args = argv[1:] if case == 'trusted-pi' else argv[3:]
        should_resume = case in ('resume', 'trusted-pi')
        run_window(result if should_resume else prompt)
        if should_resume:
            self.assertEqual(json.loads(result.read_text()), [str(work), expected_args])
        else:
            self.assertFalse(result.exists())
        self.assertFalse(records.exists())


if __name__ == '__main__':
    unittest.main()
