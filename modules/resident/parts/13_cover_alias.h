typedef enum { BB_COVER_ALIAS_GB, BB_COVER_ALIAS_GBC, BB_COVER_ALIAS_GBA } bb_cover_alias_system;
typedef struct {
 const char *(*lookup)(bb_cover_alias_system, const char *);
} bb_cover_alias_api;
