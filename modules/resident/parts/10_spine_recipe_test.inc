static void test_part_spine_recipe(const bb_resident_exports *exp)
{
 bb_spine_recipe recipe;
 assert(exp->spine_recipe->parse("95a1e40d 1 0 0 65535 65535 0 0 65535 65535 90 0 0\n", &recipe, sscanf));
 assert(recipe.count == 1 && recipe.cut[0].angle == 90);
 const uint32_t cover = 0xff4411ff;
 uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH];
 assert(!exp->spine_recipe->render(&recipe, &cover, 1, 1, panel)); /* mismatched fingerprint */
 assert(exp->spine_recipe->stock("Duck Hunt (World)", 0) == 0xff100e0e);
 uint32_t mark[64] = { [2] = 0xff0000ff, [3] = 0xff0000ff, [6] = 0xff0000ff, [7] = 0xff0000ff };
 bb_spine_oval_layout layout;
 assert(exp->spine_recipe->oval(mark, 8, 8, 1, 0, 0, 32, 220, &layout));
 assert(layout.uv_bottom == .8125f && layout.top + layout.length == 187);
}
