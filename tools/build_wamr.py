#!/usr/bin/env python3
"""Cross-compile the WAMR interpreter and SPICEOS platform."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys


def main():
    cc, ar, root = sys.argv[1:]
    root = Path(root).resolve()
    core = root / "core"
    platform = core / "shared/platform/include"
    common = core / "iwasm/common"
    interp = core / "iwasm/interpreter"
    utils = core / "shared/utils"
    allocator = core / "shared/mem-alloc"
    version = subprocess.check_output([cc, "-print-resource-dir"], text=True).strip()
    runtime = Path("build/runtime/newlib-purecap")
    output = Path("build/wamr")
    flags = [
        "-target", "riscv64-unknown-freebsd-purecap", "-march=rv64gxcheri",
        "-mabi=l64pc128", "-mno-relax", "-ffreestanding", "-fno-pic",
        "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-O2",
        "-nostdinc", "-isystem", f"{runtime}/sysroot/usr/include",
        "-isystem", f"{version}/include", "-idirafter", ".",
        "-DBUILD_TARGET_RISCV64_LP64D", "-DWASM_ENABLE_INTERP=1",
        "-DWASM_ENABLE_FAST_INTERP=1", "-DWASM_ENABLE_LABELS_AS_VALUES=0",
        "-DWASM_DISABLE_HW_BOUND_CHECK=1", "-DWASM_DISABLE_WAKEUP_BLOCKING_OP=1",
        "-DWASM_ENABLE_INSTRUCTION_METERING=1", "-DWASM_ENABLE_BULK_MEMORY=1",
        "-DWASM_ENABLE_REF_TYPES=1", "-DBH_MALLOC=wasm_runtime_malloc",
        "-DBH_FREE=wasm_runtime_free", "-DNDEBUG",
    ]
    for include in (Path("apps/wasm"), Path("workbench/include"),
                    Path("third_party/lvgl"), platform, utils, allocator,
                    common, interp, core / "iwasm/include"):
        flags += ["-I", str(include)]
    flags += ["-DLV_CONF_INCLUDE_SIMPLE"]
    api = core / "iwasm/include/wasm_c_api.h"
    text = api.read_text()
    old = "sizeof(intptr_t) == sizeof(uint64_t),"
    if old in text:
        api.write_text(text.replace(old, "sizeof(intptr_t) >= sizeof(uint64_t),", 1))
    for header, old, new in (
        (interp / "wasm.h", "typedef uintptr_t table_elem_type_t;",
         "typedef uint32 table_elem_type_t;"),
        (common / "wasm_exec_env.h", "uint8 bottom[1];",
         "_Alignas(void *) uint8 bottom[1];"),
        (interp / "wasm_interp.h", "return align_uint(frame_size, 4);",
         "return align_uint(frame_size, _Alignof(WASMInterpFrame));"),
    ):
        text = header.read_text()
        if old in text:
            header.write_text(text.replace(old, new, 1))
    sources = [
        *sorted(common.glob("*.c")),
        interp / "wasm_interp_fast.c", interp / "wasm_loader.c",
        interp / "wasm_runtime.c",
        *sorted(utils.glob("bh_*.c")),
        Path("apps/wasm/platform_cheri_spiceos.c"),
    ]
    # The upstream generic native bridge packs capabilities into 64-bit slots.
    # Reject that calling convention. The SPICEOS host registers raw, scalar imports.
    upstream = common / "wasm_runtime_common.c"
    code = upstream.read_text()
    start = code.rindex("bool\nwasm_runtime_invoke_native(")
    body = code.index("\n{", start)
    end = code.index("\n}", body)
    modified = output / upstream.name
    code = code[:body] + """
{
    (void)func_ptr; (void)func_type; (void)signature; (void)attachment;
    (void)argv; (void)argc; (void)argv_ret;
    wasm_runtime_set_exception(wasm_runtime_get_module_inst(exec_env),
                               "unsupported native calling convention");
    return false;""" + code[end:]
    code = code.replace('LOG_WARNING("Cannot override max memory with value greater',
                        'LOG_DEBUG("Cannot override max memory with value greater')
    modified.write_text(code)
    sources[sources.index(upstream)] = modified
    upstream = common / "wasm_exec_env.c"
    modified = output / upstream.name
    modified.write_text(upstream.read_text().replace(
        "exec_env->instructions_to_execute = -1;",
        "exec_env->instructions_to_execute = 3000000;", 1))
    sources[sources.index(upstream)] = modified

    upstream = utils / "bh_common.c"
    code = upstream.read_text().replace(
        "    uintptr_t v = (uintptr_t)src;\n"
        "    uintptr_t m = b - 1;\n"
        "    return (char *)((v + m) & ~m);",
        "    return src + (-__builtin_cheri_address_get(src) & (b - 1));",
    )
    modified = output / upstream.name
    modified.write_text(code)
    sources[sources.index(upstream)] = modified

    upstream = interp / "wasm_runtime.c"
    code = upstream.read_text()
    code = code.replace("sizeof(uintptr_t) * (uint64)max_size_fixed",
                        "sizeof(table_elem_type_t) * (uint64)max_size_fixed")
    code = code.replace("(table_elem_type_t)ref;", "(table_elem_type_t)(uintptr_t)ref;")
    code = code.replace("(uint8 *)table + (uint32)total_size",
                        "(uint8 *)table + align_uint((uint32)total_size, _Alignof(WASMTableInstance))")
    code = code.replace("+ module->global_data_size;", "+ align_uint(module->global_data_size, _Alignof(WASMTableInstance));", 1)
    code = code.replace("+ module->global_data_size);",
                        "+ align_uint(module->global_data_size, _Alignof(WASMTableInstance)));", 1)
    code = code.replace("    }\n    for (i = 0; i < module->table_count; i++) {\n        WASMTable *table",
                        "        table_size = (table_size + 7ULL) & ~7ULL;\n"
                        "    }\n    for (i = 0; i < module->table_count; i++) {\n        WASMTable *table", 1)
    code = code.replace("    }\n    total_size += table_size;",
                        "        table_size = (table_size + 7ULL) & ~7ULL;\n    }\n    total_size += table_size;", 1)
    code = code.replace("    /* The offset of WASMModuleInstanceExtra, make it 8-byte aligned */\n"
                        "    total_size = (total_size + 7LL) & ~7LL;",
                        "    uint64 mask = _Alignof(WASMModuleInstanceExtra) - 1;\n"
                        "    total_size = (total_size + mask) & ~mask;")
    start = code.index("\ncall_indirect(WASMExecEnv *exec_env")
    end = code.index("\ngot_exception:",start)
    indirect = code[start:end].replace(
        "    table_inst = module_inst->tables[tbl_idx];",
        "    table_inst = tbl_idx < module_inst->table_count ? module_inst->tables[tbl_idx] : NULL;",
    ).replace(
        "    if (check_type_idx) {",
        "    /* The host timer only accepts a () -> () callback. */\n"
        "    if (!check_type_idx && (func_inst->param_cell_num || func_inst->ret_cell_num)) {\n"
        "        wasm_set_exception(module_inst, \"invalid host callback signature\");\n"
        "        goto got_exception;\n"
        "    }\n"
        "    if (check_type_idx) {",
    )
    code = code[:start] + indirect + code[end:]
    modified = output / upstream.name
    modified.write_text(code)
    sources[sources.index(upstream)] = modified

    upstream = interp / "wasm_loader.c"
    code = upstream.read_text()
    start = code.index("\nwasm_loader_emit_ptr(")
    end = code.index("\n}", start)
    emitter = code[start:end].replace("STORE_PTR(ctx->p_code_compiled, value);",
                                      "*CompiledPointerSlot(ctx->p_code_compiled) = value;")
    emitter = emitter.replace("sizeof(void *)", "CAP_SLOT_BYTES")
    code = code[:start] + emitter + code[end:]
    code = code.replace("STORE_PTR(node->code_compiled, ctx->p_code_compiled);",
                        "*CompiledPointerSlot(node->code_compiled) = ctx->p_code_compiled;")
    modified = output / upstream.name
    modified.write_text('#include "compiled_pointer.h"\n' + code)
    sources[sources.index(upstream)] = modified

    upstream = interp / "wasm_interp_fast.c"
    code = upstream.read_text()
    # Use aligned capabilities for branch destinations in the compiled stream.
    code = code.replace("LOAD_PTR(", "LOAD_COMPILED_PTR(")
    start = code.index("#if UINTPTR_MAX == UINT32_MAX\n#define LOAD_COMPILED_PTR")
    end = code.index("\n#endif /* end of WASM_CPU_SUPPORTS_UNALIGNED_ADDR_ACCESS */", start)
    code = code[:start] + "#define LOAD_COMPILED_PTR(addr) (*CompiledPointerSlot(addr))" + code[end:]
    code = code.replace("sizeof(uint8 *)", "CAP_SLOT_BYTES")
    # Upstream's switch dispatch has no metering hook in this release.
    code = code.replace("while (frame_ip < frame_ip_end) {\n        opcode = *frame_ip++;",
                        "while (frame_ip < frame_ip_end) {\n        CHECK_INSTRUCTION_LIMIT();\n"
                        "        opcode = *frame_ip++;", 1)
    modified = output / upstream.name
    modified.write_text('#include "compiled_pointer.h"\n' + code)
    sources[sources.index(upstream)] = modified

    def compile_source(source):
        obj = output / (source.stem + ".o")
        subprocess.run([cc, *flags, "-c", str(source), "-o", str(obj)], check=True)
        return str(obj)

    with ThreadPoolExecutor(max_workers=8) as pool:
        objects = list(pool.map(compile_source, sources))
    archive = output / "libiwasm.next.a"
    archive.unlink(missing_ok=True)
    subprocess.run([ar, "rcs", str(archive), *objects], check=True)
    archive.replace(output / "libiwasm.a")


if __name__ == "__main__":
    main()
