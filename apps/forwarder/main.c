#include <3ds.h>

#include "bb_forwarder_arg.h"

void __appInit(void)
{
	if (R_FAILED(srvInit()) || R_FAILED(aptInit()))
		svcExitProcess();
}

void __appExit(void)
{
	aptExit();
	srvExit();
}

static const volatile struct {
	char marker[BB_FORWARDER_SLOT_MARKER_SIZE];
	uint8_t arg[BB_FORWARDER_ARG_SIZE];
} target = { .marker = BB_FORWARDER_SLOT_MARKER };

static int show_error(const char *text)
{
	errorConf error;
	errorInit(&error, ERROR_TEXT_WORD_WRAP, CFG_LANGUAGE_EN);
	errorText(&error, text);
	errorDisp(&error);
	return 1;
}

int main(void)
{
	uint8_t arg[BB_FORWARDER_ARG_SIZE];
	for (size_t i = 0; i < sizeof(arg); ++i)
		arg[i] = target.arg[i];
	if (!bb_forwarder_arg_valid(arg, sizeof(arg)))
		return show_error("This shortcut could not be read. Create it again in BreadBox.");

	u64 title = BB_FORWARDER_BREADBOX_TITLE;
	AM_TitleInfo info = {0};
	if (R_FAILED(amInit()))
		return show_error("Could not check for BreadBox. Try opening BreadBox from the HOME Menu.");
	Result result = AM_GetTitleInfo(MEDIATYPE_SD, 1, &title, &info);
	amExit();
	if (R_FAILED(result) || info.titleID != title)
		return show_error("Install BreadBox to open this shortcut.");

	aptSetChainloader(title, MEDIATYPE_SD);
	aptSetChainloaderArgs(arg, sizeof(arg), NULL);
	return 0;
}
