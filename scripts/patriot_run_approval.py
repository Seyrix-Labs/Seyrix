"""Prepare deliberate operator approval text from an independently hashed image.
No disk-device paths, writes, flashing, network, automatic keyboard entry or execution.
The operator must verify boot media matches this regular image and clear ownership.
"""
import argparse,hashlib,json,os,stat
p=argparse.ArgumentParser()
p.add_argument('--image',required=True);p.add_argument('--boot',required=True)
for field in ('identity','gpt','baseline'):p.add_argument('--'+field,required=True)
p.add_argument('--fixture',action='store_true')
p.add_argument('--attest-exclusive-reservation',action='store_true',help='Operator has independently established exclusive ownership; NOT automatic clearance')
p.add_argument('--approve-one-write',action='store_true',help='Prepare final approval text only after explicit decision; does not execute it')
a=p.parse_args()
def hx(value,size):
    if len(value)!=size*2 or any(c not in '0123456789abcdef' for c in value):p.error('Strict lowercase field encoding required')
    return bytes.fromhex(value)
before=os.stat(a.image,follow_symlinks=False)
if not stat.S_ISREG(before.st_mode):p.error('A regular image file is required; no symlinks or device paths')
with open(a.image,'rb') as f:
    info=os.fstat(f.fileno())
    if not stat.S_ISREG(info.st_mode) or info.st_size!=134217728:p.error('Exact-size regular UEFI image file required; no device access')
    h=hashlib.sha256();markers=set();tail=b''
    for data in iter(lambda:f.read(1048576),b''):
        h.update(data);window=tail+data
        for marker in (b'SEYRIX-RUNBOUND-VIRTUAL-FIXTURE',b'SEYRIX-RUNBOUND-REAL-SSD',b'SEYRIX-RUNBOUND-WRITER',b'SEYRIX-RUNBOUND-VERIFIER'):
            if marker in window:markers.add(marker)
        tail=window[-64:]
    wanted=b'SEYRIX-RUNBOUND-VIRTUAL-FIXTURE' if a.fixture else b'SEYRIX-RUNBOUND-REAL-SSD'
    forbidden=b'SEYRIX-RUNBOUND-REAL-SSD' if a.fixture else b'SEYRIX-RUNBOUND-VIRTUAL-FIXTURE'
    if wanted not in markers or forbidden in markers or b'SEYRIX-RUNBOUND-WRITER' not in markers or b'SEYRIX-RUNBOUND-VERIFIER' in markers:p.error('Wrong artifact role; fixture/release and writer/verifier cannot be mixed')
image=h.digest();fields=hx(a.boot,16)+image+hx(a.identity,32)+hx(a.gpt,32)+hx(a.baseline,32)
domain=b'SEYRIX-4K-APPROVAL-v1:7D-20261014-4K-ACT1:patriot-4k-preparation:PATRIOT-4K-20261013-PREP-v1'
token=hashlib.sha256(domain+fields).hexdigest()
result={'mode':'VIRTUAL FIXTURE' if a.fixture else 'PHYSICAL OPERATOR PREPARATION ONLY','imageSha256':image.hex(),'imageAttestation':'IMAGE4K '+image.hex(),'profile':'7D-20261014-4K-ACT1','reservation':'PATRIOT-4K-20261013-PREP-v1','first':468861000,'last':468861007,'physicalExecution':False}
if a.attest_exclusive_reservation:result['exclusiveReservationAttestation']='RESERVE4K '+token
if a.approve_one_write:
    if not a.attest_exclusive_reservation:p.error('Exclusive reservation attestation is required before preparing final approval')
    result['oneWriteApproval']='WRITE4K '+token
print(json.dumps(result,indent=2))
