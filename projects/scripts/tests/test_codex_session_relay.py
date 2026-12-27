"""Black-box transport/selection checks against the native CLI, without accounts or model calls."""
import json
import os
from pathlib import Path
import signal
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from test_harness_session_recovery import ASSETS, BINARY, SESSION, descriptor, environment

OTHER=SESSION[:-1]+'0'


def frame(value,masked=False,opcode=1,final=True):
    data=json.dumps(value).encode() if isinstance(value,dict) else value
    size=len(data)
    header=bytes([(128 if final else 0)|opcode,(128 if masked else 0)|(size if size<126 else 126 if size<65536 else 127)])
    if size>=126: header+=struct.pack('!H' if size<65536 else '!Q',size)
    if masked:
        mask=b'abcd'
        return header+mask+bytes(c^mask[i%4] for i,c in enumerate(data))
    return header+data


def exact(sock,count):
    value=b''
    while len(value)<count:
        chunk=sock.recv(count-len(value))
        if not chunk: raise EOFError('closed transport')
        value+=chunk
    return value


def message(sock):
    result=b''
    while True:
        first,second=exact(sock,2);size=second&127
        if size==126: size=struct.unpack('!H',exact(sock,2))[0]
        elif size==127: size=struct.unpack('!Q',exact(sock,8))[0]
        mask=exact(sock,4) if second&128 else None
        data=exact(sock,size)
        if mask: data=bytes(c^mask[i%4] for i,c in enumerate(data))
        if first&15>=8: continue
        result+=data
        if first&128: return json.loads(result)


def header(sock):
    data=b''
    while not data.endswith(b'\r\n\r\n'): data+=exact(sock,1)
    return data


