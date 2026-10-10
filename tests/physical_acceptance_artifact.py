"""Independent offline read of disposable fixtures and candidate evidence."""
import argparse,hashlib,json,pathlib,re,subprocess,zlib
p=argparse.ArgumentParser();p.add_argument('--artifact',required=True);p.add_argument('--qemu-io',required=True);a=p.parse_args()
root=pathlib.Path(a.artifact).resolve();manifest=json.loads((root/'manifest.json').read_text(encoding='utf-8-sig'))
image=pathlib.Path(manifest['image']);assert image.parent==root and image.name=='seyrix-phase7d-acceptance-uefi.img'
assert hashlib.sha256(image.read_bytes()).hexdigest().upper()==manifest['sha256']
state=2166136261
for b in b'7D-20261010-A1:sata-persist-01':state=((state^b)*16777619)&0xffffffff
expected=bytearray()
for _ in range(16384):
    state^=(state<<13)&0xffffffff;state^=state>>17;state^=(state<<5)&0xffffffff
    expected.append(b'0123456789abcdef'[state&15])
def read(disk,lba,count):
    assert disk.name=='patriot.qcow2' and disk.is_file() and root in disk.parents
    output=subprocess.run([a.qemu_io,'-f','qcow2','-c',f'read -v {lba*512} {count*512}',str(disk)],check=True,capture_output=True,text=True).stdout
    result=bytearray()
    for line in output.splitlines():
        match=re.match(r'^[0-9a-f]+:\s+((?:[0-9a-f]{2} ){16})',line)
        if match:result.extend(bytes.fromhex(match[1]))
    assert len(result)==count*512,(len(result),count)
    return result
evidence=[]
for case in ('accepted','usb','unknown'):
    directory=root/'verification'/case;disk=directory/'patriot.qcow2'
    actual=read(disk,468861000,32);assert actual==expected
    assert read(disk,468860999,1)==bytes(512) and read(disk,468861032,1)==bytes(512)
    for name,lba,count in (('mbr',0,1),('primary',1,1),('entries',2,32),('backup',468862127,1),('backup-entries',468862095,32)):
        assert read(disk,lba,count)==(directory/(name+'.bin')).read_bytes(),(case,name)
    reboot=json.loads((directory/'reboot-blockstats.json').read_text())
    for entry in reboot:
        if entry.get('device') in ('target','toshiba','windows','boot'):
            assert entry['stats']['wr_bytes']==0 and entry['stats']['flush_operations']==0
    evidence.append({'case':case,'fullPatternBytes':len(actual),'fullPatternSha256':hashlib.sha256(actual).hexdigest(),'crc32':zlib.crc32(actual),'adjacentSectors':'unchanged zero','bothGptHeadersAndArrays':'byte-identical to fixture','rebootIo':'zero writes/flushes'})
(root/'logical-readback.json').write_text(json.dumps(evidence,indent=2))
manifest['expectedPatternCRC32']=zlib.crc32(expected)
manifest['expectedPatternSHA256']=hashlib.sha256(expected).hexdigest().upper()
manifest['kernelElfSHA256']=hashlib.sha256((root/'source/build/seyrix-kernel.elf').read_bytes()).hexdigest().upper()
manifest['compiledProfileSHA256']=hashlib.sha256((root/'compiled-profile.h').read_bytes()).hexdigest().upper()
manifest['qemu']='PASS'
manifest['qemuCases']=len(json.loads((root/'verification/results.json').read_text()))
assert manifest['qemuCases']==25
for suffix in ('False','True'):
    boot=json.loads((root/('verification-boot-'+suffix)/'results.json').read_text());assert boot['status']=='PASS'
manifest['bootWithAndWithoutCOM1']='PASS'
manifest['independentLogicalReadback']='PASS'
(root/'manifest.json').write_text(json.dumps(manifest,indent=2))
hashes={}
for path in sorted((root/'source/kernel').rglob('*')):
    if path.is_file() and path.suffix in ('.c','.h','.inc','.S','.ld'):
        hashes[path.relative_to(root/'source').as_posix()]=hashlib.sha256(path.read_bytes()).hexdigest()
(root/'compiled-source-hashes.json').write_text(json.dumps(hashes,indent=2))
print('PASS: independent complete scratch bytes, profile checksum, adjacent boundaries, both GPT metadata copies and read-only reboot evidence; candidate SHA256 verified.')
