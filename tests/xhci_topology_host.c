/* Hardware boundary doubles; all enumeration, hub, route, context, event and
 * retirement decisions below are the production xhci_device.c implementation. */
#include "../kernel/drivers/usb/xhci_device.c"
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static struct xhci_controller fixture;
static bool mouse_fixture;
static unsigned int mouse_calls,mouse_disconnects,raw_presses,raw_releases;
static int8_t mouse_dx,mouse_dy,mouse_wheel;
static uint8_t mouse_buttons;
bool graphics_active(void) { return false; }
void graphics_key(uint8_t key,bool pressed,void *context) { (void)key;(void)context;if(pressed) {++raw_presses;}else {++raw_releases;} }
void graphics_mouse(int8_t dx,int8_t dy,uint8_t buttons) { ++mouse_calls;mouse_dx=dx;mouse_dy=dy;mouse_buttons=buttons; }
void graphics_mouse_wheel(int8_t dx,int8_t dy,uint8_t buttons,int8_t wheel)
{ ++mouse_calls;mouse_dx=dx;mouse_dy=dy;mouse_buttons=buttons;mouse_wheel=wheel; }
void graphics_disconnect(unsigned int kind) { if(kind==GFX_MOUSE) {++mouse_disconnects;} }

static _Alignas(4096) uint8_t memory[64][4096];
static unsigned int allocated, next_slot, emitted_keys, disables, stops;
static uint64_t ticks;
static bool root_timeout, disappear, disable_timeout, malformed_config, hub_timeout, composite_config, stop_timeout, stop_race;
static unsigned int selected_configuration, selected_protocol_interface;
static unsigned int hub_tiers, hub_speed, full_packet;
static bool bot_first_config;
static bool storage_mock, bulk_disconnect, bulk_timeout, bulk_stall, bulk_short;
static unsigned int bulk_stage, bulk_calls, reset_order;
static uint32_t bulk_tag;
static uint8_t bulk_cdb;
static struct xhci_device *concurrent_keyboard;
static uint16_t port_status[XHCI_DEVICES], port_change[XHCI_DEVICES];
static struct xhci_device *find_slot(unsigned int slot)
{
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        if (fixture.devices[i].slot == slot && fixture.devices[i].occupied) { return &fixture.devices[i]; }
    }
    return 0;
}
irq_state arch_irq_save(void) { return 0; }
bool arch_irq_enabled(void) { return true; }
bool irq_in_dispatch(void) { return false; }
uint64_t thread_current_id(void) { return 1; }
void arch_irq_restore(irq_state flags) { (void)flags; }
uint64_t kernel_ticks(void) { return ticks; }
void graphics_latency_sample(unsigned int stage,uint64_t ns) { (void)stage;(void)ns; }
uint64_t latency_time_ns(void) { return ticks*10000000; }
uint64_t kernel_time_ns(void) { return ticks*10000000; }
void xhci_delay(unsigned int duration) { ticks += duration; }
void keyboard_push(char c) { if (c) { ++emitted_keys; } }
char keyboard_translate(char c, bool shift, bool caps) { (void)caps; return shift && c >= 'a' && c <= 'z' ? (char)(c-'a'+'A') : c; }
void xhci_diagnostic(const char *text) { (void)text; }
void xhci_diagnostic_hex(const char *text, uint64_t value) { (void)text; (void)value; }
void xhci_diagnostic_at_level(enum seyrix_log_level level,const char *text) { (void)level;(void)text; }
void xhci_diagnostic_hex_at_level(enum seyrix_log_level level,const char *text,uint64_t value) { (void)level;(void)text;(void)value; }
void log_at_level(enum seyrix_log_level level,const char *text) { (void)level;(void)text; }
void log_hex_at_level(enum seyrix_log_level level,const char *text,uint64_t value) { (void)level;(void)text;(void)value; }
uint64_t xhci_dma_page(struct xhci_controller *c)
{
    if (allocated == 64) { return 0; }
    uint64_t page = (uint64_t)(uintptr_t)memory[allocated++];
    c->pages[c->page_count++] = (struct xhci_dma_page){
        .physical_address=page,.device_address=page,.ownership=XHCI_DMA_CPU_OWNED
    }; return page;
}
void *xhci_dma_cpu_pointer(struct xhci_controller *c, uint64_t device_address) { (void)c; return (void *)(uintptr_t)device_address; }
uint32_t xhci_read(struct xhci_controller *c, uint32_t offset)
{
    (void)c; (void)offset;
    return 1u | 512u | (1u << 10) | (root_timeout ? 16u : 2u);
}
void xhci_write(struct xhci_controller *c, uint32_t offset, uint32_t value)
{ (void)c; (void)offset; (void)value; }
bool xhci_command(struct xhci_controller *c, uint64_t parameter, uint32_t control, unsigned int *slot)
{
    (void)parameter;
    unsigned int type = (control >> 10) & 63u;
    if (type == 9) { if (slot) { *slot = next_slot++; } return true; }
    if (type == 15) {
        if (stop_timeout) { c->failed = true; return false; }
        struct xhci_device *stopped = find_slot(control >> 24);
        if (!stopped) { return false; }
        unsigned int endpoint = (control >> 16) & 31u;
        if (stop_race) {
            stopped->output[endpoint*(c->context_size/4)] = 2;
            c->request.done = true; c->request.code = 19; return false;
        }
        stopped->output[endpoint*(c->context_size/4)] = 3;
        ++stops; return true;
    }
    if (type == 10) { ++disables; if (disable_timeout) { c->failed = true; return false; } return true; }
    struct xhci_device *d = find_slot(control >> 24);
    if (!d) { return false; }
    unsigned int stride = c->context_size/4;
    if ((type == 12 || type == 13) && (d->input[1] & 1u)) {
        for (unsigned int i = 3; i < stride; ++i) { if (d->input[stride+i]) { return false; } }
    }
    if (type == 13 && (d->input[1] & 2u)) {
        if (d->input[2u*stride] & 7u) { return false; }
        for (unsigned int i = 5; i < stride; ++i) { if (d->input[2u*stride+i]) { return false; } }
    }
    for (unsigned int context = 0; context < 32; ++context) {
        if (!(d->input[1] & (1u << context))) { continue; }
        for (unsigned int i = 0; i < stride; ++i) { d->output[context*stride+i] = d->input[(context+1)*stride+i]; }
        if (context) {
            d->output[context*stride] |= 1u;
            for (unsigned int i = 5; i < stride; ++i) { d->output[context*stride+i] = 0xfeedc0deu; }
        } else {
            d->output[3] = d->slot | (3u << 27);
            for (unsigned int i = 4; i < stride; ++i) { d->output[i] = 0xfeedc0deu; }
        }
    }
    return true;
}
void xhci_doorbell(struct xhci_controller *c, unsigned int slot, unsigned int endpoint)
{
    if (storage_mock && endpoint!=1 && slot && find_slot(slot) && find_slot(slot)->storage) {
        struct xhci_device *d=find_slot(slot); ++bulk_calls;
        if (concurrent_keyboard && c->storage_busy) {
            concurrent_keyboard->report[2]=4;
            struct xhci_trb e={concurrent_keyboard->report_trb,1u<<24,(32u<<10)|(concurrent_keyboard->dci<<16)|(concurrent_keyboard->slot<<24)};
            xhci_report_event(c,&e); concurrent_keyboard=0;
        }
        if (!d) { c->request.code=6; return; }
        if (bulk_timeout) { c->failed=true; return; }
        if (bulk_disconnect) { d->active=false; c->request.code=1; return; }
        if (bulk_stall) { d->output[endpoint*(c->context_size/4)]=2; c->request.code=6; return; }
        uint8_t *p=d->buffer;
        size_t length=((struct xhci_trb *)(uintptr_t)c->request.expected)->status&0x1ffffu;
        if (endpoint==4) {
            if (length!=31 || p[0]!=0x55 || p[12]!=(((uint32_t)p[8]|(uint32_t)p[9]<<8) ? 128 : 0)) { c->request.code=5; return; }
            bulk_tag=p[4]|(uint32_t)p[5]<<8|(uint32_t)p[6]<<16|(uint32_t)p[7]<<24; bulk_cdb=p[15];
            bulk_stage=p[8] || p[9] ? 1 : 2;
        } else if (bulk_stage==1) {
            memset(p,0,length);
            if (bulk_cdb==0x12) { p[1]=128; p[4]=31; }
            else if (bulk_cdb==0x25) { p[3]=99; p[6]=2; }
            else { for (size_t i=0;i<length;++i) { p[i]=(uint8_t)i; } }
            bulk_stage=2;
        } else {
            memset(p,0,length); p[0]=0x55; p[1]=0x53; p[2]=0x42; p[3]=0x53;
            for (unsigned int i=0;i<4;++i) { p[4+i]=(uint8_t)(bulk_tag>>(i*8)); }
            bulk_stage=0;
        }
        c->request.code=bulk_short && length==512 ? 13u : 1u;
        c->request.remaining=bulk_short && length==512 ? 1u : 0u; return;
    }
    if (endpoint != 1) { return; }
    struct xhci_device *d = find_slot(slot);
    if (!d) { c->request.code = 6; return; }
    uint64_t setup = ((struct xhci_trb *)(uintptr_t)c->request.setup)->parameter;
    unsigned int type = setup & 255u, request = (unsigned int)(setup >> 8) & 255u;
    unsigned int value = (unsigned int)(setup >> 16) & 65535u, index = (unsigned int)(setup >> 32) & 65535u;
    unsigned int length = (unsigned int)(setup >> 48);
    unsigned int device = (unsigned int)(d-c->devices);
    bool hub = d->depth < hub_tiers;
    if (request == 6 && type == 128 && (value >> 8) == 1) {
        uint8_t descriptor[18] = {18,1,0,2,0,0,0,8,0x34,0x12,0x78,0x56,0,1,0,0,0,1};
        if (hub) { descriptor[4] = 9; descriptor[6] = d->speed == 3 ? 1 : 0; }
        descriptor[7] = (uint8_t)(d->speed == 3 ? 64 : d->speed == 1 ? full_packet : 8);
        if (composite_config) { descriptor[17] = 2; }
        for (unsigned int i = 0; i < length && i < 18; ++i) { d->buffer[i] = descriptor[i]; }
    } else if (request == 6 && type == 128 && (value >> 8) == 2) {
        uint8_t configuration[25] = {9,2,25,0,1,1,0,128,0,9,4,0,0,1,3,1,1,0,7,5,0x81,3,8,0,10};
        if (mouse_fixture && !hub) { configuration[16]=2; /* eight-byte endpoint, three-byte boot prefix */ }
        if (composite_config && !(value & 255u)) { configuration[14] = 255; }
        if (hub) { configuration[14] = 9; configuration[15] = 0; configuration[16] = d->speed == 3 ? 1 : 0; }
        if (malformed_config) { configuration[9] = 0; }
        if (composite_config && bot_first_config && !(value&255u)) {
            uint8_t storage[32]={9,2,32,0,1,1,0,128,50,9,4,0,0,2,8,6,0x50,0,7,5,0x81,2,64,0,0,7,5,2,2,64,0,0};
            for (unsigned int i=0;i<length && i<32;++i) { d->buffer[i]=storage[i]; }
        } else if (composite_config && (value & 255u)) {
            uint8_t composite[64] = {9,2,64,0,3,2,0,128,50,
                9,4,0,0,1,255,0,0,0,7,5,1,2,64,0,0,
                9,4,3,0,2,3,1,1,0,7,5,2,3,8,0,10,7,5,0x82,3,8,0,10,
                9,4,7,0,1,3,1,1,0,7,5,0x83,3,8,0,10};
            for (unsigned int i = 0; i < length && i < 64; ++i) { d->buffer[i] = composite[i]; }
        } else { for (unsigned int i = 0; i < length && i < 25; ++i) { d->buffer[i] = configuration[i]; } }
    } else if (request == 6 && type == 0xa0) {
        uint8_t descriptor[9] = {9,0x29,4,10,0,1,0,0,255};
        for (unsigned int i = 0; i < length && i < 9; ++i) { d->buffer[i] = descriptor[i]; }
    } else if (request == 0 && type == 0xa3) {
        uint16_t status = index == 1 ? port_status[device] : 0;
        uint16_t change = index == 1 ? port_change[device] : 0;
        d->buffer[0] = (uint8_t)status; d->buffer[1] = (uint8_t)(status >> 8);
        d->buffer[2] = (uint8_t)change; d->buffer[3] = (uint8_t)(change >> 8);
    } else if (type == 0x23 && request == 3 && value == 4 && index == 1) {
        port_status[device] = disappear ? 0 : hub_timeout ? 17u : (uint16_t)(3u | (hub_speed == 3 ? 1024u : 0));
        port_change[device] |= 16u;
    } else if (type == 0x23 && request == 1 && value >= 16 && index == 1) {
        port_change[device] &= (uint16_t)~(1u << (value-16));
    } else if (type==0x21 && request==0xff) { reset_order=1; }
    else if (type==2 && request==1 && value==0) {
        if (index==0x81 && reset_order==1) { reset_order=2; }
        else if (index==2 && reset_order==2) { reset_order=3; }
    } else if (type == 0 && request == 9) { selected_configuration = value; }
    else if (type == 0x21 && request == 11) { selected_protocol_interface = index;
    }
    c->request.code = 1; c->request.remaining = 0;
}
bool xhci_request_wait(struct xhci_controller *c) { c->request.done=c->request.code!=0; return c->request.code == 1 || c->request.code==13; }
static void reset_fixture(void)
{
    pointer_device=0;mouse_fixture=false;mouse_calls=mouse_disconnects=raw_presses=raw_releases=0;mouse_wheel=0;
    fixture = (struct xhci_controller){0}; allocated = 0; next_slot = 1; ticks = 0; disables = 0; stops = 0; emitted_keys = 0;
    root_timeout = disappear = disable_timeout = malformed_config = hub_timeout = composite_config = stop_timeout = stop_race = false; hub_tiers = 0; hub_speed = 1; full_packet = 8;
    selected_configuration = selected_protocol_interface = 0;
    storage_mock=bulk_disconnect=bulk_timeout=bulk_stall=false; bulk_calls=bulk_stage=reset_order=0;
    bulk_short=false;
    concurrent_keyboard=0;
    bot_first_config=false;
    fixture.context_size = 32; fixture.slots = 32; fixture.ports = 1;
    static uint64_t dcbaa[256]; for (unsigned int i = 0; i < 256; ++i) { dcbaa[i] = 0; }
    fixture.dcbaa = dcbaa;
    fixture.root_ports[1].capability = 64; fixture.root_ports[1].major = 2;
    for (unsigned int i = 1; i <= 3; ++i) { fixture.root_ports[1].speeds[i] = (uint8_t)i; }
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) { port_status[i] = 1; port_change[i] = 1; }
}
static unsigned int occupied_count(void)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) { count += fixture.devices[i].occupied ? 1u : 0u; }
    return count;
}
__declspec(dllexport) int validate_xhci_topology(void)
{
    reset_fixture(); xhci_ports(&fixture);
    CHECK(occupied_count() == 1 && allocated == 48 && fixture.devices[0].active);
    struct xhci_device *keyboard = &fixture.devices[0];
    struct xhci_trb stopped = {keyboard->interrupt.device_address+16u,27u << 24,(32u << 10) | (keyboard->dci << 16) | (keyboard->slot << 24)};
    CHECK(!xhci_retire_event(&fixture,&stopped)); keyboard->retiring = true;
    CHECK(xhci_retire_event(&fixture,&stopped)); stopped.parameter = keyboard->interrupt.device_address+4096u;
    CHECK(!xhci_retire_event(&fixture,&stopped)); stopped.parameter = keyboard->interrupt.device_address;
    stopped.control |= 4u; CHECK(!xhci_retire_event(&fixture,&stopped)); keyboard->retiring = false;
    keyboard->report[2] = 4;
    struct xhci_trb event = {keyboard->report_trb,1u << 24,(32u << 10) | (keyboard->dci << 16) | (keyboard->slot << 24)};
    xhci_report_event(&fixture,&event); CHECK(emitted_keys == 1);
    detach(keyboard); CHECK(!occupied_count() && allocated == 48 && disables == 1 && stops == 1);
    xhci_report_event(&fixture,&event); CHECK(emitted_keys == 1);
    attach(&fixture,0,1,1,1); CHECK(occupied_count() == 1 && allocated == 48 && !fixture.devices[0].keyboard.previous[0]);
    reset_fixture(); composite_config = true; xhci_ports(&fixture);
    CHECK(occupied_count() == 1 && fixture.devices[0].active && fixture.devices[0].interface.interface == 3);
    CHECK(fixture.devices[0].dci == 5 && selected_configuration == 2 && selected_protocol_interface == 3);
    reset_fixture(); composite_config=true; bot_first_config=true; xhci_ports(&fixture);
    CHECK(occupied_count()==1 && fixture.devices[0].active && !fixture.devices[0].storage && selected_configuration==2 && selected_protocol_interface==3);
    reset_fixture(); fixture.context_size = 64; full_packet = 16; xhci_ports(&fixture);
    CHECK(occupied_count() == 1 && fixture.devices[0].active && (fixture.devices[0].output[16+1] >> 16) == 16);
    reset_fixture(); root_timeout = true; xhci_ports(&fixture);
    CHECK(!occupied_count() && ticks == 100 && allocated == 48);
    reset_fixture(); malformed_config = true; xhci_ports(&fixture);
    CHECK(!occupied_count() && disables == 1 && allocated == 48);
    reset_fixture(); hub_tiers = 2; xhci_ports(&fixture);
    CHECK(occupied_count() == 3 && fixture.devices[0].hub && fixture.devices[1].hub && fixture.devices[2].active);
    CHECK((fixture.devices[2].output[0] & 0xfffffu) == 0x11 && (fixture.devices[2].output[1] >> 16 & 255u) == 1);
    detach(&fixture.devices[0]); CHECK(!occupied_count() && disables == 3 && allocated == 48);
    reset_fixture(); fixture.context_size = 64; hub_tiers = 2; xhci_ports(&fixture);
    CHECK(occupied_count() == 3 && (fixture.devices[2].output[0] & 0xfffffu) == 0x11);
    CHECK(((fixture.devices[2].output[fixture.devices[2].dci*16+1] >> 3) & 7u) == 7);
    reset_fixture(); hub_tiers = 3; xhci_ports(&fixture);
    CHECK(occupied_count() == 2 && disables == 1 && allocated == 48);
    reset_fixture(); hub_tiers = 1; disappear = true; xhci_ports(&fixture);
    CHECK(occupied_count() == 1 && fixture.devices[0].hub && next_slot == 2);
    reset_fixture(); hub_tiers = 1; hub_timeout = true; xhci_ports(&fixture);
    CHECK(occupied_count() == 1 && next_slot == 2 && ticks >= 50);
    reset_fixture(); xhci_ports(&fixture); disable_timeout = true;
    uint64_t context = fixture.devices[0].output_device_address; unsigned int old_slot = fixture.devices[0].slot;
    detach(&fixture.devices[0]); CHECK(fixture.failed && fixture.devices[0].quarantined && !fixture.devices[0].active);
    CHECK(allocated == 48 && fixture.dcbaa[old_slot] == context);
    attach(&fixture,0,1,1,1); CHECK(occupied_count() == 1 && next_slot == 2);
    reset_fixture(); xhci_ports(&fixture); stop_timeout = true;
    detach(&fixture.devices[0]); CHECK(fixture.failed && fixture.devices[0].quarantined && !disables);
    CHECK(allocated == 48 && fixture.dcbaa[fixture.devices[0].slot]);
    reset_fixture(); xhci_ports(&fixture); fixture.ports = 2;
    attach(&fixture,0,2,1,1); stop_race = true; detach(&fixture.devices[0]);
    CHECK(!fixture.failed && occupied_count() == 1 && fixture.devices[1].active && disables == 1);
    /* Build a high-speed hub and a full-speed nested hub without depending on
     * a QEMU implementation of split transactions. Inspect actual slot fields. */
    reset_fixture(); hub_tiers = 1; xhci_ports(&fixture); detach(&fixture.devices[0]);
    attach(&fixture,0,1,3,3); struct xhci_device *hub = &fixture.devices[0];
    attach(&fixture,hub,2,1,1); keyboard = &fixture.devices[1];
    CHECK(keyboard->tt_slot == hub->slot && keyboard->tt_port == 2 && keyboard->output[2] == (hub->slot | (2u << 8)));
    hub_tiers = 2; detach(keyboard); attach(&fixture,hub,2,1,1);
    struct xhci_device *nested = &fixture.devices[1]; attach(&fixture,nested,3,2,2);
    CHECK(fixture.devices[2].tt_slot == hub->slot && fixture.devices[2].tt_port == 2 && fixture.devices[2].route == 0x32);
    keyboard = &fixture.devices[2]; keyboard->report[2] = 4;
    nested->report[0] = 1u << 3;
    event = (struct xhci_trb){nested->report_trb,1u << 24,(32u << 10) | (nested->dci << 16) | (nested->slot << 24)};
    xhci_report_event(&fixture,&event); CHECK(keyboard->suppressed);
    event = (struct xhci_trb){keyboard->report_trb,1u << 24,(32u << 10) | (keyboard->dci << 16) | (keyboard->slot << 24)};
    xhci_report_event(&fixture,&event); CHECK(!emitted_keys && keyboard->report_pending);
    return 0;
}
__declspec(dllexport) int validate_xhci_storage(void)
{
    /* Same production adapter/context/retirement code, hardware boundaries only. */
    for (unsigned int mode=0;mode<7;++mode) {
        reset_fixture(); xhci_ports(&fixture);
        struct xhci_device *d=&fixture.devices[0];
        d->report_trb=0; d->speed=1;
        d->storage_interface=(struct usb_storage_interface){.configuration=1,.in=0x81,.out=2,.in_packet=64,.out_packet=64};
        storage_mock=true;
        CHECK(configure_storage(d) && d->block && !d->block->writable && !d->block->flushable && !d->block->write && !d->block->flush && d->bot.blocks==100 && d->bot.sector==512);
        CHECK(allocated==48 && ((d->output[3*8+1]>>3)&7)==6 && ((d->output[4*8+1]>>3)&7)==2);
        CHECK(d->output[3*8+4]==4096 && d->output[4*8+4]==4096);
        struct block_device *root=d->block;
        struct block_device *partition=block_partition(root,"fixture-part",1,98); CHECK(partition && !partition->writable && !partition->flushable && !partition->write && !partition->flush);
        uint8_t denied[512]={0}; unsigned int read_only_calls=bulk_calls;
        CHECK(block_write(root,0,1,denied,512)==BLOCK_UNSUPPORTED && block_flush(root)==BLOCK_UNSUPPORTED);
        CHECK(block_write(partition,0,1,denied,512)==BLOCK_UNSUPPORTED && block_flush(partition)==BLOCK_UNSUPPORTED && bulk_calls==read_only_calls);
        if (!mode) { fixture.ports=2; attach(&fixture,0,2,1,1); concurrent_keyboard=&fixture.devices[1]; }
        uint8_t read[8193];
        CHECK(block_read(root,0,16,read+1,8192)==BLOCK_OK);
        if (!mode) { CHECK(emitted_keys==1 && !concurrent_keyboard); detach(&fixture.devices[1]); }
        for (unsigned int i=0;i<8192;++i) { CHECK(read[i+1]==(uint8_t)i); }
        CHECK(block_read(root,99,1,read+1,512)==BLOCK_OK && block_read(partition,97,1,read+1,512)==BLOCK_OK);
        unsigned int before=bulk_calls;
        CHECK(block_read(root,99,2,read+1,1024)==BLOCK_RANGE && block_read(root,0,1,read+1,511)==BLOCK_INVALID && bulk_calls==before);
        fixture.storage_busy=true; CHECK(block_read(root,0,1,read+1,512)==BLOCK_BUSY && bulk_calls==before); fixture.storage_busy=false;
        fixture.servicing=true; fixture.topology_owner=99; CHECK(block_read(root,0,1,read+1,512)==BLOCK_BUSY && bulk_calls==before); fixture.servicing=false;
        if (mode==0) {
            CHECK(block_retain(partition)); unsigned int old_slot=d->slot;
            detach(d); CHECK(d->occupied && d->storage_retired && !d->slot && !fixture.dcbaa[old_slot] && block_get(root->id)==root);
            before=bulk_calls; CHECK(block_read(partition,0,1,read+1,512)==BLOCK_OFFLINE && bulk_calls==before);
            block_release(partition); detach(d); CHECK(!d->occupied && !block_at(0));
        } else if (mode==1) {
            CHECK(block_retain(root)); detach(d); CHECK(d->occupied); block_release(root); detach(d); CHECK(!d->occupied && !block_at(0));
        } else if (mode==2) {
            bulk_disconnect=true; CHECK(block_read(root,0,1,read+1,512)==BLOCK_OFFLINE && !d->bot.online && !fixture.storage_busy);
            bulk_disconnect=false; detach(d); CHECK(!d->occupied && !block_at(0));
        } else if (mode==3) {
            bulk_timeout=true; CHECK(block_read(root,0,1,read+1,512)==BLOCK_TIMEOUT && fixture.failed && !fixture.storage_busy);
            detach(d); CHECK(d->occupied && d->quarantined && allocated==48);
            /* Test teardown owns no real hardware; release retained registry. */
            CHECK(block_unregister(partition) && block_unregister(root));
        } else if (mode==4) {
            bulk_stall=true; CHECK(block_read(root,0,1,read+1,512)==BLOCK_IO && reset_order==3);
            bulk_stall=false; detach(d); CHECK(!d->occupied && !block_at(0));
        } else if (mode==5) {
            disable_timeout=true; detach(d); CHECK(d->quarantined && fixture.failed && block_get(root->id)==root);
            CHECK(block_unregister(partition) && block_unregister(root));
        } else {
            bulk_short=true; CHECK(block_read(root,0,1,read+1,512)==BLOCK_IO && reset_order==3 && !fixture.storage_busy);
            bulk_short=false; detach(d); CHECK(!d->occupied && !block_at(0));
        }
    }
    /* Failed discovery after endpoint configuration must own no block node. */
    reset_fixture(); xhci_ports(&fixture); struct xhci_device *d=&fixture.devices[0];
    d->report_trb=0; d->storage_interface=(struct usb_storage_interface){.configuration=1,.in=0x81,.out=2,.in_packet=64,.out_packet=64};
    storage_mock=true; bulk_disconnect=true;
    CHECK(!configure_storage(d) && !d->block); bulk_disconnect=false; detach(d); CHECK(!d->occupied && allocated==48 && !block_at(0));
    /* An offline mounted child also pins its hub ancestry against reuse. */
    reset_fixture(); hub_tiers=1; xhci_ports(&fixture);
    struct xhci_device *hub=&fixture.devices[0]; d=&fixture.devices[1];
    d->report_trb=0; d->storage_interface=(struct usb_storage_interface){.configuration=1,.in=0x81,.out=2,.in_packet=64,.out_packet=64};
    storage_mock=true; CHECK(configure_storage(d));
    uint8_t hub_read[512]; hub->hub_pending=true;
    CHECK(block_read(d->block,0,1,hub_read,512)==BLOCK_OK && d->bot.online); hub->hub_pending=false;
    d->suppressed=true; unsigned int saved_bulk=bulk_calls;
    CHECK(block_read(d->block,0,1,hub_read,512)==BLOCK_BUSY && bulk_calls==saved_bulk); d->suppressed=false;
    hub->suppressed=true; CHECK(block_read(d->block,0,1,hub_read,512)==BLOCK_BUSY && bulk_calls==saved_bulk); hub->suppressed=false;
    struct block_device *p=block_partition(d->block,"retained-hub-child",1,98); CHECK(p && block_retain(p));
    detach(hub); CHECK(hub->occupied && hub->slot && !hub->active && d->occupied && d->storage_retired && d->parent==hub);
    block_release(p); detach(hub); CHECK(!occupied_count() && allocated==48 && !block_at(0));
    return 0;
}

