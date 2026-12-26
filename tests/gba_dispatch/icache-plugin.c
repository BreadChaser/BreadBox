/* QEMU fetches coherent ARM code. Reject each JIT instruction before execution
 * unless it is the word an emulated, separately published I-cache can see. */
#include "icache-shadow.h"

#include <fcntl.h>
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#if __has_include(<qemu-plugin.h>) && __has_include(<glib.h>)
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
#else
/* QEMU 7.2 in the ARM qualification toolchain exports the v1 API. */
typedef uint64_t qemu_plugin_id_t;
typedef void qemu_info_t;
struct qemu_plugin_tb;
struct qemu_plugin_insn;
enum { QEMU_PLUGIN_CB_NO_REGS = 0 };
int qemu_plugin_version = 1;
extern size_t qemu_plugin_tb_n_insns(const struct qemu_plugin_tb *);
extern uint64_t qemu_plugin_tb_vaddr(const struct qemu_plugin_tb *);
extern struct qemu_plugin_insn *qemu_plugin_tb_get_insn(const struct qemu_plugin_tb *, size_t);
extern uint64_t qemu_plugin_insn_vaddr(const struct qemu_plugin_insn *);
extern size_t qemu_plugin_insn_size(const struct qemu_plugin_insn *);
extern const void *qemu_plugin_insn_data(const struct qemu_plugin_insn *);
extern void qemu_plugin_register_vcpu_insn_exec_cb(struct qemu_plugin_insn *,
    void (*)(unsigned, void *), int, void *);
extern void qemu_plugin_register_vcpu_tb_trans_cb(qemu_plugin_id_t,
    void (*)(qemu_plugin_id_t, struct qemu_plugin_tb *));
extern void qemu_plugin_register_atexit_cb(qemu_plugin_id_t,
    void (*)(qemu_plugin_id_t, void *), void *);
#endif

static_assert(sizeof(uintptr_t) == sizeof(uint64_t), "64-bit QEMU host required");
static const struct icache_shadow *shadow;
static uint64_t rom_fetches, ram_fetches;

static const unsigned char *published_word(uint32_t address)
{
    uint32_t offset = address - shadow->rom_address;
    if (offset < shadow->rom_size)
        return shadow->rom + offset;
    offset = address - shadow->ram_address;
    if (offset < shadow->ram_size)
        return shadow->ram + offset;
    return NULL;
}

static void fetch(unsigned cpu, void *data)
{
    (void)cpu;
    uint64_t fetched = (uintptr_t)data;
    uint32_t address = fetched >> 32;
    uint32_t executed = fetched;
    uint32_t published;
    const unsigned char *word = published_word(address);
    if (!word)
        abort();
    memcpy(&published, word, sizeof(published));
    if (published != executed) {
        fprintf(stderr, "stale JIT instruction at %08" PRIx32 ": published %08" PRIx32
                        ", fetched %08" PRIx32 "\n", address, published, executed);
        abort();
    }
    if (address - shadow->rom_address < shadow->rom_size)
        ++rom_fetches;
    else
        ++ram_fetches;
}

#if defined(QEMU_PLUGIN_VERSION) && QEMU_PLUGIN_VERSION >= 7
static void translate(struct qemu_plugin_tb *tb, void *data)
{
    (void)data;
#else
static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    (void)id;
#endif
    if (!published_word(qemu_plugin_tb_vaddr(tb)))
        return;
    for (size_t i = 0; i < qemu_plugin_tb_n_insns(tb); ++i) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        uint64_t address = qemu_plugin_insn_vaddr(insn);
        if (qemu_plugin_insn_size(insn) != 4 || !published_word(address))
            abort();
        uint32_t word;
#if defined(QEMU_PLUGIN_VERSION) && QEMU_PLUGIN_VERSION >= 3
        if (qemu_plugin_insn_data(insn, &word, sizeof(word)) != sizeof(word))
            abort();
#else
        memcpy(&word, qemu_plugin_insn_data(insn), sizeof(word));
#endif
        qemu_plugin_register_vcpu_insn_exec_cb(insn, fetch, QEMU_PLUGIN_CB_NO_REGS,
                                              (void *)(uintptr_t)((address << 32) | word));
    }
}

#if defined(QEMU_PLUGIN_VERSION) && QEMU_PLUGIN_VERSION >= 7
static void finish(void *data)
{
#else
static void finish(qemu_plugin_id_t id, void *data)
{
    (void)id;
#endif
    (void)data;
    fprintf(stderr, "I-cache shadow checked %" PRIu64 " ROM and %" PRIu64 " RAM instructions\n",
            rom_fetches, ram_fetches);
}

int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
    (void)info;
    if (argc != 1 || strncmp(argv[0], "shadow=", 7))
        return -1;
    int file = open(argv[0] + 7, O_RDONLY);
    if (file < 0)
        return -1;
    shadow = mmap(NULL, sizeof(*shadow), PROT_READ, MAP_SHARED, file, 0);
    close(file);
    if (shadow == MAP_FAILED)
        return -1;
#if defined(QEMU_PLUGIN_VERSION) && QEMU_PLUGIN_VERSION >= 7
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate, NULL);
#else
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
#endif
    qemu_plugin_register_atexit_cb(id, finish, NULL);
    return 0;
}
