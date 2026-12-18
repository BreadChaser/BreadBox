extern bool mod_codebreaker_valid(const char *code);

static const bb_codebreaker_api codebreaker_api = {
 .valid = mod_codebreaker_valid,
};
