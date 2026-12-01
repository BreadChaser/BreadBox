#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include "../../include/breadbox/title_version.h"

int main(int argc, char **argv)
{
    /* argv: pairs of "value expected-text" written by check.py from the Python contract. */
    for (int i = 1; i + 1 < argc; i += 2) {
        char text[32];
        unsigned value = (unsigned)strtoul(argv[i], NULL, 10);
        assert(!strcmp(bb_title_version_text(text, sizeof(text), value), argv[i + 1]));
    }
    unsigned major, minor, patch, test;
    for (unsigned value = 0; value <= 65536; ++value) {
        major = minor = patch = test = 999;
        int valid = bb_title_version_decode(value, &major, &minor, &patch, &test);
        if (valid)
            assert(bb_title_version_encode(major, minor, patch) + test == value);
        else
            assert(major == 999 && minor == 999 && patch == 999 && test == 999);
    }
    assert(bb_title_version_encode(0, 9, 4) == 25679);
    assert(bb_title_version_encode(0, 9, 5) == 25743);
    assert(bb_title_version_encode(0, 9, 19) == BB_TITLE_VERSION_INVALID);
    assert(bb_title_version_encode(1, 0, 0) == 32783);
    assert(bb_title_version_encode(3, 0, 0) == BB_TITLE_VERSION_INVALID);
    assert(bb_title_version_encode(0, 16, 0) == BB_TITLE_VERSION_INVALID);
    return 0;
}