def mock_client():
    """The fixture only talks to its test server; it never launches an actual Codex process."""
    args=sys.argv[1:]
    if os.environ.get('TEST_REPORT_LAUNCH'):
        print(json.dumps(dict(args=args,cwd=os.getcwd())),flush=True)
        return
    if args==['app-server','daemon','start']:
        root=Path(os.environ['TEST_RECORD_DIRECTORY'])
        with (root/'daemon-started').open('a') as log: log.write('start\n')
        if os.environ.get('TEST_DAEMON_BACKGROUND'):
            sys.exit(int(os.environ.get('TEST_DAEMON_STATUS','0')))
        deadline=time.monotonic()+5
        while not (root/'daemon-ready').exists() and time.monotonic()<deadline: time.sleep(.01)
        assert (root/'daemon-ready').exists()
        return
    if not args or args[0]!='--remote' or not os.environ.get('ETERM_CODEX_RELAY_TOKEN'):
        print(json.dumps(args),flush=True)
        return
    remote=args[1]
    # A loopback --remote connection must explicitly retain this local launch's cwd.
    assert args[4:6]==['--cd',os.environ['TEST_EXPECT_CWD']],args
    from urllib.parse import urlparse
    parsed=urlparse(remote);endpoint=(parsed.hostname,parsed.port)
    probe=socket.socket(socket.AF_INET,socket.SOCK_STREAM);probe.connect(endpoint);probe.close()
    def connect():
        sock=socket.socket(socket.AF_INET,socket.SOCK_STREAM);sock.settimeout(5);sock.connect(endpoint)
        sock.sendall(b'GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nAuthorization: Bearer '+os.environ['ETERM_CODEX_RELAY_TOKEN'].encode()+b'\r\n\r\n')
        assert header(sock).split(b'\r\n')[0].split()[1]==b'101'
        return sock
    first=connect()
    value=json.dumps({'id':1,'method':'thread/resume','params':{
        'threadId':SESSION,'cwd':os.environ['TEST_RECORD_DIRECTORY']}}).encode()
    # Exercise fragmented, masked requests with an interleaved control frame.
    first.sendall(frame(value[:11],True,final=False)+frame(b'ping',True,opcode=9)+frame(value[11:],True,opcode=0))
    assert message(first)['result']['thread']['id']==SESSION
    active=Path(os.environ['TEST_RECORD_DIRECTORY'])/'active.json'
    assert json.loads(active.read_text())['session_id']==SESSION
    second=connect()
    # A server request with ID 1 must not consume the pending client request with ID 1.
    second.sendall(frame({'id':1,'method':'thread/resume','params':{'threadId':'missing'}},True))
    approval=message(second)
    assert approval['method']=='item/commandExecution/requestApproval'
    assert active.read_text()==''
    second.sendall(frame({'id':1,'result':{'decision':'decline'}},True))
    assert 'error' in message(second)
    # Failed selection on B restores A's confirmed conversation, not B's empty local state.
    assert json.loads(active.read_text())['session_id']==SESSION
    second.sendall(frame({'id':2,'method':'thread/fork','params':{'threadId':OTHER}},True))
    assert message(second)['result']['thread']['id']==OTHER
    assert message(first)['result']['thread']['id']==SESSION
    assert json.loads(active.read_text())['session_id']==OTHER
    # Codex 0.180.0 starts a temporary thread to generate a title for the current chat.
    second.sendall(frame({'id':'temporary-structured-fixture','method':'thread/start',
                          'params':{'ephemeral':True,'threadSource':'thread_title'}},True))
    assert message(second)['method']=='fixture/titlePending'
    assert json.loads(active.read_text())['session_id']==OTHER
    second.sendall(frame({'id':97,'method':'fixture/release'},True))
    assert message(second)['result']['thread']['ephemeral']
    assert json.loads(active.read_text())['session_id']==OTHER
    second.sendall(frame({'id':3,'method':'thread/start','params':{'ephemeral':True}},True))
    assert message(second)['result']['thread']['ephemeral']
    assert active.read_text()==''
    second.sendall(frame({'id':4,'method':'thread/resume','params':{'threadId':OTHER}},True))
    assert message(second)['result']['thread']['id']==OTHER
    approval=message(second)
    assert approval['method']=='item/commandExecution/requestApproval'
    second.sendall(frame({'id':7,'result':{'decision':'decline'}},True))
    # Observe bounded metadata without truncating the actual transport or poisoning later RPCs.
    # An unobservable outcome saves no session: the daemon may already have switched threads.
    second.sendall(frame({'id':5,'method':'thread/resume','params':{'threadId':'oversized'}},True))
    assert len(message(second)['result']['padding'])==8*1024*1024
    assert active.read_text()==''
    def select(request_id,selected):
        second.sendall(frame({'id':request_id,'method':'thread/resume','params':{'threadId':selected}},True))
        assert message(second)['result']['thread']['id']==selected
        assert json.loads(active.read_text())['session_id']==selected
    select(6,SESSION)
    def interrupted():
        sock=connect()
        sock.sendall(frame({'id':1,'method':'thread/resume','params':{'threadId':'interrupted'}},True))
        assert message(sock)['method']=='fixture/selectionPending'
        assert active.read_text()==''
        return sock
    # A selection interrupted by closing its connection is equally unconfirmed.
    pending=interrupted();pending.close()
    time.sleep(.15)
    assert active.read_text()==''
    pending=interrupted()
    select(8,OTHER)
    pending.close()
    # Closing an older connection cannot roll back a newer confirmed selection.
    time.sleep(.15)
    assert json.loads(active.read_text())['session_id']==OTHER
    # Overlapping selections: the older one succeeds after the newer was requested, then the newer
    # fails. The daemon is on the older thread, so the confirmed record from before both is stale.
    second.sendall(frame({'id':9,'method':'thread/resume','params':{'threadId':SESSION}},True)+
                   frame({'id':10,'method':'thread/resume','params':{'threadId':'fails'}},True))
    assert message(second)['result']['thread']['id']==SESSION
    assert 'error' in message(second)
    assert active.read_text()==''
    select(11,OTHER)
    # An outgoing request too large to observe may be an uncaptured selection.
    second.sendall(frame({'id':12,'method':'thread/resume',
                          'params':{'threadId':SESSION,'padding':'x'*(8*1024*1024)}},True))
    assert message(second)['result']['thread']['id']==SESSION
    assert active.read_text()==''
    select(13,OTHER)
    def delayed():
        sock=connect()
        sock.sendall(frame({'id':1,'method':'thread/resume','params':{'threadId':'delayed'}},True))
        assert message(sock)['method']=='fixture/selectionPending'
        return sock
    def release(sock):
        sock.sendall(frame({'id':98,'method':'fixture/release'},True))
        assert message(sock)['result']['thread']['id']==SESSION
        sock.close()
    # A newer error cannot restore the confirmed record while an older selection is unresolved:
    # the older one may already have switched threads.
    older=delayed()
    second.sendall(frame({'id':14,'method':'thread/resume','params':{'threadId':'fails'}},True))
    assert 'error' in message(second)
    assert active.read_text()==''
    release(older)
    assert active.read_text()==''
    select(15,OTHER)
    # A late older success clears a newer saved record at once, even with another one unresolved.
    older=delayed();unresolved=delayed()
    select(20,SESSION)
    release(older)
    assert active.read_text()==''
    release(unresolved)
    assert active.read_text()==''
    select(21,OTHER)
    # A lost request is an unseen newer selection: an earlier pending one cannot be saved after it.
    older=delayed()
    second.sendall(frame({'id':16,'method':'thread/resume',
                          'params':{'threadId':SESSION,'padding':'x'*(8*1024*1024)}},True))
    assert message(second)['result']['thread']['id']==SESSION
    release(older)
    assert active.read_text()==''
    select(17,OTHER)
    # A connection whose requests cannot be decoded (reserved bits) blocks saving until it closes.
    blind=connect()
    request=frame({'id':1,'method':'thread/resume','params':{'threadId':'blind'}},True)
    blind.sendall(bytes([request[0]|0x40])+request[1:])
    assert message(blind)['result']['thread']['id']==OTHER
    assert active.read_text()==''
    second.sendall(frame({'id':18,'method':'thread/resume','params':{'threadId':SESSION}},True))
    assert message(second)['result']['thread']['id']==SESSION
    assert active.read_text()==''
    blind.close()
    time.sleep(.15)
    select(19,OTHER)
    if os.environ.get('EXPECT_RESUME'):
        assert args[-2:]==['resume',SESSION]
        assert not os.environ.get('ETERM_RESUME_SESSION')
    print('READY',flush=True)
    sys.stdin.readline()
    first.close();second.close()


