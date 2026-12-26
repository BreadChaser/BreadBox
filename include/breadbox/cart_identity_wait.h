#pragma once
#include <stdbool.h>

typedef bool (*bb_cart_cancel)(void *);
typedef bool (*bb_cart_compute)(void *,bb_cart_cancel,void *);
#if defined(__3DS__) || defined(BB_CART_WAIT_TEST)
bool bb_cart_identity_wait(bb_cart_compute,void *,bb_cart_cancel,void *);
#else
static inline bool bb_cart_identity_wait(bb_cart_compute compute,void *data,bb_cart_cancel stop,void *arg)
{
 return compute(data,stop,arg);
}
#endif
