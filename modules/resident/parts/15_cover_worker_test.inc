static void test_part_cover_worker(const bb_resident_exports *exp)
{
 exp->cover_worker->bind(NULL);
 exp->cover_worker->close_lane(NULL);
 exp->cover_worker->free_lane(NULL);
 exp->cover_worker->flush();
 assert(exp->cover_worker->spine(NULL, NULL, NULL) == SPINE_LOGO_STOP);
 assert(!exp->cover_worker->recipe(NULL, NULL, NULL, NULL));
 exp->cover_worker->run(NULL);
 assert(!exp->cover_worker->icon(0, NULL, NULL));
}
