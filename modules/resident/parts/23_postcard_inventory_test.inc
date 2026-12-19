static void test_part_postcard_inventory(const bb_resident_exports *exp)
{
 bb_postcard_inventory *card=NULL;
 assert(!exp->postcard_inventory->update(&card,NULL,NULL,NULL,0,NULL));
 assert(!exp->postcard_inventory->result(card,NULL,NULL,0));
 exp->postcard_inventory->leave(&card);
}
