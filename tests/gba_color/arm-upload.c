#include "../../systems/gba/gba_color.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "upload.h"

int main(void)
{
    check_color_uploads();
    puts("ARM GBA upload: all RGB565 inputs, color choices, pitches and padding match");
    return 0;
}
