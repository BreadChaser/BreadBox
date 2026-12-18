/* The private state never contributes to the board's used count. */
static void held_postcard(void)
{
 char prefix[PATH_LEN];
 assert(snprintf(prefix,sizeof(prefix),"%s/private",dir)<(int)sizeof(prefix));
 int empty,first;states_slots_scan(prefix,&empty,&first);
 seed("private",BB_PS1_QUICK,0xa2,0xa2a2,100);
 int used,free_card;states_slots_scan(prefix,&used,&free_card);
 assert(used==empty && free_card==first && first==0);
}
