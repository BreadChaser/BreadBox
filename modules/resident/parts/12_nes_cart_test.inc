static void test_part_nes_cart(const bb_resident_exports *exp)
{
#if BB_NES_RESIDENT_CART
 const uint8_t head[16]={'N','E','S',26,1,0};
 const bb_probe_input in={.head=head,.head_len=sizeof(head),.size=16+16384,.name="Test.nes"};
 bb_entry entry={0};
 assert(exp->nes_cart->probe(NULL,&in,&entry)==BB_PROBE_YES && !strcmp(entry.title,"Test"));
 bb_content_id id;
 assert(!exp->nes_cart->read(NULL,NULL,&id,NULL,NULL,NULL,NULL,
#if BB_NEW_GAME_FOLDERS
                            NULL,
#endif
                            NULL,NULL));
#else
 (void)exp;
#endif
}
