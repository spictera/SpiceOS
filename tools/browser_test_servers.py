"""Disposable HTTP/TLS fixtures used only by the QEMU browser test runner."""
import gzip
import struct
from pathlib import Path
import datetime as dt
import ipaddress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import ssl
import threading
import time
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID

class BrowserServers:
    def __init__(self, directory):
        self.servers=[]
        now=dt.datetime.now(dt.timezone.utc)
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        subject=x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,'Browser fixture CA')])
        ca=(x509.CertificateBuilder().subject_name(subject).issuer_name(subject).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now-dt.timedelta(days=1))
            .not_valid_after(now+dt.timedelta(days=30)).add_extension(x509.BasicConstraints(ca=True,path_length=None),True)
            .sign(key,hashes.SHA256()))
        self.ca=ca.public_bytes(serialization.Encoding.PEM)
        class Handler(BaseHTTPRequestHandler):
            protocol_version='HTTP/1.1'
            def log_message(self,*args):pass
            def do_GET(self):
                if self.path=='/engine-deferred.js':
                    body=b"if(document.readyState!=='interactive')throw Error('deferred state');console.log('native deferred script passed');"
                    self.send_response(200);self.send_header('Content-Type','application/javascript');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body);return
                if self.path=='/engine.js':
                    body=b"sequence.push('external');document.addEventListener('DOMContentLoaded',()=>{const marker=document.createElement('div');marker.id='js-marker';marker.style.cssText='width:8px;height:8px;background:#1a7bce';marker.textContent='';document.body.appendChild(marker);marker.addEventListener('click',e=>{e.preventDefault();setTimeout(()=>{marker.style.background='#ce7b1a';console.log('native click timer passed');},50);});Promise.resolve().then(()=>console.log('native script fixture passed',sequence.join(',')));});"
                    self.send_response(200);self.send_header('Content-Type','application/javascript');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body);return
                if self.path in ['/web-font.ttf','/web-font.woff2','/bad-font','/bad-cmap-font.ttf']:
                    body=(Path(__file__).resolve().parent.parent/'assets/fonts/DejaVuSans.ttf').read_bytes() if self.path.endswith('.ttf') else b'not a font'
                    if self.path=='/web-font.woff2':body=(Path(__file__).resolve().parent.parent/'apps/browser/tests/fixtures/dejavu-sans.woff2').read_bytes()
                    if self.path=='/bad-cmap-font.ttf':
                        data=bytearray(body);table_count=struct.unpack_from('>H',data,4)[0]
                        for index in range(table_count):
                            tag,checksum,offset,size=struct.unpack_from('>4sIII',data,12+16*index)
                            if tag==b'post':struct.pack_into('>I',data,offset,0x00030000)
                            if tag!=b'cmap':continue
                            records=struct.unpack_from('>H',data,offset+2)[0]
                            for record in range(records):
                                sub=offset+struct.unpack_from('>I',data,offset+4+8*record+4)[0]
                                fmt=struct.unpack_from('>H',data,sub)[0]
                                if fmt==4:struct.pack_into('>H',data,sub+6,0)
                                elif fmt in (12,13):struct.pack_into('>I',data,sub+12,0xffffffff)
                        body=bytes(data)
                    self.send_response(200);self.send_header('Content-Type','font/woff2' if self.path.endswith('.woff2') else 'font/ttf');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body);return
                if self.path=='/style-redirect':
                    self.send_response(302);self.send_header('Location','/styles/base.css');self.send_header('Content-Length','0');self.end_headers();return
                if self.path in ['/styles/base.css','/styles/colors.css']:
                    body=(b"@import url('colors.css');:root{--row:flex;--tile-width:70px;--column-color:#773399}body{margin:0;background:#e8f0ff}.row{display:var(--row);gap:8px}.tile{display:inline;width:var(--tile-width);height:40px}.column{display:flex;flex-direction:column;width:160px}.autotile{display:inline;height:12px;background:var(--column-color)}#color{height:50px;background:#124578;color:white;padding:6px}#sized img{width:32px;height:auto}@media(max-width:600px){#desktop{display:none}}" if self.path.endswith('base.css') else b':root{--tile-color:#ca1234}.tile{background:var(--tile-color)}#inline{color:#008800!important}')
                    self.send_response(200);self.send_header('Content-Type','text/css');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body);return
                if self.path in ['/test.png','/test.jpg','/progressive.jpg']:
                    name=self.path[1:]
                    body=(Path(__file__).resolve().parent.parent/'apps/browser/tests/fixtures'/name).read_bytes()
                    self.send_response(200);self.send_header('Content-Type','image/png' if name.endswith('png') else 'image/jpeg')
                    self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body);return
                if self.path=='/image-bad':
                    self.send_response(200);self.send_header('Content-Type','image/png');self.send_header('Content-Length','6');self.end_headers();self.wfile.write(b'broken');return
                if self.path=='/redirect':
                    self.send_response(302);self.send_header('Location','/chunked');self.send_header('Content-Length','0');self.end_headers();return
                if self.path=='/slow':time.sleep(8)
                if self.path=='/error':
                    self.send_response(404);self.send_header('Content-Length','0');self.end_headers();return
                body=b'<!doctype html><title>HTTP fixture</title><h1>Network page works</h1><p>Fetched through networking.service.</p><a href="/next">Next page</a>'
                if self.path=='/style-page':body=b'<html><head><title>CSS fixture</title><link rel="stylesheet" href="/style-redirect"></head><body><div id="color">Styled block</div><div class="row"><div class="tile">One</div> \n <div class="tile">Two</div></div><div class="column"><span class="autotile"></span></div><p id="inline" style="color:red">Cascade and inheritance</p><div id="desktop" style="background:#ff00ff;height:30px">Hidden by media query</div><div id="sized"><img src="/test.png" alt="Sized picture"></div></body></html>'
                if self.path in ['/render-engine','/deep-render']:body=b'<!doctype html><title>Native rendering fixture</title><style>@font-face{font-family:Fixture;src:url("/must-not-fetch.eot?#iefix") format("embedded-opentype"),url("/bad-cmap-font.ttf") format("truetype"),url("/bad-font") format("truetype"),url("/web-font.woff2") format("woff2")}body{margin:0;background:white}#grid{display:grid;width:320px;grid-template-columns:100px 1fr;grid-template-rows:40px 40px;grid-template-areas:"left right" "footer footer";gap:10px}#one{grid-area:left;background:#c01020}#two{grid-area:right;background:#2030c0}#span{grid-area:footer;background:#208030}#one::before{content:attr(data-label);display:block;width:30px;height:12px;background:#773399;color:white}#span::after{content:"Generated";display:block;width:60px;height:12px;background:#804020;color:white}#probe{display:inline-block;font:24px/1.5 Fixture;background:#eedd11;color:#112244}</style><div id="grid"><span id="one" data-label="PRE"></span> \n <span id="two"></span><span id="span"></span></div><span id="probe">MMMMIIII</span>'
                if self.path=='/deep-render':
                    split=body.index(b'</style>')+len(b'</style>')
                    body=body[:split]+b'<div>'*80+body[split:]+b'</div>'*80
                if self.path in ['/render-engine','/deep-render']:body+='<div style="font:24px Fixture;direction:rtl;color:#6a2b7c">سلام</div><div style="font-size:24px;color:#257b49">A אב B</div>'.encode()
                if self.path in ['/render-engine','/deep-render']:body+=b"<script>const sequence=['inline'];</script><script src='/engine.js'></script><script>sequence.push('last');</script><script defer src='/engine-deferred.js'></script>"
                if self.path=='/images':body=b'<title>Pictures</title><h1>Image fixture</h1><img src="test.png" style="display:inline" alt="PNG fixture"><img src="/test.jpg" alt="JPEG fixture"><noscript><img src="/duplicate-must-not-fetch.png"></noscript><img src="data:image/svg+xml,placeholder" data-src="/missing.png" data-srcset="/test.png 16w, /too-large.png 1024w" alt="Lazy responsive fixture"><img src="/test.jpg" srcset="/image-bad 64w" alt="Responsive fallback"><img src="/progressive.jpg" alt="Progressive JPEG"><img src="/image-bad" alt="Corrupt image">'
                if self.path=='/next':body=b'<title>Linked network page</title><h1>Relative network link works</h1>'
                compressed=self.path in ['/gzip','/gzip-chunked','/gzip-bad','/gzip-large']
                if self.path in ['/large','/gzip-large']:body=b'<h1>Large page</h1>'+b'<p>More page text.</p>'*20000
                if compressed:
                    body=gzip.compress(body,mtime=0)
                    if self.path=='/gzip-bad':body=body[:-8]+b'xxxx'+body[-4:]
                self.send_response(200);self.send_header('Content-Type','text/html; charset=utf-8')
                if compressed:self.send_header('Content-Encoding','gzip')
                if self.path in ['/chunked','/gzip-chunked']:
                    self.send_header('Transfer-Encoding','chunked');self.end_headers()
                    for part in [body[:30],body[30:]]:self.wfile.write(('%x\r\n'%len(part)).encode()+part+b'\r\n')
                    self.wfile.write(b'0\r\nX-Fixture: yes\r\n\r\n')
                else:
                    self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body)
        self.http=self._start(Handler)
        for name,host,expired in [('good','10.0.2.2',False),('wrong','192.0.2.1',False),('expired','10.0.2.2',True)]:
            leafkey=rsa.generate_private_key(public_exponent=65537,key_size=2048)
            cert=(x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,name)]))
                  .issuer_name(ca.subject).public_key(leafkey.public_key()).serial_number(x509.random_serial_number())
                  .not_valid_before(now-dt.timedelta(days=10)).not_valid_after(now+dt.timedelta(days=-1 if expired else 10))
                  .add_extension(x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address(host))]),False)
                  .add_extension(x509.BasicConstraints(ca=False,path_length=None),True).sign(key,hashes.SHA256()))
            certfile=directory/(name+'.pem');keyfile=directory/(name+'.key')
            certfile.write_bytes(cert.public_bytes(serialization.Encoding.PEM)+self.ca)
            keyfile.write_bytes(leafkey.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()));keyfile.chmod(0o600)
            context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.minimum_version=context.maximum_version=ssl.TLSVersion.TLSv1_2
            context.load_cert_chain(certfile,keyfile)
            setattr(self,name,self._start(Handler,context))
    def _start(self,handler,context=None):
        server=ThreadingHTTPServer(('127.0.0.1',0),handler);server.daemon_threads=True
        if context:server.socket=context.wrap_socket(server.socket,server_side=True)
        threading.Thread(target=server.serve_forever,daemon=True).start();self.servers.append(server)
        return server.server_port
    def close(self):
        for server in self.servers:server.shutdown();server.server_close()
