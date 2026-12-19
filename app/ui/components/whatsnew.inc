/* Release notes use the shared Round 15 bar-card screen on 3DS (ruled card on host tests). */
#ifdef __3DS__
static PSX3D_COLD void whatsnew_r15_row(int i,void *ud,r15_row_view *r)
{notes_card *c=ud;r->label=c->lines[i];}
static PSX3D_COLD void notes_paper(flist_t *list,int rows,int selected,const ui_card_t *card,
 const ui_button_t *buttons,int nbuttons)
{
 r15_bar_card_draw_cb(list,card->title,NULL,NULL,rows,selected,whatsnew_r15_row,current,buttons,nbuttons);
}
#else
static PSX3D_COLD void notes_paper(flist_t *list,int rows,int selected,const ui_card_t *card,
 const ui_button_t *buttons,int nbuttons)
{
 ui_card_draw(list,rows,selected,row,current,card);
 ui_bar_draw(buttons,nbuttons);
}
#endif
