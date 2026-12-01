#include <stdio.h>
#include <stdlib.h>
#include "cold_code.h"
#include "whatsnew.h"

/* Notes live in RomFS so longer releases never move the core's data. */
static const char notes_path[] BB_MENU_CONST = "romfs:/gfx/whatsnew.txt";
BB_MENU_CODE char *bb_whatsnew_read_asset(void)
{
 FILE *file=fopen(notes_path,"rb");
 if(!file)return NULL;
 long length=fseek(file,0,SEEK_END)==0?ftell(file):-1;
 char *text=length>0 && fseek(file,0,SEEK_SET)==0?malloc((size_t)length+1):NULL;
 if(text) {
  if(fread(text,1,(size_t)length,file)==(size_t)length)text[length]=0;
  else {free(text);text=NULL;}
 }
 fclose(file);
 return text;
}