__declspec(dllexport) int validate_xhci_mouse(void)
{
    reset_fixture();xhci_ports(&fixture);
    struct xhci_device *keys=&fixture.devices[0];keys->report[0]=2;keys->report[2]=keys->report[3]=20;
    struct xhci_trb keys_event={keys->report_trb,1u<<24,(32u<<10)|(keys->dci<<16)|(keys->slot<<24)};
    xhci_report_event(&fixture,&keys_event);CHECK(raw_presses==2 && !raw_releases);
    detach(keys);CHECK(raw_releases==2);
    reset_fixture();mouse_fixture=true;xhci_ports(&fixture);
    struct xhci_device *d=&fixture.devices[0];
    CHECK(occupied_count()==1 && d->active && d->mouse && pointer_device==d && allocated==48);
    CHECK(((struct xhci_trb *)(uintptr_t)d->report_trb)->status==8);
    d->report[0]=7;d->report[1]=128;d->report[2]=127;
    struct xhci_trb event={d->report_trb,(13u<<24)|5u,(32u<<10)|(d->dci<<16)|(d->slot<<24)};
    xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==1 && mouse_dx==-128 && mouse_dy==127 && mouse_buttons==7 && !emitted_keys);
    d->report[0]=0;d->report[1]=0;d->report[2]=1;event.parameter=d->report_trb;event.status=(13u<<24)|5u;
    xhci_report_event(&fixture,&event);CHECK(mouse_calls==2 && mouse_dx==0 && mouse_dy==1);
    d->report[2]=255;event.parameter=d->report_trb;xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==3 && mouse_dx==0 && mouse_dy==-1);
    d->report[1]=1;d->report[2]=1;event.parameter=d->report_trb;xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==4 && mouse_dx==1 && mouse_dy==1);
    d->report[0]=8;event.parameter=d->report_trb;xhci_report_event(&fixture,&event);CHECK(mouse_calls==4 && fixture.errors==1);
    d->report[0]=0;event.parameter=d->report_trb;event.status=(13u<<24)|6u;xhci_report_event(&fixture,&event);CHECK(mouse_calls==4 && fixture.errors==2);
    /* Wheel input is forwarded, while a further vendor byte is ignored. */
    d->report[0]=1;d->report[3]=255;event.parameter=d->report_trb;event.status=(13u<<24)|4u;
    xhci_report_event(&fixture,&event);CHECK(mouse_calls==5 && d->active && mouse_buttons==1 && mouse_wheel==-1);
    d->report[3]=1;event.parameter=d->report_trb;event.status=(13u<<24)|3u;xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==6 && d->active && mouse_wheel==1);
    event.parameter=d->report_trb;event.status=1u<<24;xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==7 && d->active && d->report_valid==7 && d->report_completions==9 && d->report_arms==10);
    event.parameter=d->report_trb;event.status=(13u<<24)|9u;xhci_report_event(&fixture,&event);
    CHECK(mouse_calls==7 && d->report_invalid==3 && d->active);
    fixture.ports=2;attach(&fixture,0,2,1,1);CHECK(occupied_count()==1 && pointer_device==d);
    detach(d);CHECK(!occupied_count() && !pointer_device && mouse_disconnects==1 && allocated==48);
    event.status=1u<<24;xhci_report_event(&fixture,&event);CHECK(mouse_calls==7);
    attach(&fixture,0,1,1,1);CHECK(occupied_count()==1 && pointer_device==d && allocated==48);
    detach(d);CHECK(mouse_disconnects==2 && allocated==48);
    return 0;
}
