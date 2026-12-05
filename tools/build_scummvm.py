#!/usr/bin/env python3
"""Build a native ScummVM Lure-engine command-line probe for SPICEOS."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/scummvm"
ARCHIVE_HASH = "934762207a78193cd7dada4947f1cebe06575db452b3cd0f247b229a7d8b4c1f"
CONFIGURE = (
    "--backend=null", "--disable-all-engines", "--enable-engine=lure",
    "--disable-detection-full", "--disable-translation", "--disable-mt32emu",
    "--disable-lua", "--disable-nasm", "--disable-cloud", "--disable-enet",
    "--disable-libcurl", "--disable-zlib", "--disable-png", "--disable-freetype2",
    "--disable-alsa", "--disable-seq-midi", "--disable-sndio", "--disable-timidity",
    "--disable-gtk", "--disable-fribidi", "--disable-ext-sse2",
    "--disable-ext-avx2", "--disable-ext-neon", "--disable-tinygl", "--no-builtin-resources",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--sdk", type=Path, default=Path("/home/daleto/cheri/output/sdk"))
    parser.add_argument("-j", "--jobs", type=int, default=8)
    parser.add_argument("--game", action="store_true", help="Build the Lure Workbench application")
    args = parser.parse_args()
    with args.archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != ARCHIVE_HASH:
            parser.error("Expected the pinned ScummVM v2.9.1 GitHub source archive")

    source = OUT / "source"
    build = OUT / "purecap"
    OUT.mkdir(parents=True, exist_ok=True)
    if not source.exists():
        with tempfile.TemporaryDirectory(dir=OUT) as staging:
            with tarfile.open(args.archive) as archive:
                archive.extractall(staging, filter="data")
            (Path(staging) / "scummvm-2.9.1").rename(source)
    build.mkdir(parents=True, exist_ok=True)

    backend = source / "backends/platform/null/null.cpp"
    code = backend.read_text()
    original = "int main(int argc, char *argv[])"
    replacement = 'extern "C" int scummvm_port_main(int argc, char *argv[])'
    if original in code:
        backend.write_text(code.replace(original, replacement))
    elif replacement not in code:
        parser.error("ScummVM null backend entry point changed")
    code = backend.read_text()
    if "SASOS_LURE_GAME" in code:
        code = code.replace("SASOS_LURE_GAME", "SPICEOS_LURE_GAME")
        backend.write_text(code)
    if "SPICEOS_LURE_GAME" not in code:
        code = code.replace('#include "gui/debugger.h"',
                            '#include "gui/debugger.h"\n#ifdef SPICEOS_LURE_GAME\n'
                            '#include "game_backend.h"\n#endif')
        code = code.replace('_graphicsManager = new NullGraphicsManager();',
                            '#ifdef SPICEOS_LURE_GAME\n\t_graphicsManager = new LureGraphics();\n'
                            '#else\n\t_graphicsManager = new NullGraphicsManager();\n#endif')
        code = code.replace('bool OSystem_NULL::pollEvent(Common::Event &event) {',
                            'bool OSystem_NULL::pollEvent(Common::Event &event) {\n'
                            '#ifdef SPICEOS_LURE_GAME\n'
                            '\tif (static_cast<LureGraphics *>(_graphicsManager)->poll(event)) return true;\n'
                            '#endif')
        backend.write_text(code)
    code = backend.read_text()
    if "game_audio.h" not in code:
        code = code.replace('#include "game_backend.h"', '#include "game_backend.h"\n#include "game_audio.h"')
        code = code.replace('_mixerManager = new NullMixerManager();',
                            '#ifdef SPICEOS_LURE_GAME\n\t_mixerManager = new LureMixer();\n'
                            '#else\n\t_mixerManager = new NullMixerManager();\n#endif')
        code = code.replace('((NullMixerManager *)_mixerManager)->update(1);',
                            '#ifndef SPICEOS_LURE_GAME\n\t((NullMixerManager *)_mixerManager)->update(1);\n#endif')
        code = code.replace('if (static_cast<LureGraphics *>(_graphicsManager)->poll(event)) return true;',
                            'static_cast<LureMixer *>(_mixerManager)->pump();\n'
                            '\tif (static_cast<LureGraphics *>(_graphicsManager)->poll(event)) return true;')
        code = code.replace('void OSystem_NULL::delayMillis(uint msecs) {',
                            'void OSystem_NULL::delayMillis(uint msecs) {\n'
                            '#ifdef SPICEOS_LURE_GAME\n'
                            '\tif (_mixerManager) static_cast<LureMixer *>(_mixerManager)->pump();\n#endif')
        backend.write_text(code)
    module = source / "backends/platform/null/module.mk"
    code = module.read_text()
    if "SASOS_NULL_OBJECT" in code:
        code = code.replace("SASOS_NULL_OBJECT", "SPICEOS_NULL_OBJECT")
        module.write_text(code)
    if "SPICEOS_NULL_OBJECT" not in code:
        module.write_text(code.replace("OBJS := $(MODULE_OBJS) $(OBJS)",
                                       "SPICEOS_NULL_OBJECT ?= $(MODULE_OBJS)\n"
                                       "OBJS := $(SPICEOS_NULL_OBJECT) $(OBJS)"))
    game = source / "engines/lure/game.cpp"
    code = game.read_text()
    if "LureGame: room ready" not in code:
        anchor = "\t\troom.update();\n\t\tmouse.setCursorNum(CURSOR_ARROW);"
        if anchor not in code:
            parser.error("Lure game loop changed")
        game.write_text(code.replace(anchor, '\t\troom.update();\n'
                                       '\t\tdebug("LureGame: room ready");\n'
                                       '\t\tmouse.setCursorNum(CURSOR_ARROW);', 1))
    pool = source / "common/memorypool.h"
    code = pool.read_text()
    storage = "byte\t_storage[NUM_INTERNAL_CHUNKS * REAL_CHUNK_SIZE];"
    aligned = "alignas(void *) " + storage
    if aligned not in code:
        if storage not in code:
            parser.error("ScummVM fixed-size pool layout changed")
        # Free chunks contain capabilities, and CHERI requires aligned stores.
        pool.write_text(code.replace(storage, aligned, 1))
    stream = source / "backends/fs/stdiostream.cpp"
    code = stream.read_text()
    hook = 'extern "C" int scummvm_commit_file(const char *, const char *);'
    if hook not in code:
        start = code.index("bool StdioStream::moveFile(")
        end = code.index("\nbool StdioStream::err()", start)
        signature = code[start:code.index("{", start)]
        code = code[:start] + hook + "\n\n" + signature + """{
	return scummvm_commit_file(src.c_str(), dst.c_str()) == 0;
}
""" + code[end:]
        code = code.replace("StdioStream::~StdioStream() {\n\tfclose((FILE *)_handle);",
                            "StdioStream::~StdioStream() {\n\tint closed = fclose((FILE *)_handle);", 1)
        stream.write_text(code.replace("if (!moveFile(tmpPath, *_path))",
                                       "if (closed || !moveFile(tmpPath, *_path))", 1))
    stamp = build / "spiceos-config.json"
    if not stamp.exists() or json.loads(stamp.read_text()) != list(CONFIGURE):
        subprocess.run([source / "configure", *CONFIGURE], cwd=build, check=True)
        header = build / "config.h"
        code = header.read_text().replace("#undef SCUMM_NEED_ALIGNMENT", "#define SCUMM_NEED_ALIGNMENT")
        code = re.sub(r"^#define (HAVE_AMD64|USE_LINUXCD|USE_CURL)$", r"#undef \1", code, flags=re.M)
        header.write_text(code)
        config = build / "config.mk"
        code = re.sub(r"^USE_(?:LINUXCD|CURL) =.*\n", "", config.read_text(), flags=re.M)
        config.write_text(code.replace(" -DHAS_POSIX_SPAWN", ""))
        stamp.write_text(json.dumps(CONFIGURE))

    runtime = ROOT / "build/runtime/newlib-purecap"
    libc = runtime / "exec-allocator/libc-exec.a"
    libm = runtime / "build/libm.a"
    libcxx = runtime / "cxx/libcxx-exec.a"
    sdk = args.sdk.resolve() / "bin"
    cc, cxx = (sdk / compiler for compiler in ("clang", "clang++"))
    flags = json.loads((runtime / "cxx/flags.json").read_text())
    target = flags[:3] + ["-mno-relax"]
    include = runtime / "sysroot/usr/include"
    resource = subprocess.check_output([cc, "-print-resource-dir"], text=True).strip()
    port = ROOT / "apps/scummvm"
    cflags = [*target, "-D_DEFAULT_SOURCE", "-ffreestanding", "-fno-builtin", "-fPIC",
              "-ffunction-sections", "-fdata-sections", "-O2", "-nostdinc",
              "-I", str(port / "include"), "-isystem", str(include), "-isystem",
              f"{resource}/include", "-idirafter", str(ROOT)]
    objects = []
    entry = port / ("game_ui.c" if args.game else "entry.c")
    sources = [entry, port / "dos_posix.c", ROOT / "apps/common/program_header.S"]
    if args.game:
        sources.extend((port / "entry.c",port / "game_audio.c"))
    for path in sources:
        obj = build / f"spiceos-{path.stem}.o"
        extra = ["-I", str(ROOT / "workbench/include"), "-I", str(ROOT / "third_party/lvgl"),
                 "-DLV_CONF_INCLUDE_SIMPLE"] if path == entry and args.game else []
        if args.game and path.name == "entry.c":
            extra += ["-Dapp_main=scummvm_probe_entry"]
        subprocess.run([cc, *cflags, *extra, "-c", path, "-o", obj], check=True)
        objects.append(str(obj))
    cxxflags = [item for item in flags if item not in ("-MD", "-std=c++23")]
    cxxflags += ["-std=c++17", "-D_DEFAULT_SOURCE", "-mno-relax",
                 "-fno-operator-names", "-Wno-undefined-var-template",
                 "-I", str(port / "include"), "-idirafter", str(ROOT)]
    linker = [*target, "-fPIC", "-static", "-nostdlib", "-fuse-ld=lld",
              f"-Wl,-T,{ROOT / 'apps/common/program.ld'},--gc-sections,--build-id=none"]
    libs = ["-Wl,--start-group", str(libcxx), str(libc), str(libm), "-Wl,--end-group"]
    fragment = build / "spiceos-link.mk"
    name = "LureGame" if args.game else "scummvm"
    fragment.write_text(name + ": " + " ".join(objects) + "\n")
    overrides = []
    if args.game:
        null_object = build / "spiceos-game-backend.o"
        subprocess.run([cxx, *cxxflags, "-DHAVE_CONFIG_H", "-DUSE_NULL_DRIVER", "-DPOSIX",
                        "-DSPICEOS_LURE_GAME", "-I", build, "-I", source, "-I", port,
                        "-c", backend, "-o", null_object], check=True)
        overrides = [f"EXECUTABLE={name}", f"SPICEOS_NULL_OBJECT={null_object}"]
    subprocess.run(["make", "-f", "Makefile", "-f", fragment, f"-j{args.jobs}",
                    "--jobserver-style=pipe", "VER_REV=", "CUR_BRANCH=",
                    f"CC={cc}", f"CXX={cxx}", f"LD={cxx}",
                    f"AR={sdk / 'llvm-ar'} cr", f"RANLIB={sdk / 'llvm-ranlib'}",
                    f"CFLAGS={shlex.join(cflags)}", f"CXXFLAGS={shlex.join(cxxflags)}",
                    f"LDFLAGS={shlex.join(linker)}",
                    f"LIBS={shlex.join(libs)}", *overrides, name],
                   cwd=build, check=True,
                   env={**os.environ, "GIT_CEILING_DIRECTORIES": str(OUT)})
    subprocess.run([sdk / "llvm-objcopy", "-O", "binary", build / name,
                    OUT / ("LureGame" if args.game else "ScummVM")], check=True)


if __name__ == "__main__":
    main()
