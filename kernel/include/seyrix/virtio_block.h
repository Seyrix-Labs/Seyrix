#ifndef SEYRIX_VIRTIO_BLOCK_H
#define SEYRIX_VIRTIO_BLOCK_H
#include <seyrix/block.h>
#include <seyrix/pci.h>
#include <seyrix/shutdown.h>
#define VBLK_TRANSFER 65536u
struct vblk_cap { uint8_t bar; uint32_t offset,length,multiplier; };
struct vblk_desc { uint64_t address; uint32_t length; uint16_t flags,next; };
bool vblk_cap_valid(const struct pci_bar *,const struct vblk_cap *,unsigned int);
bool vblk_geometry(uint64_t,uint32_t,uint64_t *);
bool vblk_notify_offset(uint16_t,uint32_t,uint32_t,uint64_t *);
bool vblk_build(struct vblk_desc *,uint64_t,uint64_t,uint32_t);
void virtio_block_init(void);
void virtio_block_tick(void);
struct shutdown_result virtio_block_shutdown(void);
void virtio_block_report(void);
#ifdef SEYRIX_PHASE8A
bool virtio_block_sxfs_identity(struct block_device *);
#endif
#endif
