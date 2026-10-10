#include <seyrix/ahci.h>
__declspec(dllexport) int preflight_opcode_contract(void)
{
    struct ahci_header header;
    struct ahci_table table;
    for (unsigned int opcode=0;opcode<256;++opcode) {
        bool identify=ahci_build(&header,&table,0x1000,0x2000,512,true,(uint8_t)opcode,0,0);
        bool read=ahci_build(&header,&table,0x1000,0x2000,512,true,(uint8_t)opcode,468861000,1);
        bool flush=ahci_build(&header,&table,0x1000,0x2000,0,true,(uint8_t)opcode,0,0);
        if (identify!=(opcode==0xec) || read!=(opcode==0x25) || flush) { return (int)opcode+1; }
    }
    return 0;
}
