#!/usr/bin/env python3
"""costean.7: protocol-level check of Stratum V1 over TLS on the host (no hardware, no internet).
Starts a TLS Stratum pool on localhost with a throw-away CA and checks the same things the firmware's
transport relies on:
  - custom-certificate mode  : handshake succeeds when the pool's CA is the trusted certificate, and the
                               mining.configure / subscribe / authorize / notify lines work over TLS
  - bundle mode              : a pool whose CA is NOT in the built-in bundle is refused (certificates/cacert-*.pem)
  - host name check          : a certificate for another host name is refused
  - TLS on a plain port      : fails (so the firmware reports 'pool did not answer with TLS')
  - plain on a TLS port      : no valid Stratum answer
Needs python3 and openssl. Run: python3 test/host/mock_stratum_tls.py"""
import json, os, socket, ssl, subprocess, sys, tempfile, threading, glob

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUNDLE = glob.glob(os.path.join(ROOT, 'certificates', 'cacert-*.pem'))[0]
T = tempfile.mkdtemp(prefix='costean-tls-')
def sh(*a): subprocess.run(a, cwd=T, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

# throw-away CA + a server certificate for pool.test (SAN) + one for other.test
sh('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', 'ca.key', '-out', 'ca.pem', '-days', '2', '-subj', '/CN=Costean Test CA', '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign,cRLSign')
def issue(name):
    sh('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-keyout', f'{name}.key', '-out', f'{name}.csr', '-subj', f'/CN={name}')
    open(os.path.join(T, f'{name}.ext'), 'w').write(f'subjectAltName=DNS:{name}\n')
    sh('openssl', 'x509', '-req', '-in', f'{name}.csr', '-CA', 'ca.pem', '-CAkey', 'ca.key', '-CAcreateserial', '-out', f'{name}.pem', '-days', '2', '-extfile', f'{name}.ext')
issue('pool.test'); issue('other.test')

NOTIFY = {"id": None, "method": "mining.notify", "params": ["1", "00" * 32, "01", "02", [], "20000000", "1d00ffff", "6568b1a0", True]}
def serve(srv, ctx):
    while True:
        try: c, _ = srv.accept()
        except OSError: return
        try:
            if ctx: c = ctx.wrap_socket(c, server_side=True)
            f = c.makefile('rwb')
            for _ in range(3):
                line = f.readline()
                if not line: break
                m = json.loads(line)
                if m['method'] == 'mining.configure': r = {"id": m['id'], "result": {"version-rolling": True, "version-rolling.mask": "1fffe000"}, "error": None}
                elif m['method'] == 'mining.subscribe': r = {"id": m['id'], "result": [[["mining.notify", "x"]], "aabbccdd", 4], "error": None}
                else: r = {"id": m['id'], "result": True, "error": None}
                f.write((json.dumps(r) + '\n').encode()); f.flush()
            f.write((json.dumps(NOTIFY) + '\n').encode()); f.flush()
        except Exception: pass
        finally:
            try: c.close()
            except Exception: pass

def listen(ctx):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', 0)); s.listen(5)
    threading.Thread(target=serve, args=(s, ctx), daemon=True).start(); return s, s.getsockname()[1]

tls_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls_ctx.load_cert_chain(os.path.join(T, 'pool.test.pem'), os.path.join(T, 'pool.test.key'))
other_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); other_ctx.load_cert_chain(os.path.join(T, 'other.test.pem'), os.path.join(T, 'other.test.key'))
tls_srv, tls_port = listen(tls_ctx); other_srv, other_port = listen(other_ctx); plain_srv, plain_port = listen(None)

def client(cafile, host, port, servername, tls=True, timeout=5):
    raw = socket.create_connection(('127.0.0.1', port), timeout=timeout)
    if tls:
        ctx = ssl.create_default_context(cafile=cafile)         # verifies chain and host name, like the firmware
        raw = ctx.wrap_socket(raw, server_hostname=servername)
    f = raw.makefile('rwb')
    for i, (meth, params) in enumerate([('mining.configure', [["version-rolling"], {"version-rolling.mask": "ffffffff"}]), ('mining.subscribe', ["costean-test"]), ('mining.authorize', ["bc1qtest.worker", "x"])], 1):
        f.write((json.dumps({"id": i, "method": meth, "params": params}) + '\n').encode()); f.flush()
    lines = [json.loads(f.readline()) for _ in range(4)]
    raw.close(); return lines

fail = 0
def check(ok, msg):
    global fail; print('  %s %s' % ('ok  ' if ok else 'FAIL', msg)); fail += (not ok)

ca = os.path.join(T, 'ca.pem')
try:
    r = client(ca, 'pool.test', tls_port, 'pool.test')
    check(r[2]['result'] is True and r[3]['method'] == 'mining.notify' and r[1]['result'][1] == 'aabbccdd', 'custom certificate mode: TLS handshake + configure/subscribe/authorize/notify over TLS')
except Exception as e: check(False, f'custom certificate mode: {e!r}')
try:
    client(BUNDLE, 'pool.test', tls_port, 'pool.test'); check(False, 'bundle mode: unknown CA must be refused')
except ssl.SSLCertVerificationError as e: check(e.verify_code in (20, 19, 18), f'bundle mode: pool CA not in the built-in bundle is refused ({e.verify_message})')
try:
    client(ca, 'pool.test', other_port, 'pool.test'); check(False, 'host name check: wrong-name certificate must be refused')
except ssl.SSLCertVerificationError as e: check('hostname' in e.verify_message.lower() or e.verify_code == 62, f'host name check: certificate for another host is refused ({e.verify_message})')
try:
    client(ca, 'pool.test', plain_port, 'pool.test', timeout=2); check(False, 'TLS client on a plain port must fail')
except (ssl.SSLError, ConnectionError, socket.timeout, EOFError) as e: check(True, f'TLS client on a plain port fails ({type(e).__name__})')
try:
    raw = socket.create_connection(('127.0.0.1', tls_port), timeout=3); raw.sendall(b'{"id":1,"method":"mining.subscribe","params":[]}\n'); raw.settimeout(3)
    try: d = raw.recv(100)
    except Exception: d = b''
    check(b'"result"' not in d, 'plain client on a TLS port gets no Stratum answer'); raw.close()
except Exception as e: check(True, f'plain client on a TLS port refused ({type(e).__name__})')
print('FAILED' if fail else 'all TLS stratum checks passed'); sys.exit(1 if fail else 0)
