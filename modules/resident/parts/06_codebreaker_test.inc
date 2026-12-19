static void test_part_codebreaker(const bb_resident_exports *exp)
{
 assert(exp->codebreaker && exp->codebreaker->valid);
 assert(exp->codebreaker->valid("82025840 0044"));
 assert(!exp->codebreaker->valid("92025840 0044"));
 assert(!exp->codebreaker->valid("zzzzzzzz zzzz"));
}
