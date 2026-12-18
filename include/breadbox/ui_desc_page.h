#ifndef UI_DESC_PAGE_H
#define UI_DESC_PAGE_H
/* A description longer than the box's lines turns pages: how many, and which one is up after `seconds` on a row. */
static inline int ui_desc_pages(int total, int lines)
{
 return lines > 0 && total > lines ? (total + lines - 1) / lines : 1;
}
static inline int ui_desc_page_at(int pages, unsigned seconds, unsigned page_seconds)
{
 return pages > 1 && page_seconds ? (int)((seconds / page_seconds) % (unsigned)pages) : 0;
}
/* The first line of page `page` (any integer: it wraps). */
static inline int ui_desc_first_line(int page, int pages, int lines)
{
 return ((page % pages + pages) % pages) * lines;
}
#endif
