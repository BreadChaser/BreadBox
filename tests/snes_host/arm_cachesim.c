/* QEMU TCG v1 plugin: Old 3DS ARM11 L1 cache model (16 KiB 4-way, 32 B lines, RR). GPL-2.0-or-later. */
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QEMU_PLUGIN_EXPORT __attribute__((visibility("default")))
typedef uint64_t qemu_plugin_id_t;
struct qemu_plugin_tb;
struct qemu_plugin_insn;
typedef uint32_t qemu_plugin_meminfo_t;

enum qemu_plugin_cb_flags { QEMU_PLUGIN_CB_NO_REGS = 0 };
enum qemu_plugin_mem_rw { QEMU_PLUGIN_MEM_R = 1, QEMU_PLUGIN_MEM_W = 2, QEMU_PLUGIN_MEM_RW = 3 };

typedef void (*qemu_plugin_vcpu_tb_trans_cb_t)(qemu_plugin_id_t, struct qemu_plugin_tb *);
typedef void (*qemu_plugin_vcpu_udata_cb_t)(unsigned int, void *);
typedef void (*qemu_plugin_vcpu_mem_cb_t)(unsigned int, qemu_plugin_meminfo_t, uint64_t, void *);
typedef void (*qemu_plugin_udata_cb_t)(qemu_plugin_id_t, void *);

extern void qemu_plugin_register_vcpu_tb_trans_cb(qemu_plugin_id_t, qemu_plugin_vcpu_tb_trans_cb_t);
extern void qemu_plugin_register_atexit_cb(qemu_plugin_id_t, qemu_plugin_udata_cb_t, void *);
extern size_t qemu_plugin_tb_n_insns(const struct qemu_plugin_tb *);
extern struct qemu_plugin_insn *qemu_plugin_tb_get_insn(const struct qemu_plugin_tb *, size_t);
extern uint64_t qemu_plugin_insn_vaddr(const struct qemu_plugin_insn *);
extern void qemu_plugin_register_vcpu_tb_exec_cb(struct qemu_plugin_tb *, qemu_plugin_vcpu_udata_cb_t, enum qemu_plugin_cb_flags, void *);
extern void qemu_plugin_register_vcpu_mem_cb(struct qemu_plugin_insn *, qemu_plugin_vcpu_mem_cb_t, enum qemu_plugin_cb_flags, enum qemu_plugin_mem_rw, void *);
extern bool qemu_plugin_mem_is_store(qemu_plugin_meminfo_t);

QEMU_PLUGIN_EXPORT int qemu_plugin_version = 1;

#define WAYS 4
#define LINE 32
#define SETS (16384 / LINE / WAYS) /* 128 sets = 16 KiB */
#define HT_CAP 131072              /* power of 2 */

typedef struct {
    uint32_t tag[SETS][WAYS];
    uint8_t valid[SETS][WAYS];
    uint8_t next[SETS];
} cache_t;

typedef struct {
    uint64_t pc;
    uint64_t n;
    uint64_t execs;
    uint64_t imiss;
    uint64_t rmiss;
    uint64_t wmiss;
    uint32_t nlines;
    uint32_t lines[64];
} tb_t;

static cache_t icache, dcache;
static tb_t *ht[HT_CAP];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static inline int access_cache(cache_t *c, uint32_t addr, int allocate)
{
    uint32_t line = addr >> 5;
    uint32_t set = line & (SETS - 1);
    uint32_t tag = line >> 7;
    for (int w = 0; w < WAYS; ++w) {
        if (c->valid[set][w] && c->tag[set][w] == tag)
            return 0;
    }
    if (allocate) {
        int w = c->next[set];
        c->tag[set][w] = tag;
        c->valid[set][w] = 1;
        c->next[set] = (uint8_t)((w + 1) & (WAYS - 1));
    }
    return 1;
}

static tb_t *ht_find_or_add(uint64_t pc)
{
    uint32_t h = (uint32_t)((pc ^ (pc >> 16)) * 2654435761u) & (HT_CAP - 1);
    for (uint32_t i = 0; i < HT_CAP; ++i) {
        uint32_t idx = (h + i) & (HT_CAP - 1);
        if (!ht[idx]) {
            tb_t *t = calloc(1, sizeof(*t));
            t->pc = pc;
            ht[idx] = t;
            return t;
        }
        if (ht[idx]->pc == pc)
            return ht[idx];
    }
    return NULL;
}

static void exec_cb(unsigned int vcpu, void *udata)
{
    (void)vcpu;
    tb_t *t = udata;
    t->execs++;
    for (uint32_t i = 0; i < t->nlines; ++i)
        t->imiss += (uint64_t)access_cache(&icache, t->lines[i], 1);
}

static void mem_cb(unsigned int vcpu, qemu_plugin_meminfo_t info, uint64_t vaddr, void *udata)
{
    (void)vcpu;
    tb_t *t = udata;
    if (qemu_plugin_mem_is_store(info))
        t->wmiss += (uint64_t)access_cache(&dcache, (uint32_t)vaddr, 0);
    else
        t->rmiss += (uint64_t)access_cache(&dcache, (uint32_t)vaddr, 1);
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    (void)id;
    size_t n = qemu_plugin_tb_n_insns(tb);
    if (!n)
        return;
    uint64_t pc = qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, 0));

    pthread_mutex_lock(&lock);
    tb_t *t = ht_find_or_add(pc);
    if (t && t->n == 0) {
        t->n = n;
        for (size_t i = 0; i < n; ++i) {
            uint32_t l = (uint32_t)qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, i)) & ~(uint32_t)(LINE - 1);
            if ((!t->nlines || t->lines[t->nlines - 1] != l) && t->nlines < 64)
                t->lines[t->nlines++] = l;
        }
    }
    pthread_mutex_unlock(&lock);

    if (!t)
        return;
    qemu_plugin_register_vcpu_tb_exec_cb(tb, exec_cb, QEMU_PLUGIN_CB_NO_REGS, t);
    for (size_t i = 0; i < n; ++i)
        qemu_plugin_register_vcpu_mem_cb(qemu_plugin_tb_get_insn(tb, i), mem_cb, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, t);
}

static void at_exit(qemu_plugin_id_t id, void *udata)
{
    (void)id;
    (void)udata;
    const char *out = getenv("CACHESIM_OUT");
    FILE *f = fopen(out ? out : "cachesim.txt", "w");
    if (!f)
        return;
    for (uint32_t i = 0; i < HT_CAP; ++i) {
        tb_t *t = ht[i];
        if (t && t->execs) {
            fprintf(f, "%" PRIx64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
                    t->pc, t->n, t->execs, t->imiss, t->rmiss, t->wmiss);
        }
    }
    fclose(f);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const void *info, int argc, char **argv)
{
    (void)info; (void)argc; (void)argv;
    qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
    qemu_plugin_register_atexit_cb(id, at_exit, NULL);
    return 0;
}
