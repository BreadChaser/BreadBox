/* Typed sub-table for menu-only CodeBreaker cheat-code validator. */
typedef struct {
 bool (*valid)(const char *code);
} bb_codebreaker_api;
