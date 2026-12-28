/* QEMU TCG plugin for the SpiceOS RV64 purecap guest. Single-thread
 * TCG only. Totals cover the whole guest, including boot and idle harts.
 * Register one weighted inline addition per nonempty class per block. */
#include <qemu-plugin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
enum { Total, FP, Lock, Free, OtherSize, Categories };
static uint64_t counts[Categories];
static uint64_t lockStart, lockSize, freeStart, freeSize;
static char *output;

static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    (void)id;
    uint64_t n[Categories] = {0};
    n[Total] = qemu_plugin_tb_n_insns(tb);
    for (size_t i = 0; i < n[Total]; ++i) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        uint64_t pc = qemu_plugin_insn_vaddr(insn);
        n[Lock] += pc - lockStart < lockSize;
        n[Free] += pc - freeStart < freeSize;
        if (qemu_plugin_insn_size(insn) != 4) {
            ++n[OtherSize];
            continue;
        }
        const unsigned char *data = qemu_plugin_insn_data(insn);
        /* OP-FP and fused operations. Exclude loads/stores and software helpers. */
        switch (data[0] & 127) {
        case 0x53: case 0x43: case 0x47: case 0x4b: case 0x4f:
            ++n[FP];
        }
    }
    for (unsigned i = 0; i < Categories; ++i)
        if (n[i])
            qemu_plugin_register_vcpu_tb_exec_inline(tb, QEMU_PLUGIN_INLINE_ADD_U64, &counts[i], n[i]);
}

static void finish(qemu_plugin_id_t id, void *data)
{
    (void)id;
    (void)data;
    FILE *f = fopen(output, "w");
    if (f) {
        fprintf(f, "guest=%" PRIu64 " fp=%" PRIu64 " lock=%" PRIu64 " free=%" PRIu64 " non32=%" PRIu64 "\n",
                counts[Total], counts[FP], counts[Lock], counts[Free], counts[OtherSize]);
        fclose(f);
    }
    free(output);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                                          int argc, char **argv)
{
    if (strcmp(info->target_name, "riscv64xcheri") && strcmp(info->target_name, "riscv64"))
        return -1;
    if (argc != 3 || sscanf(argv[1], "lock=%" SCNx64 ":%" SCNx64, &lockStart, &lockSize) != 2
        || sscanf(argv[2], "free=%" SCNx64 ":%" SCNx64, &freeStart, &freeSize) != 2
        || strncmp(argv[0], "out=", 4) || !argv[0][4] || !lockSize || !freeSize)
        return -1;
    output = strdup(argv[0] + 4);
    if (!output)
        return -1;
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
    qemu_plugin_register_atexit_cb(id, finish, NULL);
    return 0;
}
