#include "resident_module.h"
#include "covers_worker_io.h"
#include "cold_code.h"

BB_MENU_OBJECT_TEXT_CONST;

static const bb_cover_worker_io ports = {
#define COVER_PORT(fn) .fn = &fn,
#include "covers_worker_io.inc"
#undef COVER_PORT
};

void covers_worker_bind(void)
{
 bb_resident_exports_get()->cover_worker->bind(&ports);
}

BB_MENU_CODE __attribute__((noipa))
size_t write_transfer_chunk(void *p, size_t sz, size_t n, void *ud)
{
	cover_file_t *m = ud;
	if (sz && n > (m->limit - m->len) / sz) { m->full = true; return 0; }
	size_t add = sz * n;
	size_t wrote = fwrite(p, 1, add, m->file);
	m->len += wrote;
	return wrote;
}

void covers_lane_close(cover_lane *lane)
{
 bb_resident_exports_get()->cover_worker->close_lane(lane);
}

void covers_lane_free(cover_lane *lane)
{
 bb_resident_exports_get()->cover_worker->free_lane(lane);
}

void covers_state_flush(void)
{
 bb_resident_exports_get()->cover_worker->flush();
}

enum spine_logo_answer covers_spine_download(cover_lane *lane, const cover_record *record, spine_logo_pixels *out)
{
 return bb_resident_exports_get()->cover_worker->spine(lane, record, out);
}

#ifdef BB_NES_STUDIO
uint32_t * covers_recipe_download(cover_lane *lane, const cover_record *record, int *w, int *h)
{
 return bb_resident_exports_get()->cover_worker->recipe(lane, record, w, h);
}
#endif

void covers_worker_main(void *arg)
{
 bb_resident_exports_get()->cover_worker->run(arg);
}

#ifdef __3DS__
BB_MENU_CODE bool covers_forwarder_icon(int id, uint16_t icon[BB_FORWARDER_ICON_PIXELS],
                                        bb_forwarder_icon_convert convert)
{
 if (sw_nocovers || !covers_library_begin())
  return false;
 bool ok = bb_resident_exports_get()->cover_worker->icon(id, icon, convert);
 covers_library_end();
 return ok;
}
#endif
