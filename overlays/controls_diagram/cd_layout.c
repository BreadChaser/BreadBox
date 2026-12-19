#include "cd_picture.h"

/* The old two-way selector remains compatible. The slate needs model detection at the caller. */
const cd_layout_t *cd_slate_layout(void)
{
 static const cd_layout_t slate={slate_family,sizeof(slate_family)/sizeof(slate_family[0])};
 return &slate;
}
const cd_layout_t *cd_layout(bool new_model)
{
 static const cd_layout_t old={old_family,sizeof(old_family)/sizeof(old_family[0])};
 static const cd_layout_t now={new_family,sizeof(new_family)/sizeof(new_family[0])};
 return new_model?&now:&old;
}
cd_rect cd_hotkey_row(unsigned i){return (cd_rect){84,(int16_t)(40+i*36),226,32};}
