/* Read just the selected picture. A damaged or stale sidecar never
 * supplies the preview of a different state. */
bool history_picture(const hist_entry_t *e,uint16_t *out)
{
 char name[SAFE_PATH_CAP];int n=strlen(e->path);
 bool bak=n>4 && !strcmp(e->path+n-4,".bak");
 snprintf(name,sizeof name,"%.*s.thm%s",bak?n-4:n,e->path,bak?".bak":"");
 FILE *f=fopen(name,"rb");
 if(!f)return false;
 bb_thumb_header t;
 bool ok;
 bb_state_header h;
 FILE *state=fopen(e->path,"rb");
 ok=state && fread(&h,sizeof h,1,state)==1 && bb_state_magic_known(h.magic);
 if(state && fclose(state))ok=false;
 ok=ok && fread(&t,sizeof t,1,f)==1 && !memcmp(t.magic,"BBTHUMB1",8) &&
    t.crc==h.crc && t.w && t.w<=256 && t.h && t.h<=240;
 uint16_t *src=ok?malloc(t.w*t.h*2):NULL;
 ok=src && fread(src,2,t.w*t.h,f)==(size_t)t.w*t.h;
 if(ok){
  unsigned w=256,height=192;
  if(t.w*192>t.h*256)height=256*t.h/t.w;else w=192*t.w/t.h;
  memset(out,0,256*192*2);
  for(unsigned y=0;y<height;y++)for(unsigned x=0;x<w;x++)
   out[(y+(192-height)/2)*256+x+(256-w)/2]=src[(y*t.h/height)*t.w+x*t.w/w];
 }
 free(src);
 ok=ok && fgetc(f)==EOF && !ferror(f);
 return !fclose(f) && ok;
}
