#include "covers_internal.h"
#include "box_fallback.h"
#include "cold_code.h"
#include "shelf_frame.h"

BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;

enum { FONT_BYTES = 42668 };
_Static_assert((int)COVER_TEX == (int)BOX_FRONT_EDGE, "Generated front texture size");

static box_front_style front_style(const cover_record *r)
{
	// Legacy library rows are PlayStation even when their descriptor is unavailable.
	const bb_package *package = r->system ? r->system->package : NULL;
	return package ? package->fallback_front : r->system ? BOX_FRONT_NONE : BOX_FRONT_JEWEL;
}

struct cover_donor {
	box_front_strap *strip;
	unsigned references;
	u8 region;
};

static void release_donor(struct cover_donor *donor)
{
	if (donor && --donor->references == 0) {
		free(donor->strip);
		free(donor);
	}
}

// The caller holds the list lock after draining the cover lanes.
void covers_release_donors(void)
{
	for (int style = BOX_FRONT_JEWEL; style <= BOX_FRONT_CARTON; style++) {
		release_donor(covers_core->front_donor[style]);
		covers_core->front_donor[style] = NULL;
	}
}

// Launch drain has stopped the lanes. Keep the logo requests and cached-file flags.
void covers_drop_shelf_art(void)
{
	covers_lock();
	for (int i = 0; i < BB_MAX_SYSTEMS; i++) {
		free(covers_logos[i].px);
		covers_logos[i].px = NULL;
	}
	covers_release_donors();
	LightLock_Unlock(&covers_list_lock);
}

// Called with the cover list lock. Only an accepted preferred donor can replace the first strip.
bool covers_strap_stale(u8 stamp)
{
	unsigned style = stamp >> 2;
	if (style == BOX_FRONT_NONE || style > BOX_FRONT_CARTON) return false;
	const struct cover_donor *donor = covers_core->front_donor[style];
	return donor && donor->region > (stamp & 3);
}

static u8 donor_region(const cover_record *r)
{
	return strstr(r->key, "(USA") || strstr(r->key, "(World") ||
	       strstr(r->path, "(USA") || strstr(r->path, "(World") ? 2 : 1;
}

void covers_offer_strap(const cover_record *r, const cover_t *cover)
{
	box_front_style style = front_style(r);
	if (style == BOX_FRONT_NONE || !cover->data || cover->w < 64 || cover->h < 64 ||
	    cover->w > COVER_TEX || cover->h > COVER_TEX) return;
	u8 region = donor_region(r);
	covers_lock();
	struct cover_donor *current = covers_core->front_donor[style];
	bool wanted = !current || current->region < region;
	LightLock_Unlock(&covers_list_lock);
	if (!wanted) return;

	uint32_t *pixels = malloc((size_t)cover->w * cover->h * sizeof(*pixels));
	if (!pixels) return;
	covers_unpack(cover->data, cover->w, cover->h, pixels);
	box_front_strap *strip = box_front_strap_extract(style, pixels, cover->w, cover->h);
	free(pixels);
	if (!strip) return;
	struct cover_donor *donor = malloc(sizeof(*donor));
	if (!donor) {
		free(strip);
		return;
	}
	*donor = (struct cover_donor){ strip, 1, region };
	covers_lock();
	current = covers_core->front_donor[style];
	if (!current || current->region < region) {
		covers_core->front_donor[style] = donor;
		release_donor(current);
		donor = NULL;
	}
	release_donor(donor);
	LightLock_Unlock(&covers_list_lock);
}

bool covers_generated_front(const cover_record *r, bool retry, cover_t *cover)
{
	if (covers_quit || covers_paused) return false;
	box_front_style style = front_style(r);
	if (style == BOX_FRONT_NONE) return false;

	FILE *file = fopen("romfs:/font/box_caps.cov", "rb");
	if (!file) return false;
	unsigned char *font = malloc(FONT_BYTES);
	bool loaded = font && fread(font, 1, FONT_BYTES, file) == FONT_BYTES;
	fclose(file);

	u8 *packed = loaded ? covers_buf_alloc() : NULL;
	uint32_t *pixels = packed ? malloc(COVER_TEX * COVER_TEX * sizeof(*pixels)) : NULL;
	u8 stamp = style << 2;
	if (pixels) {
		char title[sizeof(r->title)];
		memcpy(title, r->title, sizeof(title));
		shelf_frame_title(title, sizeof(title), NULL);
		covers_lock();
		struct cover_donor *donor = covers_core->front_donor[style];
		if (donor) {
			donor->references++;
			stamp |= donor->region;
		}
		LightLock_Unlock(&covers_list_lock);
		loaded = box_front_paint_strap(style, title, font, FONT_BYTES, pixels, donor ? donor->strip : NULL);
		covers_lock();
		release_donor(donor);
		LightLock_Unlock(&covers_list_lock);
		if (loaded) covers_pack(pixels, COVER_TEX, COVER_TEX, packed);
	} else {
		loaded = false;
	}
	free(font);
	free(pixels);
	if (!loaded || covers_quit || covers_paused) {
		covers_buf_free(packed);
		return false;
	}
	*cover = (cover_t){ .data = packed, .w = COVER_TEX, .h = COVER_TEX, .lowres = retry && !sw_nonet,
	                    .brightness = stamp, .publisher = BOX_COVER_GENERATED };
	return true;
}

u64 covers_retry_time(int lane, bool ready_small_spine)
{
	bool abandoned = __atomic_load_n(&covers_lanes[lane].abandon, __ATOMIC_RELAXED);
	if (covers_paused || abandoned || ready_small_spine) return 0;
	u64 retry_at = osGetTime() + 15000;
	u64 net_at = __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED);
	return net_at > retry_at ? net_at : retry_at;
}


// Called with the list lock. A donor repaint does not depend on network state or timing.
bool covers_upgrade_due(const slot_t *slot)
{
	if (slot->state != 3 || slot->upgrading || covers_slot_stale(slot))
		return false;
	return (slot->publisher == BOX_COVER_GENERATED && covers_strap_stale(slot->brightness)) ||
	       (!sw_nonet && slot->lowres && osGetTime() >= slot->retry_at);
}

bool covers_repaint_front(int pick, const cover_record *record, cover_t *cover)
{
	covers_lock();
	slot_t *slot = &covers_slots[pick];
	bool retry = slot->lowres;
	LightLock_Unlock(&covers_list_lock);
	if (!covers_generated_front(record, retry, cover)) return false;
	cover->lowres = retry;
	return true;
}

// Called with the list lock after any new pixels have replaced the old buffer.
void covers_finish_slot_work(slot_t *slot, int lane, bool spine, bool ok, bool retry,
                              const cover_t *cover, bool upgrade)
{
	bool repaint = !spine && cover->publisher == BOX_COVER_REPAINT;
	if (!repaint) {
		slot->retry_at = covers_retry_time(lane, spine && ok && cover->lowres);
	} else if (ok) {
		slot->publisher = BOX_COVER_GENERATED;
	} else if (!covers_paused && !covers_quit && covers_strap_stale(slot->brightness)) {
		// Keep the existing pixels after an allocation failure. Try again on the next slot load.
		u8 stamp = slot->brightness;
		slot->brightness = (stamp & ~3) | covers_core->front_donor[stamp >> 2]->region;
	}
	if (upgrade) {
		slot->upgrading = false;
		if (ok) slot->state = 2;
		else if (!retry && !repaint) slot->lowres = false;
	} else {
		slot->state = ok ? 2 : retry ? 1 : 4;
	}
}