def cwd_client():
    """Check that a wrong-directory response never becomes a usable selection."""
    from urllib.parse import urlparse
    args=sys.argv[1:];remote=urlparse(args[1])
    sock=socket.create_connection((remote.hostname,remote.port),timeout=5)
    sock.sendall(b'GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nAuthorization: Bearer '+
                 os.environ['ETERM_CODEX_RELAY_TOKEN'].encode()+b'\r\n\r\n')
    header(sock)
    params={'threadId':SESSION}
    if 'TEST_REQUEST_CWD' in os.environ: params['cwd']=os.environ['TEST_REQUEST_CWD']
    sock.sendall(frame({'id':1,'method':'thread/resume','params':params},True))
    active=Path(os.environ['TEST_RECORD_DIRECTORY'])/'active.json'
    if os.environ.get('TEST_REJECT_CWD'):
        try: message(sock)
        except (EOFError,OSError): pass
        else: raise AssertionError('Wrong-directory resume was forwarded to the client')
        assert active.read_text()==''
        print('REJECTED',flush=True)
    else:
        assert message(sock)['result']['thread']['id']==SESSION
        assert json.loads(active.read_text())['cwd']==os.environ['TEST_EFFECTIVE_CWD']
        print('READY',flush=True)
    sock.close()


@unittest.skipUnless(BINARY.exists() and os.name!='nt' and hasattr(socket,'AF_UNIX'),
                     'Native host fixture needs a built eterm and POSIX executable scripts')
