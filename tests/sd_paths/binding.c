#include "bb_paths.h"
#include "bb_gen.h"
#include <string.h>
#include <sys/stat.h>
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
static pthread_barrier_t launch;
static void publish(const char *folder, const char *owner) {
    bbg_game game = {.system_dir="Saves/Games", .save_name="Player"};
    strcpy(game.owner,owner);
    snprintf(game.game_dir,sizeof game.game_dir,"Saves/Games/%s",folder);
    snprintf(game.backup_dir,sizeof game.backup_dir,"Saves/Backups/%s",folder);
    game.lease=bbg_lease_take(owner);
    assert(game.lease && bbg_swap(&game,&(bbg_source){.kind=BBG_KIND_MOVE})==BBG_OK);
    bbg_lease_drop(owner,game.lease);
}
static void *read_slot(void *arg) {
    const char *dir = arg;
    pthread_barrier_wait(&launch);
    for(unsigned i=0;i<20000;i++) {
        unsigned n; uint32_t g;
        char name[BBG_SAVE_NAME];
        assert(bbg_folder_save_name("Saves/Games/A",name) && !strcmp(name,"Player"));
        if (bbp_bound_playthrough(dir,&n,&g)) {
            if (*dir=='A') assert(n==2 && g==7);
            else assert(n==3 && g==11);
        } else assert(n==1 && g==1);
    }
    return NULL;
}
int main(void) {
    pthread_t a,b;
    assert(bbg_boot("Saves") && !mkdir("Saves/Games",0700));
    publish("A","aaaaaaaaaaaaaaaa");
    uint32_t before=bbg_changes();
    assert(bbp_bind_playthrough("A",2,7));
    assert(!pthread_barrier_init(&launch,NULL,3));
    assert(!pthread_create(&a,NULL,read_slot,"A"));
    assert(!pthread_create(&b,NULL,read_slot,"B"));
    pthread_barrier_wait(&launch);
    publish("B","bbbbbbbbbbbbbbbb");
    assert(bbg_changes()!=before);
    for(unsigned i=0;i<2000;i++){
        assert(bbp_bind_playthrough("B",3,11));
        assert(bbp_bind_playthrough(NULL,0,0));
        assert(bbp_bind_playthrough("A",2,7));
    }
    assert(!pthread_join(a,NULL)); assert(!pthread_join(b,NULL));
    puts("slot snapshot assertions passed");
}
