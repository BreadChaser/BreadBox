/* The app's GBA code validator against the shared vectors (tests/cheatdb/gba_code_vectors.txt; gba_code.py runs the packer's). */
#include "gba_cheat_code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv)
{
 FILE *f = fopen(argc > 1 ? argv[1] : "tests/cheatdb/gba_code_vectors.txt", "r");
 char line[512];int bad = 0, n = 0;
 if(!f){perror("vectors");return 1;}
 while(fgets(line, sizeof line, f)) {
  if(line[0] == '#' || line[0] == '\n')continue;
  line[strcspn(line, "\n")] = 0;
  char *tab = strchr(line, '\t');
  if(!tab){fprintf(stderr, "bad vector line: %s\n", line);return 1;}
  *tab = 0;
  bool want = !strcmp(line, "ok");
  if(gba_cheat_code_valid(tab + 1) != want){fprintf(stderr, "MISMATCH %s: %s\n", line, tab + 1);bad++;}
  n++;
 }
 /* 64 words are the most; a 65th is refused. A null code is refused. */
 char many[65 * 14 + 1] = "";
 for(int i = 0; i < 65; i++){strcat(many, i ? "+32000010 0001" : "32000010 0001");}
 if(gba_cheat_code_valid(many)){fprintf(stderr, "65 words accepted\n");bad++;}
 many[64 * 14 - 1] = 0;
 if(!gba_cheat_code_valid(many)){fprintf(stderr, "64 words refused\n");bad++;}
 if(gba_cheat_code_valid(NULL)){fprintf(stderr, "NULL accepted\n");bad++;}
 printf("GBA code validator: %d vectors, %d wrong%s\n", n, bad, bad ? " FAIL" : " PASS");
 return bad != 0;
}
