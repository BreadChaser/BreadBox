/* The description box turns pages for a text longer than its lines (cheat names reach 194 bytes): never cut, never out of range. */
#include <assert.h>
#include <stdio.h>
#include "ui_desc_page.h"

int main(void)
{
 assert(ui_desc_pages(0, 3) == 1 && ui_desc_pages(3, 3) == 1 && ui_desc_pages(4, 3) == 2 && ui_desc_pages(6, 3) == 2 && ui_desc_pages(7, 3) == 3);
 assert(ui_desc_pages(5, 0) == 1);   /* no lines: one page, no division by zero */
 for (int total = 0; total < 40; total++)
  for (int lines = 1; lines <= 6; lines++) {
   const int pages = ui_desc_pages(total, lines);
   int seen = 0;
   for (int page = -7; page < 3 * pages; page++) {
    const int first = ui_desc_first_line(page, pages, lines);
    assert(first >= 0 && first < (total > lines ? total : lines));   /* a page starts inside the text */
    if (page >= 0 && page < pages) seen += first == page * lines;
   }
   assert(seen == pages);   /* every line is on exactly one page: page n starts at n * lines */
   assert(pages == 1 || (pages - 1) * lines < total);   /* the last page is not empty */
  }
 /* the page turns every UI_DESC_PAGE_S seconds, wraps, and a one-page text never moves */
 assert(ui_desc_page_at(3, 0, 3) == 0 && ui_desc_page_at(3, 2, 3) == 0 && ui_desc_page_at(3, 3, 3) == 1);
 assert(ui_desc_page_at(3, 8, 3) == 2 && ui_desc_page_at(3, 9, 3) == 0 && ui_desc_page_at(1, 99, 3) == 0);
 puts("description box pages PASS");
 return 0;
}