class CodexRelay(unittest.TestCase):
    def make_cli(self,root):
        executable=root/'codex'
        executable.write_text('#!'+sys.executable+'\nfrom test_codex_session_relay import mock_client\nmock_client()\n')
        executable.chmod(0o700)
        env=environment(root)
        env.update(PATH=str(root)+os.pathsep+os.environ['PATH'],
                   PYTHONPATH=str(Path(__file__).parent),CODEX_HOME=str(root),TEST_RECORD_DIRECTORY=str(root))
        return env

    def test_standalone_and_one_shot_bypass_preserves_argv(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);env=self.make_cli(root)
            for args in (['--no-daemon'],['resume',SESSION,'--no-daemon'],['exec','a space'],
                         ['--remote','unix:///custom.sock'],['--help'],
                         ['-c','model=fixture','exec','a space'],
                         ['--config=model=fixture','review'],['future-subcommand'],
                         ['--future-option','value']):
                r=subprocess.run([str(BINARY),'--harness-session','codex','--',*args],
                    env=env,capture_output=True,text=True,timeout=5)
                self.assertEqual(r.returncode,0,r.stderr)
                self.assertEqual(json.loads(r.stdout),args)

    def test_transport_probes_fragmentation_connections_approvals_and_capture(self):
        self.transport(False)

    def test_relay_uses_current_directory_and_respects_explicit_cd(self):
        with tempfile.TemporaryDirectory(dir='/tmp') as temp:
            root=Path(temp).resolve();env=self.make_cli(root)
            current=root/"changed directory ' é";current.mkdir()
            relative="override ' é";(current/relative).mkdir()
            absolute=str(root/'absolute override');Path(absolute).mkdir()
            upstream=root/'server.sock';server=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
            server.bind(str(upstream));server.listen(64)
            env.update(ETERM_CODEX_SOCKET=str(upstream),TEST_REPORT_LAUNCH='1')
            cases=[([],['--cd',str(current)]),
                   (['--','--cd'],['--cd',str(current),'--','--cd']),
                   (['-c','--cd'],['--cd',str(current),'-c','--cd']),
                   (['fix the build'],['--cd',str(current),'fix the build'])]
            for flag in ('-C','--cd'):
                cases.extend([([flag,relative],[flag,str(current/relative)]),
                              ([flag+'='+relative],[flag+'='+str(current/relative)]),
                              ([flag,absolute],[flag,absolute]),
                              (['resume',SESSION,flag,relative],
                               ['resume',SESSION,flag,str(current/relative)])])
            try:
                for arguments,expected in cases:
                    with self.subTest(arguments=arguments):
                        result=subprocess.run([str(BINARY),'--harness-session','codex','--',*arguments],
                            cwd=current,env=env,capture_output=True,text=True,timeout=5)
                        self.assertEqual(result.returncode,0,result.stderr)
                        launched=json.loads(result.stdout)
                        self.assertEqual(launched['cwd'],str(current))
                        self.assertEqual(launched['args'][4:],expected)
            finally:
                server.close()

    def test_shell_cd_before_codex_reaches_the_relay(self):
        for shell in filter(None,(shutil.which('bash'),shutil.which('zsh'),shutil.which('fish'))):
            with self.subTest(shell=shell),tempfile.TemporaryDirectory(dir='/tmp') as temp:
                root=Path(temp).resolve();env=self.make_cli(root)
                initial=root/'initial';initial.mkdir();changed=root/"changed ' é";changed.mkdir()
                upstream=root/'server.sock';server=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
                server.bind(str(upstream));server.listen(4)
                env.update(ETERM_CODEX_SOCKET=str(upstream),TEST_REPORT_LAUNCH='1',
                    ETERM_HARNESS_EMULATOR_PID=str(os.getpid()),LAUNCH_DIRECTORY=str(changed))
                if Path(shell).name=='fish':
                    env['ADAPTER']=str(ASSETS/'harness-session.fish')
                    command=[shell,'--no-config','-c',
                             'source "$ADAPTER"; cd "$LAUNCH_DIRECTORY"; codex; set result $status; exit $result']
                else:
                    env.update(ADAPTER=str(ASSETS/'harness-session.sh'),
                               COMMON=str(ASSETS/'directory-reporting.sh'))
                    command=[shell,'-c','source "$COMMON"; source "$ADAPTER"; '
                             'cd "$LAUNCH_DIRECTORY"; codex; result=$?; exit $result']
                try:
                    result=subprocess.run(command,cwd=initial,env=env,capture_output=True,text=True,timeout=5)
                    self.assertEqual(result.returncode,0,result.stderr)
                    launched=json.loads(result.stdout)
                    self.assertEqual(launched['cwd'],str(changed))
                    self.assertEqual(launched['args'][4:],['--cd',str(changed)])
                finally:
                    server.close()

    def test_daemon_resume_uses_exact_id_and_same_transport(self):
        self.transport(True)

    def test_stale_default_socket_starts_daemon_and_retries_once(self):
        self.transport(False,stale=True)

    def test_recovery_waits_for_cold_daemon_to_create_its_socket(self):
        for missing,status in ((True,0),(False,0),(True,1)):
            with self.subTest(missing=missing,start_status=status):
                self.transport(True,stale=True,startup_delay=.25,missing=missing,start_status=status)

    def test_resume_checks_effective_cwd_before_forwarding_the_response(self):
        for case in ('effective','ignored','omitted','conflicting','invalid','oversized',
                     'legacy','symlink','override'):
            with self.subTest(case=case),tempfile.TemporaryDirectory(dir='/tmp') as temp:
                root=Path(temp).resolve();env=self.make_cli(root)
                (root/'codex').write_text('#!'+sys.executable+
                    '\nfrom test_codex_session_relay import cwd_client\ncwd_client()\n')
                project=root/'project';project.mkdir();other=root/'other';other.mkdir()
                alias=root/'alias';alias.symlink_to(project,target_is_directory=True)
                effective=other if case in ('ignored','omitted','conflicting','override') else project
                if case=='symlink': effective=alias
                requested=other if case in ('conflicting','override') else project
                reject=case in ('ignored','omitted','conflicting','invalid','oversized')
                env.update(TEST_REQUEST_CWD=str(requested),TEST_EFFECTIVE_CWD=str(effective))
                if case=='omitted': env.pop('TEST_REQUEST_CWD')
                if reject: env['TEST_REJECT_CWD']='1'
                (root/'transcript').write_text('fixture')
                upstream=root/'server.sock';env['ETERM_CODEX_SOCKET']=str(upstream)
                server=socket.socket(socket.AF_UNIX);server.bind(str(upstream));server.listen(4)
                server.settimeout(5);failures=[]
                def serve():
                    try:
                        while True:
                            sock,_=server.accept()
                            with sock:
                                try: header(sock)
                                except EOFError: continue # Closed endpoint probe.
                                sock.sendall(b'HTTP/1.1 101\r\nUpgrade: websocket\r\n\r\n')
                                request=message(sock)
                                result={'thread':{'id':SESSION,'cwd':str(project),
                                                 'path':str(root/'transcript')}}
                                if case!='legacy':
                                    result['cwd']=None if case=='invalid' else str(effective)
                                if case=='effective': result['thread']['cwd']=str(other)
                                if case=='oversized': result['padding']='x'*(8*1024*1024)
                                data=json.dumps({'id':request['id'],'result':result}).encode()
                                # A response may be partly forwarded before its final fragment
                                # reveals a mismatch. The final fragment must be withheld.
                                sock.sendall(frame(data[:15],final=False))
                                time.sleep(.02)
                                try: sock.sendall(frame(data[15:],opcode=0))
                                except (BrokenPipeError,ConnectionResetError):
                                    if case!='oversized': raise
                                try:
                                    while sock.recv(4096): pass
                                except (ConnectionResetError,socket.timeout): pass
                                return
                    except Exception as error: failures.append(error)
                worker=threading.Thread(target=serve);worker.start()
                record=descriptor(root,mode='daemon');record.update(cwd=str(project),socket=str(upstream))
                env['ETERM_RESUME_SESSION']=json.dumps(record)
                command=[str(BINARY),'--harness-session','resume']
                if case=='override':
                    env.pop('ETERM_RESUME_SESSION')
                    command=[str(BINARY),'--harness-session','codex','--','--cd',str(other)]
                if case=='conflicting':
                    env.pop('ETERM_RESUME_SESSION')
                    command=[str(BINARY),'--harness-session','codex','--','--cd',str(project)]
                try:
                    child=subprocess.run(command,cwd=other,
                        env=env,capture_output=True,text=True,timeout=8)
                    self.assertEqual(child.returncode,1 if case=='conflicting' else 0,child.stderr)
                    self.assertEqual(child.stdout.strip(),'REJECTED' if reject else 'READY',child.stderr)
                    if reject:
                        self.assertIn('Resume stopped.',child.stderr)
                        if case!='conflicting': self.assertIn('agent resume exited with status 1',child.stderr)
                finally:
                    worker.join(6);server.close()
                self.assertFalse(worker.is_alive())
                self.assertFalse(failures,failures)

    def transport(self,resume,stale=False,startup_delay=0,missing=False,start_status=0):
        with tempfile.TemporaryDirectory(dir='/tmp') as temp:
            root=Path(temp);env=self.make_cli(root);upstream=root/'server.sock'
            if stale:
                upstream=root/'app-server-control'/'app-server-control.sock'
                upstream.parent.mkdir()
                if not missing:
                    previous=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
                    previous.bind(str(upstream));previous.close()
                if startup_delay:
                    env.update(TEST_DAEMON_BACKGROUND='1',TEST_DAEMON_STATUS=str(start_status))
            else:
                env['ETERM_CODEX_SOCKET']=str(upstream)
            server=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
            if not stale: server.bind(str(upstream));server.listen(8)
            server.settimeout(.2);stopped=threading.Event();failures=[];clients=[];threads=[]
            approved=threading.Event();first_socket=[]
            def serve(sock):
                sock.settimeout(5)
                try:
                    try: hello=header(sock)
                    except EOFError: return # Codex's closed endpoint probe.
                    self.assertIn(b'Upgrade: websocket',hello)
                    # The relay's token authorizes only the relay.
                    self.assertNotIn(b'authorization',hello.lower())
                    sock.sendall(b'HTTP/1.1 101\r\nUpgrade: websocket\r\n\r\n')
                    request=message(sock);selected=request['params']['threadId']
                    def response(request,selected,ephemeral=False):
                        return {'id':request['id'],'result':{'cwd':temp,'thread':{'id':selected,'sessionId':'wrong-root',
                            'cwd':str(root/'historical'),'path':str(root/'transcript'),'ephemeral':ephemeral}}}
                    if selected=='interrupted':
                        sock.sendall(frame({'id':99,'method':'fixture/selectionPending'}))
                    elif selected=='delayed':
                        sock.sendall(frame({'id':99,'method':'fixture/selectionPending'}))
                        message(sock)
                        sock.sendall(frame(response(request,SESSION)))
                    elif selected=='blind':
                        sock.sendall(frame(response(request,OTHER)))
                    elif selected==SESSION:
                        result=response(request,selected)
                        data=json.dumps(result).encode()
                        sock.sendall(frame(data[:9],final=False)+frame(b'ping',opcode=9)+frame(data[9:],opcode=0))
                        first_socket.append((sock,result))
                    else:
                        self.assertEqual(selected,'missing')
                        sock.sendall(frame({'id':1,'method':'item/commandExecution/requestApproval'}))
                        self.assertEqual(message(sock),{'id':1,'result':{'decision':'decline'}})
                        sock.sendall(frame({'id':1,'error':{'code':-1,'message':'unavailable'}}))
                        request=message(sock)
                        sock.sendall(frame(response(request,OTHER)))
                        first_socket[0][0].sendall(frame(first_socket[0][1]))
                        request=message(sock)
                        self.assertEqual(request['params'],{'ephemeral':True,'threadSource':'thread_title'})
                        sock.sendall(frame({'method':'fixture/titlePending'}))
                        self.assertEqual(message(sock)['method'],'fixture/release')
                        sock.sendall(frame(response(request,SESSION,True)))
                        request=message(sock)
                        sock.sendall(frame(response(request,OTHER,True)))
                        request=message(sock)
                        sock.sendall(frame(response(request,OTHER)))
                        sock.sendall(frame({'id':7,'method':'item/commandExecution/requestApproval'}))
                        self.assertEqual(message(sock),{'id':7,'result':{'decision':'decline'}})
                        approved.set()
                        while not stopped.is_set():
                            request=message(sock)
                            selected=request['params']['threadId']
                            if selected=='fails':
                                sock.sendall(frame({'id':request['id'],'error':{'code':-1,'message':'unavailable'}}))
                                continue
                            result=response(request,OTHER if selected=='oversized' else selected)
                            if selected=='oversized': result['result']['padding']='x'*(8*1024*1024)
                            sock.sendall(frame(result))
                    stopped.wait(8)
                except EOFError:
                    pass
                except Exception as error:
                    if not stopped.is_set(): failures.append(error)
            def accept():
                if stale:
                    while not stopped.is_set() and not (root/'daemon-started').exists():
                        time.sleep(.01)
                    if stopped.is_set(): return
                    if stopped.wait(startup_delay): return
                    if upstream.exists(): upstream.unlink()
                    server.bind(str(upstream));server.listen(8)
                    (root/'daemon-ready').touch()
                while not stopped.is_set():
                    try: sock,_=server.accept()
                    except socket.timeout: continue
                    except OSError: break
                    clients.append(sock)
                    worker=threading.Thread(target=serve,args=(sock,));threads.append(worker);worker.start()
            accepting=threading.Thread(target=accept);accepting.start()
            (root/'transcript').write_text('fixture')
            if resume:
                record=descriptor(root,mode='daemon');record['socket']=str(upstream)
                env.update(ETERM_RESUME_SESSION=json.dumps(record),EXPECT_RESUME='1')
            command=[str(BINARY),'--harness-session',*(['resume'] if resume else ['codex','--'])]
            env['TEST_EXPECT_CWD']=str(root.resolve())
            child=subprocess.Popen(command,env=env,
                cwd=root,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            try:
                ready=child.stdout.readline().strip()
                self.assertEqual(ready,'READY',child.stderr.read() if not ready else '')
                self.assertTrue(approved.wait(2))
                saved=json.loads((root/'active.json').read_text())
                self.assertEqual((saved['session_id'],saved['mode'],saved['owner_pid']),
                                 (OTHER,'daemon',child.pid))
                self.assertEqual(Path(saved['socket']),upstream)
                self.assertEqual(saved['cwd'],temp)
                os.kill(child.pid,signal.SIGINT)
                self.assertIsNone(child.poll())
                child.stdin.write('exit\n');child.stdin.flush()
                out,err=child.communicate(timeout=5)
                self.assertEqual(child.returncode,0,err)
                self.assertEqual(out,'')
                self.assertFalse(failures,failures)
                if stale: self.assertEqual((root/'daemon-started').read_text(),'start\n')
            finally:
                if child.poll() is None: child.kill();child.communicate()
                stopped.set();server.close();accepting.join(2)
                for sock in clients: sock.close()
                for worker in threads: worker.join(2)
