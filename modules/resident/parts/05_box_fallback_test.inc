static void test_part_box_fallback(const bb_resident_exports *exp)
{
 assert(!exp->box_strap_extract(BOX_FRONT_JEWEL, NULL, 0, 0));
 assert(!exp->box_front_paint(BOX_FRONT_NONE, "", NULL, 0, NULL, NULL));
}
