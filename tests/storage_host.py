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
