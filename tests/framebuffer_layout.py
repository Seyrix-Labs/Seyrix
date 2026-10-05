"""Execute the kernel's actual pure C helpers in a freestanding Windows DLL."""
import ctypes as c
from pathlib import Path
class Framebuffer(c.Structure):
    _fields_ = [('address',c.c_void_p),('width',c.c_uint64),('height',c.c_uint64),('pitch',c.c_uint64),('bpp',c.c_uint16),('memory_model',c.c_uint8),('red_mask_size',c.c_uint8),('red_mask_shift',c.c_uint8),('green_mask_size',c.c_uint8),('green_mask_shift',c.c_uint8),('blue_mask_size',c.c_uint8),('blue_mask_shift',c.c_uint8),('unused',c.c_uint8*7),('edid_size',c.c_uint64),('edid',c.c_void_p),('mode_count',c.c_uint64),('modes',c.c_void_p)]
class Layout(c.Structure):
    _fields_ = [(n,c.c_uint64) for n in ('physical','size','start','end')]
lib=c.CDLL(str(Path(__file__).resolve().parent.parent/'build/fb_layout_host.dll'))
lib.validate.argtypes=[c.POINTER(Framebuffer),c.c_uint64,c.POINTER(Layout)]
lib.pack.argtypes=[c.POINTER(Framebuffer),c.c_uint8,c.c_uint8,c.c_uint8]
lib.pack.restype=c.c_uint32
H=0xffff800000000000
count=0
def fb(w=800,h=600,base=0x100000123,bpp=32):
    return Framebuffer(address=H+base,width=w,height=h,pitch=w*(bpp//8)+128,bpp=bpp,memory_model=1,red_mask_size=8,red_mask_shift=16,green_mask_size=8,green_mask_shift=8,blue_mask_size=8,blue_mask_shift=0)
def check(f,expected=True,hhdm=H):
    global count
    out=Layout(1,2,3,4)
    assert bool(lib.validate(c.byref(f) if f else None,hhdm,c.byref(out)))==expected
    if expected:
        base=f.address-hhdm
        assert out.physical==base and out.size==f.pitch*f.height
        assert out.start==base&~4095 and out.end==(base+out.size+4095)&~4095
    else:
        assert (out.physical,out.size,out.start,out.end)==(1,2,3,4)
    count+=1
for w,h in [(800,600),(1024,768),(1920,1080),(2560,1440),(3840,2160)]:
    for base in [0x100000123,0xfffff123,0x3fffff123,0x1fffff123]:
        for bpp in [24,32]: check(fb(w,h,base,bpp))
f=fb(); assert lib.pack(c.byref(f),255,128,0)==0xff8000
f.red_mask_shift=0; f.blue_mask_shift=16
check(f); assert lib.pack(c.byref(f),255,128,0)==0x0080ff
f=fb(); f.red_mask_shift=1; f.green_mask_shift=10; f.blue_mask_shift=20
check(f); assert lib.pack(c.byref(f),255,255,255)==(255<<1)|(255<<10)|(255<<20)
f=fb(); f.red_mask_size=10; f.red_mask_shift=20; f.green_mask_size=10; f.green_mask_shift=10; f.blue_mask_size=10
check(f); assert lib.pack(c.byref(f),255,255,255)==0x3fffffff
f=fb(bpp=16); f.red_mask_size=5; f.red_mask_shift=11; f.green_mask_size=6; f.green_mask_shift=5; f.blue_mask_size=5
check(f); assert lib.pack(c.byref(f),255,255,255)==65535
assert lib.pack(c.byref(f),128,128,128)==(16<<11)|(32<<5)|16
for field,value in [('width',0),('height',0),('width',2**64-1),('height',2**64-1),('pitch',1),('pitch',2**64-1),('bpp',15),('bpp',8),('bpp',64),('memory_model',0),('red_mask_size',0),('red_mask_size',32),('red_mask_shift',31),('green_mask_shift',16),('address',H-1),('address',2**64-1)]:
    f=fb(); setattr(f,field,value); check(f,False)
f=fb(); f.pitch=2**32; check(f,False)
check(None,False); check(fb(),False,0)
f=fb(base=0x10000000000000); check(f,False)
f=fb(); assert not lib.validate(c.byref(f),H,None)
check(fb(),False,H+1)
f=fb(); f.address=0xffffffffffffe000; check(f,False,0xfffffffffff00000)
print(f'PASS: {count} kernel C layout cases; RGB/BGR, shifted masks and RGB565 packing.')


# The fixed boot banner must not silently drop a character from the tiny font.
import re
source=(Path(__file__).resolve().parent.parent/'kernel/drivers/framebuffer.c').read_text()
glyphs=set(re.findall(r"\{'(.)',",source))
messages=re.findall(r'(?<!_)text\("([^"]+)"',source)
assert messages==['SEYRIX','Seyrix kernel successfully started.','Physical hardware boot test.','Phase 4 complete.']
assert all(not (set(message)-glyphs-{' '}) for message in messages)
print('PASS: every required final-banner character has a glyph.')
