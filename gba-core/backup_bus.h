#ifndef GPSP_BACKUP_BUS_H
#define GPSP_BACKUP_BUS_H

/* GBATEK, Accessing SRAM Area by 16bit/32bit: one addressed byte is written,
 * selected from the source by the original address's byte lane. */
#if defined(__GNUC__)
#define BACKUP_BUS_COLD __attribute__((noinline, cold, section(".psx3d_cold.text.gba_backup")))
#else
#define BACKUP_BUS_COLD
#endif
static BACKUP_BUS_COLD void backup_bus_store16(uint32_t address, uint32_t value)
{
  write_backup(address & 0xFFFF, (value >> ((address & 1) * 8)) & 0xFF);
}
static BACKUP_BUS_COLD void backup_bus_store32(uint32_t address, uint32_t value)
{
  write_backup(address & 0xFFFF, (value >> ((address & 3) * 8)) & 0xFF);
}
#define write_backup16() backup_bus_store16(address, value)
#define write_backup32() backup_bus_store32(address, value)

/* The interpreter must preserve the save bus lane before memory dispatch.
 * Other regions retain ARM store alignment. */
static inline uint32_t backup_store_address(uint32_t address, unsigned mask)
{
  return (address >> 24) == 0x0E ? address : address & ~mask;
}

#endif
