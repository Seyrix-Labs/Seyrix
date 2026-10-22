#include <seyrix/virtio_block.h>
bool vblk_cap_valid(const struct pci_bar *b,const struct vblk_cap *c,unsigned int type)
{
    unsigned int minimum=type==1 ? 56 : type==2 ? 2 : type==3 ? 1 : 8;
    if (!b || !c || type<1 || type>4 || c->bar>5 || b->io || !b->assigned ||
        !b->size_known || !b->base || !b->size ||
        c->length<minimum || c->length>65536 || c->offset>b->size || c->length>b->size-c->offset ||
        b->base>UINT64_MAX-b->size || ((type==1 || type==4) && (c->offset&3)) || (type==2 && (c->offset&1))) { return false; }
    return true;
}
bool vblk_geometry(uint64_t sectors,uint32_t size,uint64_t *blocks)
{
    if (!blocks || !sectors || sectors>UINT64_MAX/512 || (size!=512 && size!=4096) || sectors%(size/512)) { return false; }
    *blocks=sectors/(size/512); return *blocks!=0;
}
bool vblk_notify_offset(uint16_t index,uint32_t multiplier,uint32_t length,uint64_t *offset)
{
    uint64_t at=(uint64_t)index*multiplier;
    if (!offset || (at&1) || at>length || length-at<2) { return false; }
    *offset=at; return true;
}
bool vblk_build(struct vblk_desc *d,uint64_t request,uint64_t data,uint32_t bytes)
{
    if (!d || !request || !data || (request&15) || (data&4095) || !bytes || bytes>VBLK_TRANSFER ||
        request>UINT64_MAX-17 || data>UINT64_MAX-bytes) { return false; }
    d[0]=(struct vblk_desc){request,16,1,1};
    d[1]=(struct vblk_desc){data,bytes,3,2};
    d[2]=(struct vblk_desc){request+16,1,2,0}; return true;
}
