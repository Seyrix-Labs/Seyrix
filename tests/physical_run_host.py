import argparse,ctypes,hashlib,subprocess,sys
p=argparse.ArgumentParser();p.add_argument('--library',required=True);a=p.parse_args()
d=ctypes.CDLL(a.library);f=d.run_host_hash;f.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p]
for payload in (b'',b'abc',b'a'*55,b'a'*56,b'a'*63,b'a'*64,b'a'*65,bytes(range(256))*64,b'a'*1000000):
    result=ctypes.create_string_buffer(32);f(payload,len(payload),result);assert result.raw==hashlib.sha256(payload).digest()
pattern=d.run_host_pattern;pattern.argtypes=[ctypes.c_void_p,ctypes.c_void_p]
for nonce in (bytes(range(16)),b'\x01'*16,b'\xff'*16):
    fields=nonce+b'\x02'*32+b'\x03'*32+b'\x04'*32+b'\x05'*32
    record=fields+bytes(64);out=ctypes.create_string_buffer(4096);pattern(record,out)
    token=hashlib.sha256(b'SEYRIX-4K-APPROVAL-v1:7D-20261014-4K-ACT1:patriot-4k-preparation:PATRIOT-4K-20261013-PREP-v1'+fields).digest()
    expected=b''.join(hashlib.sha256(b'SEYRIX-4K-PAYLOAD-v1:'+token+n.to_bytes(4,'little')).hexdigest().encode() for n in range(64))
    assert out.raw==expected
for case in range(21):
    subprocess.run([sys.executable,'-c','import ctypes,sys; f=ctypes.CDLL(sys.argv[1]).run_host_contract;n=f(int(sys.argv[2]));assert n==0,f"run-state contract C line {n}"',a.library,str(case)],check=True)
print('PASS: 9 independent SHA256 vectors and 3 independent full-payload reconstructions; 21 one-shot approval/expiry/replay/identity/baseline/uncertainty/receipt contracts; no physical I/O.')
