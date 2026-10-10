import ctypes
from pathlib import Path
from storage_image import image
root=Path(__file__).resolve().parents[1]
lib=ctypes.CDLL(str(root/'build/storage_host.dll'))
lib.storage_contract.restype=ctypes.c_int
line=lib.storage_contract()
assert not line, f'storage_host.c:{line}'
lib.storage_gpt.argtypes=(ctypes.c_void_p,ctypes.c_size_t,ctypes.c_uint,ctypes.c_int)
for sector in (512,4096):
    for fault in ('none','signature','header-crc','array-crc','outside','overlap','utf16','overflow'):
        path=image(root/f'build/verification/phase7a/host-{sector}-{fault}.img',sector,fault)
        data=ctypes.create_string_buffer(path.read_bytes())
        line=lib.storage_gpt(data,len(data)-1,sector,0 if fault=='none' else 2)
        assert not line, f'{sector}/{fault} storage_host.c:{line}'
print('PASS: production block contracts/exhaustion, CAP, namespace formats, PRPs, GPT CRCs/bounds/overlap/UTF16 and child translation.')
line=lib.scratch_signature_contract()
assert not line, f'signature contract storage_host.c:{line}'
print('PASS: bounded positive FS/RAID/LVM signatures, empty and unknown samples; structural scratch inspection and range rejection.')
lib.scratch_evidence_contract.argtypes=(ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int,ctypes.c_uint,ctypes.c_int)
base=bytearray(image(root/'build/verification/ownership.img').read_bytes())
for first,count in ((1024,32),(64,8),(2048,8),(8192-256,223)):
    base[first*512:(first+count)*512]=bytes(count*512)
for label,offset,signature,flags in (
    ('empty',1024*512,b'',0),('unknown',1024*512,b'unknown-owner',0),
    ('filesystem',1024*512+3,b'NTFS    ',1),('raid-tail',(8192-100)*512,b'\xfc\x4e\x2b\xa9',2),
    ('lvm-start',512*64,b'LABELONE',4)):
    content=base.copy(); content[offset:offset+len(signature)]=signature
    data=ctypes.create_string_buffer(bytes(content))
    line=lib.scratch_evidence_contract(data,len(content),int(label in ('unknown','filesystem')),flags,0)
    assert not line, f'{label} storage_host.c:{line}'
content=base.copy(); content[-512+16]^=1
data=ctypes.create_string_buffer(bytes(content))
line=lib.scratch_evidence_contract(data,len(content),0,0,2)
assert not line, f'backup corruption storage_host.c:{line}'
print('PASS: actual bounded disk reads: zero scratch, unknown ownership, filesystem scratch, RAID tail, LVM start and backup CRC rejection.')
