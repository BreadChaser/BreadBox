#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../app/ui/notice_bar.c"

static bool reject_publish;
static const char *message;

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
	if (reject_publish && !strcmp(to, BBP_NOTICE_FILE ".1")) {
		errno = EIO;
		return -1;
	}
	return __real_rename(from, to);
}

const theme_t *theme(void) { static theme_t colors; return &colors; }
u32 theme_alpha(u32 color, int alpha) { return (color & 0xffffff) | ((u32)alpha << 24); }
u32 ui_bar_color(int which) { assert(which == UI_COL_NOTICE); return 0xffabcdef; }
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 color)
{ (void)x; (void)y; (void)z; (void)w; (void)h; (void)color; }
const char *ui_fit(const char *s, float size, float width)
{ (void)size; (void)width; return s; }
void ui_text_ex(C2D_Font font, float x, float y, float size, u32 color, u32 flags, const char *s)
{ (void)font; (void)x; (void)y; (void)size; (void)color; (void)flags; message = s; }
const char *ui_fit_body(const char *s,float size,float width)
{ (void)size; (void)width; return s; }
void ui_text_body(float x,float y,float size,u32 color,u32 flags,const char *s)
{ (void)x; (void)y; (void)size; (void)color; (void)flags; message = s; }

static void write_bytes(const char *path, const void *bytes, size_t size)
{
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
}

static void check_bytes(const char *path, const void *expected, size_t size)
{
	FILE *f = fopen(path, "rb");
	unsigned char bytes[sizeof(notice_record)];
	assert(size <= sizeof bytes);
	assert(f && fread(bytes, 1, size, f) == size && fgetc(f) == EOF && !fclose(f));
	assert(!memcmp(bytes, expected, size));
}

static void card(const char *directory)
{
	assert(!mkdir(directory, 0700) && !chdir(directory));
	assert(!mkdir("sdmc:", 0700) && !mkdir("sdmc:/3ds", 0700) && !mkdir(BBP_ROOT, 0700));
	assert(!mkdir(BBP_LOGS_DIR, 0700));
}

static void dismissed_notice(notice_record saved)
{
	card("dismissed");
	notice_record dismissed = saved;
	dismissed.retired = saved.seq;
	dismissed.seq++;
	dismissed.flags |= NOTICE_DISMISSED | NOTICE_HAS_RETIREMENT;
	dismissed.crc = notice_crc(&dismissed);
	write_bytes(BBP_LEGACY_NOTICE_FILE ".1", &saved, sizeof saved);
	write_bytes(BBP_LEGACY_NOTICE_FILE ".2", &dismissed, sizeof dismissed);
	/* A staged but unpublished new record is harmless on restart. */
	write_bytes(BBP_NOTICE_FILE ".stage", &saved, sizeof saved);
	ui_postcard_failure_migrate();
	check_bytes(BBP_NOTICE_FILE ".1", &dismissed, sizeof dismissed);
	check_bytes(BBP_LEGACY_NOTICE_FILE ".1", &saved, sizeof saved);
	check_bytes(BBP_LEGACY_NOTICE_FILE ".2", &dismissed, sizeof dismissed);
	ui_postcard_failure_restore();
	assert(!postcard_failure_frames && !postcard_failure_migration_pending);

	/* A later legacy boot must not resurrect a cleared notice. */
	assert(!unlink(BBP_NOTICE_FILE ".1"));
	ui_postcard_failure_migrate();
	assert(access(BBP_NOTICE_FILE ".1", F_OK));
	ui_postcard_failure_restore();
	assert(!postcard_failure_frames);
	assert(!chdir(".."));
}

static void live_notice(const notice_record *saved)
{
	card("live");
	write_bytes(BBP_LEGACY_NOTICE_FILE ".1", saved, sizeof *saved);
	reject_publish = true;
	ui_postcard_failure_migrate();
	assert(postcard_failure_migration_pending && access(BBP_NOTICE_MIGRATION_DIR, F_OK));
	ui_postcard_failure_restore();
	assert(ui_postcard_failure_draw() && !strcmp(message, "Check the SD card."));
	check_bytes(BBP_LEGACY_NOTICE_FILE ".1", saved, sizeof *saved);
	assert(access(BBP_NOTICE_FILE ".1", F_OK));

	reject_publish = false;
	ui_postcard_failure_migrate();
	check_bytes(BBP_NOTICE_FILE ".1", saved, sizeof *saved);
	ui_postcard_failure_restore();
	assert(!postcard_failure_migration_pending && postcard_failure_kept.live);
	assert(postcard_failure_kept.slot == saved->slot && postcard_failure_frames == -POSTCARD_FAILURE_FRAMES);
	assert(!chdir(".."));
}

static void legacy_notices(void)
{
	const unsigned char bytes[] = {1, 5};
	for (unsigned length = 0; length <= sizeof bytes; length++) {
		char dir[] = "legacy-0";
		dir[sizeof dir - 2] += length;
		card(dir);
		write_bytes(BBP_LEGACY_NOTICE_FILE, bytes, length);
		ui_postcard_failure_migrate();
		check_bytes(BBP_NOTICE_FILE, bytes, length);
		check_bytes(BBP_LEGACY_NOTICE_FILE, bytes, length);
		ui_postcard_failure_restore();
		assert(!postcard_failure_migration_pending && postcard_failure_kept.live);
		assert(postcard_failure_kept.source == NOTICE_LEGACY + 1);
		assert(postcard_failure_kept.slot == (length == 2 ? 5 : 0));
		assert(postcard_failure_frames == (length ? -POSTCARD_FAILURE_FRAMES : POSTCARD_FAILURE_FRAMES));
		assert(!chdir(".."));
	}
}

int main(void)
{
	notice_record saved = {.magic=NOTICE_MAGIC, .seq=8, .slot=3, .flags=NOTICE_WORDING, .game="states/first"};
	saved.crc = notice_crc(&saved);
	dismissed_notice(saved);
	live_notice(&saved);
	legacy_notices();
	puts("SD notices: verified live, legacy and dismissed migration plus publication retry");
}
