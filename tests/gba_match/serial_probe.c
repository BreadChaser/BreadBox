/* Register-level serial probes with no cartridge code. */
#include <assert.h>
#include "common.h"
u16 io_registers[512];
u32 netplay_num_clients, netplay_client_id;
void rfu_reset(void) {}
bool rfu_update(unsigned cycles) { (void)cycles; return false; }
u32 rfu_transfer(u32 value) { return value; }
void serialproto_reset(void) {}
void serialpoke_master_send(void) {}
void serialaw_master_send(void) {}
bool serialpoke_update(unsigned cycles) { (void)cycles; return false; }
bool serialaw_update(unsigned cycles) { (void)cycles; return false; }
u32 gbp_transfer(u32 value) { return value; }
int main(void) {
    serial_mode = SERIAL_MODE_DISABLED;
    write_ioreg(REG_RCNT, 0);
    write_siocnt(0x2000);
    assert(read_ioreg(REG_SIOCNT) == 0x200c);
    write_siocnt(0x2003);
    assert(read_ioreg(REG_SIOCNT) == 0x200f);
    /* A ready-master probe must reject an unattached unit. */
    assert((read_ioreg(REG_SIOCNT) & 0x8c) != 8);
    write_siocnt(0x2083);
    assert(read_ioreg(REG_SIOCNT) & 4);
    /* Connected protocol modes retain their master and child identities. */
    serial_mode = SERIAL_MODE_SERIAL_POKE;
    netplay_num_clients = 1;
    write_siocnt(0x2003);
    assert(read_ioreg(REG_SIOCNT) == 0x200b);
    assert((read_ioreg(REG_SIOCNT) & 0x8c) == 8);
    netplay_client_id = 1;
    write_siocnt(0x2003);
    assert(read_ioreg(REG_SIOCNT) == 0x201f);
    /* Switching away from multiplayer does not force the normal-mode SI bit. */
    serial_mode = SERIAL_MODE_DISABLED;
    write_ioreg(REG_SIOCNT, 0);
    write_siocnt(0);
    assert(read_ioreg(REG_SIOCNT) == 0);
    return 0;
}
