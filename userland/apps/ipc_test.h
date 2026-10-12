#ifndef SEYRIX_IPC_TEST_H
#define SEYRIX_IPC_TEST_H
#include <seyrix/libc.h>
#include <seyrix/ipc.h>
#include <stdbool.h>
static void ipc_check(int condition,unsigned int line)
{
    if(!condition) {
        (void)print("Phase8G assertion failed: ");print_integer(line);(void)putchar('\n');exit(99);
    }
}
#define CHECK(x) ipc_check((x),__LINE__)
static struct ipc_message ipc_test_message(unsigned int type)
{
    struct ipc_message m={.version=IPC_VERSION,.type=type,.length=IPC_PAYLOAD};
    for(unsigned int i=0;i<IPC_PAYLOAD;++i) {m.data[i]=(uint8_t)(type+i);}
    return m;
}
static void ipc_test_verify(const struct ipc_message *m,unsigned int type)
{
    CHECK(m->version==IPC_VERSION && m->type==type && m->length==IPC_PAYLOAD && !m->reserved);
    for(unsigned int i=0;i<IPC_PAYLOAD;++i) {CHECK(m->data[i]==(uint8_t)(type+i));}
}
#endif
