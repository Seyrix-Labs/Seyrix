from routing_host import *
out=ROOT/'build/verification/phase6b3/fixtures'
out.mkdir(parents=True,exist_ok=True)
# q35 default xHCI at 00:03.0 asserts INTA on GSI 23. These are replacement
# DSDTs, not extra duplicate routing declarations over the firmware namespace.
for label, body in {
    'direct': scope('\\_SB',root(name('_PRT',package([row(gsi=23)])))),
    'missing': scope('\\_SB',root(b'')),
    'malformed': scope('\\_SB',root(name('_PRT',package([package([integer(1)])])))),
    'unsupported': scope('\\_SB',root(method('_PRT',b'\xa4\x72\0\x01\0'))),
    'conflict': fixture([row(),row(gsi=22)]),
    'bad-length': b'\x10\x40',
}.items():
    write_table(out/(label+'.aml'),body,b'DSDT')
print(out)
