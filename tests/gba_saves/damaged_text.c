#define _GNU_SOURCE
#include "playlog.h"
#include "app_paths.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void log_printf(const char *fmt,...){(void)fmt;}
void bb_later(int kind,void (*fn)(void *),void *arg){(void)kind;fn(arg);}
bool bb_later_try(int kind,void (*fn)(void *),void *arg){(void)kind;(void)fn;(void)arg;return false;}
bool bb_index_defer(void (*fn)(void *),void *arg){fn(arg);return true;}
bool bb_index_defer_low(void (*fn)(void *),void *arg){fn(arg);return true;}
bool bb_index_cancelled(void){return false;}
uint64_t svcGetSystemTick(void){return 1;}

int main(int argc,char **argv)
{
	assert(argc==3);
	assert(!mkdir("sdmc:",0700));assert(!mkdir("sdmc:/3ds",0700));
	assert(!mkdir("sdmc:/3ds/BreadBox",0700));assert(!mkdir("sdmc:/3ds/BreadBox/saves",0700));
	const char *which=argv[1],*kind=argv[2];
	char path[PATH_LEN+32],bad[PATH_LEN+40];
	assert(!strcmp(which,"playlog") || !strcmp(which,"favourites"));
	assert(!strcmp(kind,"directory") || !strcmp(kind,"large") || !strcmp(kind,"boundary") || !strcmp(kind,"directory-with-backup") || !strcmp(kind,"directory-prebad"));
	snprintf(path,sizeof(path),"sdmc:/3ds/BreadBox/saves/%s.ini",which);
	snprintf(bad,sizeof(bad),"%s.bad",path);
	if(!strcmp(kind,"directory") || !strcmp(kind,"directory-with-backup") || !strcmp(kind,"directory-prebad"))assert(!mkdir(path,0700));
	else if(!strcmp(kind,"boundary") || !strcmp(kind,"large")) {
		FILE *f=fopen(path,"wb");assert(f);
		char block[4096];memset(block,'x',sizeof(block));
		size_t total=!strcmp(kind,"boundary")?1024*1024:1024*1024+sizeof(block);
		for(size_t n=0;n<total/sizeof(block);n++)assert(fwrite(block,1,sizeof(block),f)==sizeof(block));
		assert(!fclose(f));
	}
	if(!strcmp(kind,"directory-prebad")){FILE *f=fopen(bad,"w");assert(f);fputs("older parked data",f);assert(!fclose(f));}
	if(!strcmp(kind,"directory-with-backup")) {
		char backup[PATH_LEN+40];snprintf(backup,sizeof(backup),"%s.bak",path);
		FILE *f=fopen(backup,"w");assert(f);
		if(!strcmp(which,"playlog"))fputs("[gba:KNOWN]\nlast=42\nseconds=7\n",f);
		else fputs("gba:KNOWN\n",f);
		assert(!fclose(f));
	}
	playlog_init();
	struct stat st;
	if(!strcmp(kind,"boundary"))assert(!stat(path,&st) && S_ISREG(st.st_mode) && st.st_size==1024*1024);
	else if(!strcmp(kind,"directory-prebad")) {
		assert(!stat(bad,&st) && S_ISREG(st.st_mode));
		snprintf(bad,sizeof(bad),"%s.bad2",path);assert(!stat(bad,&st) && S_ISDIR(st.st_mode));
	} else {
		assert(!stat(bad,&st));
		if(!strcmp(kind,"directory") || !strcmp(kind,"directory-with-backup"))assert(S_ISDIR(st.st_mode));
		else {
		assert(S_ISREG(st.st_mode) && st.st_size>1024*1024);
		FILE *f=fopen(bad,"rb");assert(f);char edge;
		assert(fread(&edge,1,1,f)==1 && edge=='x');assert(!fseek(f,-1,SEEK_END));
		assert(fread(&edge,1,1,f)==1 && edge=='x');assert(!fclose(f));
		}
	}
	if(!strcmp(kind,"directory-with-backup")) {
		assert(!stat(path,&st) && S_ISREG(st.st_mode));
		if(!strcmp(which,"playlog"))assert(playlog_last("gba:KNOWN")==42 && playlog_seconds("gba:KNOWN")==7);
		else assert(playlog_favourite_count()==1 && playlog_favourite("gba:KNOWN"));
	}
	if(!strcmp(which,"playlog"))assert(!playlog_last("gba:NOT-THERE") && !playlog_seconds("gba:NOT-THERE"));
	else if(strcmp(kind,"boundary") && strcmp(kind,"directory-with-backup"))assert(!playlog_favourite_count() && !playlog_favourite("gba:NOT-THERE"));
	printf("PASS: %s %s preserved as .bad; safe fallback loaded\n",which,kind);
	return 0;
}
