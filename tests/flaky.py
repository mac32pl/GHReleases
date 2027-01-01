#!/usr/bin/env python3
"""Test wznawiania: lokalny serwer TLS, ktory zrywa polaczenia, z wlasnym CA
   podanym przez cacert.pem. Uruchamiac w WSL: python3 tests/flaky.py cli.exe"""
import datetime, hashlib, http.server, os, re, shutil, socket, ssl, struct, subprocess, sys, threading
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization as s
from cryptography.hazmat.primitives.asymmetric import rsa

CLI = os.path.abspath(sys.argv[1])
os.chdir(os.path.dirname(os.path.abspath(__file__)))
W = 'flaky-tmp'; shutil.rmtree(W, ignore_errors=True); os.mkdir(W)
DATA = os.urandom(1_000_000); SUM = hashlib.sha256(DATA).hexdigest(); hits = []
now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
def cert(cn, key, issuer, ikey, ca):
    b = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)]))
         .issuer_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, issuer)])).public_key(key.public_key())
         .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(1))
         .not_valid_after(now + datetime.timedelta(9)).add_extension(x509.BasicConstraints(ca, None), True))
    if not ca: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName('localhost')]), False)
    return b.sign(ikey, hashes.SHA256()).public_bytes(s.Encoding.PEM)
ck, sk = (rsa.generate_private_key(65537, 2048) for _ in range(2))
open(W+'/cacert.pem', 'wb').write(b'komentarz\n' + cert('Test CA', ck, 'Test CA', ck, True))
open(W+'/srv.pem', 'wb').write(cert('localhost', sk, 'Test CA', ck, False) +
    sk.private_bytes(s.Encoding.PEM, s.PrivateFormat.PKCS8, s.NoEncryption()))

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_GET(self):
        n = sum(h[0] == self.path for h in hits); rng = self.headers.get('Range'); hits.append((self.path, rng))
        start = int(re.match(r'bytes=(\d+)-', rng).group(1)) if rng and self.path != '/norange' else 0
        if self.path == '/503' and n == 0:
            self.send_response(503); self.send_header('Content-Length', '4'); self.end_headers(); self.wfile.write(b'oops'); return
        part = DATA[start:]; cutoff = None
        if self.path == '/resume': cutoff = 300_000
        if self.path == '/norange' and n == 0: cutoff = 300_000
        self.send_response(206 if start else 200)
        if start: self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, len(DATA)-1, len(DATA)))
        if self.path == '/chunked':
            self.send_header('Transfer-Encoding', 'chunked'); self.end_headers()
            for i in range(0, len(part), 7777):
                c = part[i:i+7777]; self.wfile.write(b'%x;ext=1\r\n' % len(c) + c + b'\r\n')
            self.wfile.write(b'0\r\n\r\n'); return
        self.send_header('Content-Length', str(len(part))); self.end_headers()
        self.wfile.write(part[:cutoff]); self.close_connection = True
        if cutoff and cutoff < len(part):
            self.wfile.flush(); self.connection.shutdown(socket.SHUT_WR)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(W+'/srv.pem'); ctx.maximum_version = ssl.TLSVersion.TLSv1_2
srv = http.server.ThreadingHTTPServer(('0.0.0.0', 0), H); srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
srv.handle_error = lambda *a: None
threading.Thread(target=srv.serve_forever, daemon=True).start()
port = srv.server_address[1]
shutil.copy(CLI, W+'/cli.exe'); os.mkdir(W+'/noca'); shutil.copy(CLI, W+'/noca/cli.exe')
def run(path, exe='./cli.exe', sha=SUM):
    out = path.strip('/') + ('.noca' if 'noca' in exe else '') + '.bin'
    p = subprocess.run([exe, 'dlurl', 'https://localhost:%d%s' % (port, path), out, str(len(DATA)), 'sha256:'+sha],
                       cwd=W, capture_output=True, text=True, errors='replace', timeout=55)
    f = W+'/'+out
    same = os.path.exists(f) and open(f, 'rb').read() == DATA
    return p.returncode == 0, same, os.path.exists(f), os.path.exists(f+'.ghpart'), p.stdout.strip()
res = {}
jobs = {'resume': ('/resume',), 'norange': ('/norange',), '503': ('/503',), 'chunked': ('/chunked',),
        'badsum': ('/badsum', './cli.exe', '0'*64), 'untrusted': ('/plain', './noca/cli.exe')}
ts = [threading.Thread(target=lambda k=k, a=a: res.__setitem__(k, run(*a))) for k, a in jobs.items()]
[t.start() for t in ts]; [t.join() for t in ts]
bad = 0
for k in jobs:
    r = res.get(k); good = bool(r) and not r[3] and ((not r[0] and not r[2]) if k in ('badsum', 'untrusted') else (r[0] and r[1]))
    bad += not good; print('PASS' if good else 'FAIL', k, r)
print('Range:', [h[1] for h in hits if h[0] == '/resume'])
shutil.rmtree(W, ignore_errors=True); sys.exit(bad)
