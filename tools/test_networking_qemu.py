#!/usr/bin/env python3
"""Exercise message-based networking and verified TLS in CHERI QEMU.
Requires Python cryptography. Binds loopback-only TCP ports and an ephemeral UDP port;
all DNS/certificates/servers and disk changes are local test fixtures.
"""
import argparse
import datetime as dt
import ipaddress
import json
from pathlib import Path
import shutil
import socket
import ssl
import struct
import subprocess
import tempfile
import threading
import time
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
ROOT=Path(__file__).resolve().parent.parent

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path)
    parser.add_argument('--skip-workbench-build',action='store_true',help='Use an already built Workbench image')
    parser.add_argument('--reorder-devices',action='store_true',help='Change MMIO slot order to check hardware-ID binding')
    parser.add_argument('--qemu',default='/home/daleto/cheri/output/sdk/bin/qemu-system-riscv64cheri')
    parser.add_argument('--disk',type=Path,default=ROOT/'qemu-sasosfs-v2.img')
    args=parser.parse_args()
    stop=threading.Event()
    sockets=[]
    with tempfile.TemporaryDirectory(prefix='network-test-') as temp:
        work=Path(temp)
        if args.output:
            args.output.mkdir(parents=True,exist_ok=False)
            work=args.output.resolve()
        now=dt.datetime.now(dt.timezone.utc)
        def make_ca(name):
            key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
            subject=x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,name)])
            crt=(x509.CertificateBuilder().subject_name(subject).issuer_name(subject).public_key(key.public_key())
                 .serial_number(x509.random_serial_number()).not_valid_before(now-dt.timedelta(days=1))
                 .not_valid_after(now+dt.timedelta(days=30)).add_extension(x509.BasicConstraints(ca=True,path_length=0),True)
                 .sign(key,hashes.SHA256()))
            return key,crt
        ca_key,ca=make_ca('ExecSG local test CA')
        _,wrong_ca=make_ca('Untrusted test CA')
        contexts=[]
        for name,ip,expired in [('good','10.0.2.2',False),('wrong-name','192.0.2.1',False),('expired','10.0.2.2',True)]:
            key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
            crt=(x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,name)]))
                 .issuer_name(ca.subject).public_key(key.public_key()).serial_number(x509.random_serial_number())
                 .not_valid_before(now-dt.timedelta(days=10)).not_valid_after(now-dt.timedelta(days=5) if expired else now+dt.timedelta(days=5))
                 .add_extension(x509.BasicConstraints(ca=False,path_length=None),True)
                 .add_extension(x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address(ip))]),False)
                 .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]),False).sign(ca_key,hashes.SHA256()))
            certpath=work/(name+'.pem');keypath=work/(name+'.key')
            certpath.write_bytes(crt.public_bytes(serialization.Encoding.PEM)+ca.public_bytes(serialization.Encoding.PEM))
            keypath.write_bytes(key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
            keypath.chmod(0o600)
            context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.minimum_version=context.maximum_version=ssl.TLSVersion.TLSv1_2
            context.load_cert_chain(certpath,keypath)
            contexts.append(context)
        def handle(client,context):
            try:
                client.settimeout(90)
                if context:client=context.wrap_socket(client,server_side=True)
                with client:
                    while True:
                        data=client.recv(16384)
                        if not data:break
                        client.sendall(data)
            except (OSError,ssl.SSLError):
                client.close()
        def accept(server,context):
            while not stop.is_set():
                try:client,_=server.accept()
                except socket.timeout:continue
                except OSError:return
                threading.Thread(target=handle,args=(client,context),daemon=True).start()
        ports=[]
        try:
            for context in [None,*contexts]:
                server=socket.socket();sockets.append(server)
                server.bind(('127.0.0.1',0));server.listen();server.settimeout(.2)
                ports.append(server.getsockname()[1])
                threading.Thread(target=accept,args=(server,context),daemon=True).start()
            # The privileged test client configures this DNS endpoint through IPC.
            # QEMU maps 10.0.2.2 to loopback; no public DNS is involved.
            dns=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);sockets.append(dns)
            dns.bind(('127.0.0.1',0));dns.settimeout(.2)
            def dns_loop():
                while not stop.is_set():
                    try:data,peer=dns.recvfrom(4096)
                    except socket.timeout:continue
                    except OSError:return
                    pos=12;labels=[]
                    try:
                        while data[pos]:
                            length=data[pos];pos+=1;labels.append(data[pos:pos+length]);pos+=length
                        pos+=1
                        name=b'.'.join(labels)
                        if name==b'timeout.nettest.invalid':continue
                        question=data[12:pos+4]
                        answer=(data[:2]+struct.pack('!HHHHH',0x8180,1,1,0,0)+question+
                                b'\xc0\x0c'+struct.pack('!HHIH',1,1,30,4)+bytes([10,0,2,2]))
                        dns.sendto(answer,peer)
                    except (IndexError,OSError):continue
            threading.Thread(target=dns_loop,daemon=True).start()
            fixture=ROOT/'build/tests/network_fixture.h';fixture.parent.mkdir(parents=True,exist_ok=True)
            text='/* Generated local network test fixture; never used by the production kernel. */\n'
            text+=f'#define TEST_DNS_PORT {dns.getsockname()[1]}\n'
            for name,port in zip(['PLAIN','TLS','WRONG_NAME','EXPIRED'],ports):text+=f'#define TEST_{name}_PORT {port}\n'
            for name,crt in [('test_ca',ca),('test_wrong_ca',wrong_ca)]:
                text+=f'static const char {name}[] = '+json.dumps(crt.public_bytes(serialization.Encoding.PEM).decode())+';\n'
            fixture.write_text(text)
            subprocess.run(['make','-j8','kernel-network-test.elf']+([] if args.skip_workbench_build else ['workbench.bin']),cwd=ROOT,check=True,
                           stdout=(work/'build.log').open('w'),stderr=subprocess.STDOUT)
            disk=work/'disk.img';shutil.copyfile(args.disk,disk)
            subprocess.run(['python3',str(ROOT/'tools/install_workbench.py'),str(disk),str(ROOT/'workbench.bin')],check=True)
            serial=work/'serial.log'
            cmd=[args.qemu,'-M','virt','-m','1G','-smp','2','-accel','tcg,thread=single','-cpu','any','-display','none','-monitor','none',
                 '-serial','file:'+str(serial),'-bios','none','-kernel',str(ROOT/'kernel-network-test.elf'),
                 '-global','virtio-mmio.force-legacy=false','-drive',f'if=none,id=disk0,format=raw,file={disk}',
                 '-device','virtio-blk-device,drive=disk0','-device','virtio-keyboard-device','-device','virtio-gpu-device',
                 '-device','virtio-mouse-device','-netdev','user,id=net0','-device','virtio-net-device,netdev=net0','-object',f'filter-dump,id=capture,netdev=net0,file={work / "traffic.pcap"}',
                 '-object','rng-random,id=rng0,filename=/dev/urandom','-device','virtio-rng-device,rng=rng0']
            if args.reorder_devices:
                # Collect whole -device pairs, preserving netdev/RNG definitions.
                changed=[];hardware=[];i=0
                while i<len(cmd):
                    if cmd[i]=='-device':hardware.append(cmd[i+1]);i+=2
                    else:changed.append(cmd[i]);i+=1
                priority={'virtio-net-device':0,'virtio-rng-device':1,'virtio-gpu-device':2,
                          'virtio-keyboard-device':3,'virtio-mouse-device':4,'virtio-blk-device':5}
                for item in sorted(hardware,key=lambda x:priority[x.split(',')[0]]):changed+=['-device',item]
                cmd=changed
            process=subprocess.Popen(cmd,stdout=(work/'qemu.log').open('w'),stderr=subprocess.STDOUT)
            try:
                deadline=time.monotonic()+180
                while time.monotonic()<deadline:
                    log=serial.read_text(errors='replace') if serial.exists() else ''
                    if any(s in log for s in ['NETWORK TEST FAILED','TRAP ','networking.service assertion','networking.service: initialization failed']):
                        raise AssertionError(log)
                    if 'NETWORK TEST PASSED' in log and 'LVGL first frame presented' in log:
                        print('PASS: driver binding and block I/O, DHCP, DNS, TCP, verified TLS, certificate rejection, IPC validation and deadlines')
                        if args.output:print('Evidence: '+str(work))
                        return
                    if process.poll() is not None:raise AssertionError((work/'qemu.log').read_text()+'\n'+log)
                    time.sleep(.2)
                raise AssertionError('Networking test timeout:\n'+log)
            finally:
                process.terminate()
                try:process.wait(timeout=5)
                except subprocess.TimeoutExpired:process.kill();process.wait()
        finally:
            stop.set()
            for s in sockets:s.close()
if __name__=='__main__':main()
