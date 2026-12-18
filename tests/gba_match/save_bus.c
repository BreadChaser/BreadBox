/* Exercise the exact macros used by the shared memory dispatch. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
static uint8_t battery[65536];
static unsigned calls, last_address;
static void write_backup(unsigned address, unsigned value) {
    assert(value<=255); battery[address]=value; last_address=address; calls++;
}
#include "backup_bus.h"
static void store16(uint32_t address,uint16_t value) { address=backup_store_address(address,1); write_backup16(); }
static void store32(uint32_t address,uint32_t value) { address=backup_store_address(address,3); write_backup32(); }
int main(void) {
    assert(backup_store_address(0x02000103,3)==0x02000100);
    assert(backup_store_address(0x04000129,1)==0x04000128);
    for(unsigned offset=0;offset<4;offset++) {
        memset(battery,0xff,sizeof(battery));calls=0;
        store16(0x0e000100+offset,0xaabb);
        assert(calls==1 && last_address==0x100+offset);
        assert(battery[0x100+offset]==(offset&1?0xaa:0xbb));
        for(unsigned i=0;i<4;i++) if(i!=offset) assert(battery[0x100+i]==0xff);
        memset(battery,0xff,sizeof(battery));calls=0;
        store32(0x0e010100+offset,0xaabbccdd);
        assert(calls==1 && last_address==0x100+offset);
        assert(battery[0x100+offset]==((0xaabbccddu>>(offset*8))&255));
        for(unsigned i=0;i<4;i++) if(i!=offset) assert(battery[0x100+i]==0xff);
    }
    store16(0x0e005555,0xaa00);assert(battery[0x5555]==0xaa);
    store32(0x0e002aaa,0x00550000);assert(battery[0x2aaa]==0x55);
    puts("Save bus: one byte, all halfword/word lanes, mirrors and flash command lanes: PASS");
}
