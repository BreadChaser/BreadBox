static void test_part_spine_paper(const bb_resident_exports *exp)
{
 assert(exp->spine_paper && exp->spine_paper->paper(0, 0, "gba/Advance Wars (USA)", 0u) == 0x2455a2u);
 uint16_t solid_tile[64];
 for(size_t i = 0; i < 64; i++) solid_tile[i] = 0xf800u; /* pure red RGB565 */
 uint32_t edge = exp->spine_paper->edge_stock(solid_tile, 8, 8, 8);
 assert(edge != 0u && ((edge >> 16) & 0xffu) > ((edge >> 8) & 0xffu));
}
