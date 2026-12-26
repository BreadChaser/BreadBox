// Real controller, synthetic system shelves. Catalog names intentionally differ from the shown titles.
static const char *next_query;
const char *dev_search_text(void) { return next_query; }
static bool search_press(shelf_view *v, u32 key)
{
 v->t += .5f;
 return search_keys(v, &key, 0);
}
static void test_search(void)
{
 shelf_box games[6] = {0};
 shelf_row shelves[] = {{.box=games,.n=1},{.system=&sys_ps,.box=games,.n=4},
                        {.system=&sys_gb,.box=games+4,.n=2}};
 shelf_view v = {.rows=shelves,.nrows=3,.total=49,.hsel=1};
 const char *titles[] = {"Finál Orbit","Alpha Fin","Zeta Fin","Final Orbit (USA)","星の旅","École"};
 for (int i=0;i<6;i++) {
  shelf_box *b=&games[i];
  b->system=i<4?&sys_ps:&sys_gb;
  b->row=i%4;
  bb_catalog_item item;
  assert(bb_library_item(b->system,b->row,&item));
  bb_library_key(b->system,&item);
  strcpy(b->key,item.key);
  strcpy(b->title,titles[i]);
 }
 assert(search_wall_index(&v)==1 && !search_press(&v,KEY_UP));
 v.total=50;
 assert(search_wall_index(&v)==2 && v.hsel==1);
 search_wall_focus(&v,1);
 assert(search_press(&v,KEY_UP) && !search_wall_index(&v));
 next_query="!cancel";
 assert(search_press(&v,KEY_A) && !search_results() && !search_wall_index(&v));
 v.row=2; v.sel[1]=2; v.sel[2]=0; v.hsel=2; v.hcur=1.5f;
 assert(search_press(&v,KEY_UP) && search_press(&v,KEY_LEFT) && v.hsel==2);
 next_query="    ";
 assert(search_press(&v,KEY_A) && !search_results());
 next_query="　  　";
 assert(search_press(&v,KEY_A) && !search_results());
 next_query="gba";
 assert(search_press(&v,KEY_A) && page.count==0);
 next_query="  FIN   ";
 assert(search_press(&v,KEY_A) && page.count==4 && page.focus==1 && v.pidx==0);
 assert(page.hit[1].at==3 && page.hit[2].at==1 && page.hit[3].at==2);
 assert(search_press(&v,KEY_R) && page.focus==4);
 assert(search_press(&v,KEY_L) && page.focus==0);
 next_query="!cancel";
 assert(search_press(&v,KEY_A) && !strcmp(page.query,"FIN") && page.focus==0);
 assert(search_press(&v,KEY_DOWN) && search_press(&v,KEY_DOWN));
 assert(search_press(&v,KEY_A) && search_card() && v.pidx==3);
 assert(search_press(&v,KEY_B) && page.focus==2 && search_results());
 shelf_box tmp=games[0];games[0]=games[3];games[3]=tmp;
 search_restore(&v);
 assert(v.row==2 && v.sel[1]==2 && v.sel[2]==0 && v.hsel==2 && v.hcur==1.5f);
 search_rebuilt(&v);
 assert(page.focus==2 && v.pidx==0 && !strcmp(page.key,games[0].key));
 ps_count=3;
 assert(search_press(&v,KEY_A) && !search_card());
 search_restore(&v);
 assert(v.row==2 && v.sel[1]==2 && v.sel[2]==0 && v.hsel==2 && v.hcur==1.5f);
 search_rebuilt(&v);
 assert(page.count==3 && strcmp(page.key,games[0].key));
 ps_count=4;
 assert(search_press(&v,KEY_L));
 next_query="　orbit　TEKKEN　";
 assert(search_press(&v,KEY_A) && page.count==1 && v.pidx==3);
 assert(search_press(&v,KEY_UP));
 next_query="の旅";
 assert(search_press(&v,KEY_A) && page.count==1 && v.row==2);
 assert(search_press(&v,KEY_UP));
 next_query="ecole";
 assert(search_press(&v,KEY_A) && page.count==1 && v.pidx==1);
 assert(search_press(&v,KEY_UP));
 next_query="absent";
 assert(search_press(&v,KEY_A) && page.count==0 && page.focus==0);
 assert(search_press(&v,KEY_B) && !search_results() && !search_wall_index(&v));
 assert(v.row==2 && v.sel[1]==2 && v.sel[2]==0 && v.hsel==2 && v.hcur==1.5f);
 next_query="ecole";
 assert(search_press(&v,KEY_A) && v.sel[2]==1);
 search_restore(&v); // START
 assert(v.level==SHELF_ALL && v.sel[2]==0 && v.hsel==2);
 search_reset();
 search_wall_focus(&v,0);
 assert(search_press(&v,KEY_DOWN) && search_wall_index(&v)==1);
 next_query=NULL;
 search_reset();
}

// Exercise a larger input than the physical shelf cache without changing its capacity.
static void test_search_scale(void)
{
 enum { N=2000 };
 shelf_box *games=calloc(N,sizeof(*games));
 assert(games);
 shelf_row row={.system=&sys_gb,.box=games,.n=N};
 shelf_view v={.rows=&row,.nrows=1,.total=N};
 int saved=gb_count;
 gb_count=N;
 for(int i=0;i<N;i++) {
  bb_catalog_item item;
  assert(bb_library_item(&sys_gb,i,&item));
  games[i].system=&sys_gb;
  games[i].row=i;
  strcpy(games[i].key,item.key);
  snprintf(games[i].title,sizeof(games[i].title),"Orbit %04d",N-i);
 }
 collection_search search={0};
 clock_t start=clock();
 assert(search_collect(&search,&v,"orbit",false));
 double ms=1000.0*(clock()-start)/CLOCKS_PER_SEC;
 assert(search.count==N && search.hit[0].at==N-1 && search.hit[N-1].at==0);
 printf("search: %d synthetic titles, %.3f ms host CPU\n",N,ms);
 shelf_free(search.hit);
 free(games);
 gb_count=saved;
}
