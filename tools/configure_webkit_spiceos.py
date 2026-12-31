#!/usr/bin/env python3
"""Configure and build JavaScriptCore or WebCore with an isolated SPICEOS toolchain."""
import argparse
import filecmp
import hashlib
import json
import os
from pathlib import Path
import shlex
import sys
import shutil
import subprocess
import tempfile
from probe_newlib_runtime import FLAGS, ROOT, run
from build_webkit_runtime import REVISION, stage_bmalloc
from webkit_offset_table import replay_table
from stage_webkit_cloop import stage_cloop


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def cmake_string(value):
    value=str(value)
    equals='='
    while ']'+equals+']' in value: equals+='='
    return '['+equals+'['+value+']'+equals+']'


def mismatched_source_link(source, destination):
    for subdirectory in (Path(), Path('Source')):
        for link in (destination / subdirectory).glob('*'):
            if link.is_symlink() and link.resolve() != (source / subdirectory / link.name).resolve():
                return link
    return None


def publish_source_tree(staged, destination):
    if not destination.exists():
        destination.parent.mkdir(parents=True, exist_ok=True)
        staged.rename(destination)
        return

    for source in staged.rglob('*'):
        target = destination / source.relative_to(staged)
        if source.is_symlink():
            if not target.is_symlink() or source.readlink() != target.readlink():
                source.replace(target)
        elif source.is_dir():
            target.mkdir(parents=True, exist_ok=True)
        elif target.is_symlink() or not target.is_file() or not filecmp.cmp(source, target, shallow=False):
            # The archive carries commit timestamps. Changed inputs must be
            # newer than objects built from the previous staged source.
            source.touch()
            source.replace(target)


def stage_cmake_source(source, destination, overlay, build_pal=False, configure_webcore=False):
    """Copy CMake configuration, symlink unchanged source without editing upstream."""
    destination.mkdir(exist_ok=True)
    for entry in source.iterdir():
        if entry.name in ('.git', 'Source'):
            continue
        target = destination / entry.name
        if not target.exists():
            target.symlink_to(entry, target_is_directory=entry.is_dir())
    staged_source = destination / 'Source'
    staged_source.mkdir(exist_ok=True)
    source_cmake = staged_source / 'CMakeLists.txt'
    webcore_inputs = []
    if configure_webcore and source_cmake.exists() and not source_cmake.is_symlink():
        raise RuntimeError('WebCore requires an output directory separate from the PAL build')
    if build_pal or configure_webcore:
        webcore = staged_source / 'WebCore'
        if webcore.is_symlink():
            raise RuntimeError('WebCore staging requires an isolated output directory')
        tree = 'Source/WebCore' if configure_webcore else 'Source/WebCore/PAL'
        # Patch an isolated extraction so the active tree never sees pristine
        # headers during restaging. Preserve unchanged files and their timestamps.
        with tempfile.TemporaryDirectory(dir=destination) as temporary:
            staging = Path(temporary)
            webcore = staging / 'Source/WebCore'
            strategy = Path('Tools/TestWebKitAPI/Tests/WebCore/TestPlatformStrategies.cpp')
            paths = [tree, strategy] if configure_webcore else [tree]
            with subprocess.Popen(['git', '-C', source, 'archive', REVISION, *paths], stdout=subprocess.PIPE) as archive:
                subprocess.run(['tar', '-xf', '-', '-C', staging], stdin=archive.stdout, check=True)
                if archive.wait():
                    raise RuntimeError(f'Could not stage pinned {tree}')
            if configure_webcore:
                patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-purecap-color-and-name.patch'
                subprocess.run(['patch', '--batch', '--forward', '-p1', '-i', patch],
                               cwd=staging, check=True)
                # Capability pointers double the plain pointer members, so the
                # upstream allocation-size budgets no longer hold on purecap.
                budget_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-purecap-size-budgets.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', budget_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((budget_patch, webcore/'css/query/GenericMediaQueryTypes.h',
                                       webcore/'style/RuleFeature.h'))
                webcore_inputs.extend((patch, webcore/'dom/QualifiedName.h',
                                             webcore/'platform/graphics/Color.h'))
                platform_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-platform-headers.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', platform_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((platform_patch, webcore/'accessibility/AXCoreObject.h',
                                       webcore/'platform/graphics/MeshGradient.h'))
                dom_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-purecap-dom-and-workers.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', dom_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((dom_patch, webcore/'dom/Document.cpp',
                                       webcore/'workers/service/server/SWServer.h',
                                       webcore/'workers/service/server/SWServer.cpp'))
                setters_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-dom-setters.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', setters_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((setters_patch, webcore/'bindings/js/JSDOMAttribute.h'))
                address_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-ip-address.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', address_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((address_patch, webcore/'platform/network/DNS.h',
                                       webcore/'platform/network/DNS.cpp'))
                dns_queue_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-dns-queue.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', dns_queue_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((dns_queue_patch, webcore/'platform/network/DNSResolveQueue.cpp'))
                idb_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-idb-result-map.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', idb_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((idb_patch, webcore/'Modules/indexeddb/IDBTransaction.h',
                                       webcore/'Modules/indexeddb/IDBTransaction.cpp'))
                idb_server_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-idb-server-map.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', idb_server_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((idb_server_patch, webcore/'Modules/indexeddb/server/IDBServer.h',
                                       webcore/'Modules/indexeddb/server/IDBServer.cpp'))
                byte_order_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-byte-order.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', byte_order_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((byte_order_patch, webcore/'Modules/push-api/PushMessageCrypto.cpp',
                                       webcore/'platform/graphics/WOFFFileFormat.cpp'))
                web_locks_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-weblocks-map.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', web_locks_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((web_locks_patch, webcore/'Modules/web-locks/WebLockRegistry.h',
                                       webcore/'Modules/web-locks/WebLockRegistry.cpp'))
                timer_audio_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-timer-and-audio.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', timer_audio_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((timer_audio_patch, webcore/'platform/Timer.cpp',
                                       webcore/'platform/audio/AudioUtilities.cpp'))
                shared_memory_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-shared-memory.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', shared_memory_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((shared_memory_patch, webcore/'platform/SharedMemory.h',
                                       webcore/'platform/network/BlobRegistryImpl.cpp'))
                hevc_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-hevc-sps.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', hevc_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((hevc_patch, webcore/'platform/graphics/HEVCUtilities.h',
                                       webcore/'platform/graphics/HEVCUtilities.cpp'))
                managed_dom_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-managed-dom-stack.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', managed_dom_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((managed_dom_patch, webcore/'dom/Node.cpp',
                                       webcore/'dom/ScriptExecutionContext.cpp', webcore/'page/Quirks.cpp'))
                dom_maps_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-dom-map-layout.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', dom_maps_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((dom_maps_patch, webcore/'editing/TextManipulationController.h',
                                       webcore/'editing/TextManipulationController.cpp',
                                       webcore/'loader/CrossOriginPreflightResultCache.h',
                                       webcore/'loader/CrossOriginPreflightResultCache.cpp',
                                       webcore/'page/LocalDOMWindow.h', webcore/'page/LocalDOMWindow.cpp'))
                bindings_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-bindings-companions.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', bindings_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((bindings_patch, webcore/'bindings/js/JSDOMGlobalObject.cpp',
                                       webcore/'bindings/js/JSDOMConvertStrings.cpp',
                                       webcore/'bindings/js/StructuredClone.h',
                                       webcore/'inspector/agents/frame/FrameDOMDebuggerAgent.cpp'))
                style_companion_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-style-companion-sizes.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', style_companion_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((style_companion_patch, webcore/'css/calc/CSSCalcTree.cpp',
                                       webcore/'style/calc/StyleCalculationTree.cpp',
                                       webcore/'rendering/RenderTableCell.cpp', webcore/'style/RuleData.cpp'))
                style_maps_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-style-companion-maps.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', style_maps_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((style_maps_patch, webcore/'css/CSSSegmentedFontFace.h',
                                       webcore/'css/CSSSegmentedFontFace.cpp', webcore/'style/StyleTreeResolver.h',
                                       webcore/'style/StyleTreeResolver.cpp'))
                binding_features_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-binding-feature-dependency.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', binding_features_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((binding_features_patch, webcore/'WebCoreMacros.cmake'))
                render_theme_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-default-render-theme.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', render_theme_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((render_theme_patch, webcore/'rendering/RenderTheme.cpp'))
                appearance_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-system-appearance.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', appearance_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((appearance_patch, webcore/'platform/Theme.cpp',
                                       webcore/'platform/graphics/SystemFontDatabase.cpp'))
                mime_types_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-mime-types.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', mime_types_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((mime_types_patch, webcore/'platform/MIMETypeRegistry.cpp'))
                keyboard_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-keyboard-modifiers.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', keyboard_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((keyboard_patch, webcore/'platform/PlatformKeyboardEvent.cpp'))
                scrollbar_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-scrollbar-theme.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', scrollbar_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((scrollbar_patch, webcore/'platform/ScrollbarTheme.cpp'))
                timing_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-timing-function-destructors.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', timing_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((timing_patch, webcore/'platform/animation/TimingFunction.h',
                                       webcore/'platform/animation/TimingFunction.cpp'))
                corner_shape_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-corner-shape-tls.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', corner_shape_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((corner_shape_patch, webcore/'platform/graphics/CornerShapeUtilities.cpp'))
                script_scope_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-script-scope-tls.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', script_scope_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((script_scope_patch, webcore/'dom/ScriptDisallowedScope.h',
                                       webcore/'dom/ContainerNode.cpp'))
                nesting_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-css-nesting.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', nesting_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((nesting_patch, webcore/'css/parser/CSSParser.h'))
                selector_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-selector-walk.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', selector_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((selector_patch, webcore/'css/SelectorChecker.cpp'))
                layout_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-tree-layout.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', layout_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((layout_patch, webcore/'style/StyleTreeResolver.cpp',
                                       webcore/'rendering/updating/RenderTreeUpdater.cpp',
                                       webcore/'rendering/updating/RenderTreeUpdaterGeneratedContent.cpp',
                                       webcore/'rendering/RenderBlock.cpp', webcore/'rendering/RenderObject.cpp'))
                parser_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-parser-resume.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', parser_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((parser_patch, webcore/'html/parser/HTMLDocumentParser.cpp',
                                       webcore/'dom/ScriptableDocumentParser.h'))
                work_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-render-work.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', work_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((work_patch, webcore/'rendering/RenderBlockFlow.cpp'))
                loader_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-subresource-loader.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', loader_patch],
                               cwd=staging, check=True)
                # Tools is symlinked to upstream. Publish the patched probe inside the isolated tree.
                strategy_copy = webcore/'platform/spiceos/test'/strategy.name
                strategy_copy.parent.mkdir(parents=True, exist_ok=True)
                (staging/strategy).rename(strategy_copy)
                handle_patch = ROOT/'apps/browser/webkit/patches/spiceos-webcore-synchronous-handle.patch'
                subprocess.run(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', handle_patch],
                               cwd=staging, check=True)
                webcore_inputs.extend((loader_patch, strategy_copy, handle_patch, webcore/'loader/ResourceLoader.cpp'))
                port_dir = ROOT/'apps/browser/webkit/port'
                platform = webcore/'PlatformJSCOnly.cmake'
                shutil.copyfile(port_dir/'cmake/SpiceOSWebCorePlatform.cmake', platform)
                pal_platform = webcore/'PAL/pal/PlatformJSCOnly.cmake'
                shutil.copyfile(port_dir/'cmake/SpiceOSPALPlatform.cmake', pal_platform)
                webcore_inputs.extend((port_dir/'cmake/SpiceOSPALPlatform.cmake', pal_platform))
                resources = port_dir/'resources'
                resource_directories = (
                    (resources, webcore/'platform/network/spiceos'),
                    (resources/'display', webcore/'platform/spiceos'),
                    (resources/'accessibility', webcore/'accessibility/spiceos'),
                    (resources/'editing', webcore/'editing/spiceos'),
                    (resources/'page', webcore/'page/spiceos'),
                )
                for source_directory, target_directory in resource_directories:
                    target_directory.mkdir(exist_ok=True)
                    for entry in sorted(source_directory.iterdir()):
                        if entry.is_file():
                            target = target_directory/entry.name
                            shutil.copyfile(entry, target)
                            webcore_inputs.extend((entry, target))
                webcore_inputs.extend((port_dir/'cmake/SpiceOSWebCorePlatform.cmake', platform))
                coders = webcore/'platform/WebCorePersistentCoders.cpp'
                original = coders.read_text()
                anchor = '#elif PLATFORM(WIN)\n\nvoid Coder<WebCore::CertificateInfo>::encodeForPersistence'
                if original.count(anchor) != 1:
                    raise RuntimeError('Pinned certificate persistence selection changed')
                coders.write_text(original.replace(anchor, anchor.replace('PLATFORM(WIN)', 'PLATFORM(WIN) || OS(SPICEOS)')))
                webcore_inputs.append(coders)
                webcore_cmake = webcore / 'CMakeLists.txt'
                original = webcore_cmake.read_text()
                anchor = 'else ()\n    list(APPEND WebCore_LIBRARIES OpenGL::GLES)'
                if original.count(anchor) != 1:
                    raise RuntimeError('Pinned WebCore OpenGL link selection changed')
                webcore_cmake.write_text(original.replace(anchor,
                    'elseif (NOT CMAKE_SYSTEM_NAME STREQUAL "SPICEOS" OR ENABLE_WEBGL)\n'
                    '    list(APPEND WebCore_LIBRARIES OpenGL::GLES)'))
                webcore_inputs.append(webcore_cmake)
            publish_source_tree(staging / tree, destination / tree)
            webcore_inputs = [
                destination / path.relative_to(staging) if path.is_relative_to(staging) else path
                for path in webcore_inputs
            ]
    for entry in (source / 'Source').iterdir():
        target = staged_source / entry.name
        if entry.name == 'cmake':
            shutil.copytree(entry, target, dirs_exist_ok=True)
        elif entry.name == 'bmalloc':
            bmalloc_overlay = stage_bmalloc(source, staged_source)
        elif not target.exists():
            target.symlink_to(entry, target_is_directory=entry.is_dir())
    common = staged_source / 'cmake/WebKitCommon.cmake'
    original = common.read_text()
    pinned = subprocess.check_output(['git', '-C', str(source), 'show',
                                      REVISION + ':Source/cmake/WebKitCommon.cmake'])
    if common.read_bytes() != pinned:
        raise RuntimeError('WebKitCommon.cmake differs from pinned upstream')
    anchor = '    if (UNIX)\n        if (APPLE)'
    if original.count(anchor) != 1:
        raise RuntimeError('Pinned WebKit OS detection changed')
    common.write_text(original.replace(anchor,
        '    if (CMAKE_SYSTEM_NAME STREQUAL "SPICEOS")\n'
        '        set(WTF_OS_SPICEOS 1)\n'
        '    elseif (UNIX)\n        if (APPLE)'))
    platform = staged_source / 'cmake/Platform/SPICEOS.cmake'
    platform.parent.mkdir(exist_ok=True)
    platform.write_text('# SPICEOS has no implied Unix services or dynamic loader.\n'
                        'include(Platform/Generic)\nset(CMAKE_DL_LIBS "")\n')
    options = staged_source / 'cmake/OptionsJSCOnly.cmake'
    pinned_options = subprocess.check_output(['git', '-C', str(source), 'show',
                                              REVISION + ':Source/cmake/OptionsJSCOnly.cmake'])
    if options.read_bytes() != pinned_options or not pinned_options.startswith(b'find_package(Threads REQUIRED)\n'):
        raise RuntimeError('OptionsJSCOnly.cmake differs from the expected pinned upstream')
    options_text = options.read_text().replace('find_package(Threads REQUIRED)\n',
        'if (CMAKE_SYSTEM_NAME STREQUAL "SPICEOS")\n'
        '    include(SpiceOSThreads)\n'
        'else ()\n'
        '    find_package(Threads REQUIRED)\n'
        'endif ()\n', 1)
    if configure_webcore:
        anchor = 'set(ENABLE_WEBCORE OFF)'
        if options_text.count(anchor) != 1:
            raise RuntimeError('Pinned JSCOnly WebCore setting changed')
        options_text = options_text.replace(anchor, 'set(ENABLE_WEBCORE ON)')
        options_text += '\ninclude(SpiceOSWebCore)\n'
    options.write_text(options_text)
    macros = staged_source / 'cmake/WebKitMacros.cmake'
    pinned_macros = subprocess.check_output(['git', '-C', str(source), 'show',
                                            REVISION + ':Source/cmake/WebKitMacros.cmake'])
    if macros.read_bytes() != pinned_macros:
        raise RuntimeError('WebKitMacros.cmake differs from pinned upstream')
    # CMake's copy and symlink commands cannot see Clang's source overlay.
    # Retain the upstream header lists and select the patched source for export.
    header_source = '        if (opt_FLATTENED)\n'
    export_macros = macros.read_text()
    start = export_macros.index('function(WEBKIT_COPY_FILES ')
    stop = export_macros.index('endfunction()', export_macros.index('function(WEBKIT_SYMLINK_FILES ', start))
    export_functions = export_macros[start:stop]
    if export_functions.count(header_source) != 2:
        raise RuntimeError('Pinned WebKit header export macros changed')
    export_functions = export_functions.replace(header_source,
        '        file(RELATIVE_PATH spiceos_relative_source "${CMAKE_SOURCE_DIR}" "${src_file}")\n'
        f'        set(spiceos_overlay {cmake_string(overlay)})\n'
        '        if (EXISTS "${spiceos_overlay}/${spiceos_relative_source}")\n'
        '            set(src_file "${spiceos_overlay}/${spiceos_relative_source}")\n'
        '        endif ()\n' + header_source)
    macros.write_text(export_macros[:start] + export_functions + export_macros[stop:])
    adapter_dir = ROOT/'apps/browser/webkit/port/cmake'
    adapter_files = [adapter_dir/name for name in ('SpiceOSThreads.cmake', 'SpiceOSThreadsProbe.cpp', 'SpiceOSICUProbe.cpp')]
    if configure_webcore:
        adapter_files.append(adapter_dir/'SpiceOSWebCore.cmake')
    for adapter in adapter_files:
        shutil.copyfile(adapter, staged_source/'cmake'/adapter.name)
    if build_pal:
        original = (source / 'Source/CMakeLists.txt').read_text()
        anchor = 'if (ENABLE_WEBCORE)\n'
        if original.count(anchor) != 1:
            raise RuntimeError('Pinned WebCore CMake entry changed')
        if source_cmake.is_symlink():
            source_cmake.unlink()
        source_cmake.write_text(original.replace(anchor,
            'set(PAL_LIBRARY_TYPE STATIC)\nadd_subdirectory(WebCore/PAL/pal)\n\n' + anchor))
    elif not source_cmake.is_symlink():
        raise RuntimeError('JSCOnly requires an output directory separate from the PAL build')
    return [common, platform, options, macros, source_cmake, *webcore_inputs, *adapter_files, *bmalloc_overlay]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate',type=Path,default=ROOT/'build/runtime/newlib-purecap')
    parser.add_argument('--webkit',type=Path,default=ROOT/'WebKit')
    parser.add_argument('--output',type=Path,help='Isolated CMake evidence/build directory')
    parser.add_argument('--ruby',type=Path,help='Real host Ruby interpreter, if not on PATH')
    parser.add_argument('--jobs',type=int,default=2)
    parser.add_argument('--build-jsc', action='store_true',
                        help='Build the JavaScriptCore archive and companion objects after WTF')
    parser.add_argument('--build-pal', action='store_true',
                        help='Build WebCore platform abstraction in an isolated tree')
    webcore_mode = parser.add_mutually_exclusive_group()
    webcore_mode.add_argument('--configure-webcore', action='store_true',
                              help='Check dependencies and configure the WebCore target in an isolated tree')
    webcore_mode.add_argument('--build-webcore', action='store_true',
                              help='Configure and build WebCore and its dependencies in an isolated tree')
    args=parser.parse_args()
    configure_webcore = args.configure_webcore or args.build_webcore
    if configure_webcore and (args.build_pal or args.build_jsc):
        parser.error('WebCore configuration or build cannot be combined with --build-pal or --build-jsc')
    generate_llint = args.build_jsc or args.build_webcore
    local_ruby=ROOT/'build/host-tools/bin/ruby'
    if args.ruby is None and local_ruby.is_file():args.ruby=local_ruby
    local_gperf = ROOT/'build/host-tools/bin/gperf'
    if args.jobs<1:parser.error('--jobs must be positive')
    candidate,source=args.candidate.resolve(),args.webkit.resolve()
    for tool in ('cmake','ninja'):
        if not shutil.which(tool):parser.error(f'host {tool} is required')
    cxx_path=candidate/'cxx/report.json';port_path=candidate/'webkit-runtime/report.json'
    if not cxx_path.exists() or not port_path.exists():parser.error('run make webkit-runtime first')
    cxx=json.loads(cxx_path.read_text());port=json.loads(port_path.read_text())
    if not cxx['passed'] or not port['passed']:parser.error('runtime/overlay checks did not pass')
    for path,h in {**port['inputs'],**port['patches']}.items():
        if digest(Path(path))!=h:parser.error(f'overlay input changed: {path}; run make webkit-runtime')
    revision=subprocess.check_output(['git','-C',source,'rev-parse','HEAD'],text=True).strip()
    if revision!=REVISION:parser.error('WebKit revision differs from the recorded baseline')
    default_output = 'webkit-webcore' if configure_webcore else 'webkit-pal' if args.build_pal else 'webkit-cmake'
    out=args.output.resolve() if args.output else candidate/default_output
    staged=out/'source'
    mismatch=mismatched_source_link(source, staged)
    if mismatch:
        parser.error(f'{mismatch} points to {mismatch.resolve()}, outside the selected source layout at {source}. '
                     'Use a separate --output directory (WEBKIT_CMAKE_OUTPUT with Make).')
    out.mkdir(parents=True, exist_ok=True)
    (out/'configure-in-progress').touch()
    overlay=candidate/'webkit-runtime/overlay'
    cmake_overlay=stage_cmake_source(source,staged,overlay,args.build_pal,configure_webcore)
    sdk=Path(cxx['command'][0]).parent
    sysroot=candidate/'sysroot'
    resource=Path(subprocess.check_output([sdk/'clang','-print-resource-dir'],text=True).strip())
    mappings=[]
    overlay_files = sorted(path for path in overlay.rglob('*') if path.is_file())
    for path in overlay_files:
        for base in (source,staged):
            virtual_path = base / path.relative_to(overlay)
            # Ninja must be able to stat the paths that Clang records in depfiles.
            mappings.append({'type':'file','name':str(virtual_path),
                             'external-contents':str(path),
                             'use-external-name':not virtual_path.exists()})
    vfs_contents = json.dumps({'version':0,'case-sensitive':True,'use-external-names':False,
                               'roots':mappings},indent=2)+'\n'
    overlay_digest = hashlib.sha256(
        (vfs_contents + ''.join(digest(path) for path in overlay_files)).encode()).hexdigest()
    vfs=out/f'source-vfs-{overlay_digest[:16]}.json'
    vfs.write_text(vfs_contents)
    cflags=[*FLAGS,'-fPIC','-nostdinc','-I',str(sysroot/'usr/include'),
            '-isystem',str(resource/'include'),'-D__SPICEOS__=1','-ivfsoverlay',str(vfs)]
    # Probe executables stay minimal. WebKit itself needs POSIX/XSI declarations
    # (locale_t, strnlen, ...) that the bare freestanding target hides.
    webkit_feature_flags = ['-D_GNU_SOURCE']
    # Application C++ uses normal main linkage. Freestanding C++ mangles main;
    # with GC enabled that also exposes an installed CHERI LLD PCC-padding bug.
    # Kernel/runtime compiler flags are unchanged; no OS services are inferred.
    cxxflags=[f for f in cxx['command'][1:] if f not in ('-MD','-MMD','-ffreestanding')]
    cxxflags += webkit_feature_flags
    # Select the staged purecap value/JSValue/register/frame experiments for the
    # real CMake build; the runtime harness only defined them for its compile checks.
    cxxflags+=['-DJSC_PURECAP_VALUE_EXPERIMENT=1','-DJSC_PURECAP_JSVALUE_EXPERIMENT=1',
               '-DJSC_PURECAP_REGISTER_EXPERIMENT=1','-DJSC_PURECAP_FRAME_EXPERIMENT=1',
               # These are the same operand and isolated-dispatch profiles that
               # test_webkit_frames.cpp accepts. Without them LLIntCLoop.h
               # intentionally refuses an unverified engine entry.
               '-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
               '-DJSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT=1',
               '-DJSC_PURECAP_CODEBLOCK_ENTRY_EXPERIMENT=1',
               '-DJSC_PURECAP_LAYOUT_EXTRACTOR_EXPERIMENT=1','-DUSE_SYSTEM_MALLOC=1',
               '-idirafter',str(overlay/'Source/WTF/wtf'),
               '-idirafter',str(overlay/'Source/JavaScriptCore/llint'),
               '-idirafter',str(overlay/'Source/JavaScriptCore/interpreter'),
               '-I',str(overlay/'Source/JavaScriptCore/heap'),
               '-I',str(overlay/'Source/JavaScriptCore')]
    cxxflags+=['-D__SPICEOS__=1','-ivfsoverlay',str(vfs),
               '-idirafter',str(overlay/'Source/WTF'),
               '-idirafter',str(overlay/'Source/JavaScriptCore/heap'),
               '-idirafter',str(overlay/'Source/JavaScriptCore/bytecode'),
               '-idirafter',str(overlay/'Source/JavaScriptCore/runtime')]
    # Reserve the generated-header search path before writing the toolchain.
    # The replay header is created only after CMake generates its prerequisites.
    cxxflags += ['-I', str(out/'build/JavaScriptCore/DerivedSources')]
    # Headers that exist both in the staged overlay and in the source checkout
    # must resolve to the patched copy. The VFS mapping alone is not enough:
    # CMake emits -I entries for real source directories that win the search.
    cxxflags += ['-I', str(overlay/'Source/JavaScriptCore/API'),
                 '-I', str(overlay/'Source/WTF/wtf')]
    libc=candidate/'exec-allocator/libc-exec.a';libm=candidate/'build/libm.a';libcxx=candidate/'cxx/libcxx-exec.a'
    settings={
        'CMAKE_SYSTEM_NAME':'SPICEOS','CMAKE_MODULE_PATH':staged/'Source/cmake','CMAKE_SYSTEM_PROCESSOR':'riscv64',
        'CMAKE_C_COMPILER':sdk/'clang','CMAKE_CXX_COMPILER':sdk/'clang++',
        'CMAKE_C_COMPILER_TARGET':'riscv64-unknown-elf','CMAKE_CXX_COMPILER_TARGET':'riscv64-unknown-elf',
        'CMAKE_AR':sdk/'llvm-ar','CMAKE_RANLIB':sdk/'llvm-ranlib','CMAKE_SYSROOT':sysroot,
        'CMAKE_PREFIX_PATH':sysroot/'usr',
        'CMAKE_FIND_ROOT_PATH':sysroot,'CMAKE_FIND_ROOT_PATH_MODE_PROGRAM':'NEVER',
        'CMAKE_FIND_ROOT_PATH_MODE_LIBRARY':'ONLY','CMAKE_FIND_ROOT_PATH_MODE_INCLUDE':'ONLY',
        'CMAKE_FIND_ROOT_PATH_MODE_PACKAGE':'ONLY','CMAKE_FIND_USE_PACKAGE_REGISTRY':'FALSE',
        'CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY':'FALSE',
        'CMAKE_TRY_COMPILE_TARGET_TYPE':'EXECUTABLE',
        # Probe projects consume only this toolchain. The real JSC project also
        # receives the same flags as cache variables, because a --fresh reload of
        # the toolchain can otherwise discard them.
        'CMAKE_C_FLAGS_INIT':shlex.join(cflags),'CMAKE_CXX_FLAGS_INIT':shlex.join(cxxflags),
        # Link-check entry only: this is not an application startup/loader image.
        'CMAKE_EXE_LINKER_FLAGS_INIT':'-nostdlib -fuse-ld=lld -Wl,-e,main -Wl,--gc-sections',
        'CMAKE_C_STANDARD_LIBRARIES_INIT':shlex.join(map(str,(libc,libm))),
        'CMAKE_CXX_STANDARD_LIBRARIES_INIT':shlex.join(map(str,(libcxx,libc,libm))),
    }
    toolchain=out/'spiceos-toolchain.cmake'
    toolchain.write_text('# Generated SPICEOS link-check toolchain; no pthread/ICU availability is preseeded.\n'+
                         ''.join(f'set({key} {cmake_string(value)})\n' for key,value in settings.items()))
    env=os.environ.copy()
    # Ruby reads its backend directly; Clang's VFS overlay does not affect it.
    # asm.rb appends its own directory, so the staged backend takes precedence.
    cloop_backend, cloop_patch = stage_cloop(source, out/'offlineasm-backend')
    env['RUBYLIB'] = str(cloop_backend.parent) + (
        os.pathsep + env['RUBYLIB'] if env.get('RUBYLIB') else '')
    for key in ('CMAKE_PREFIX_PATH','ICU_ROOT','ICU_ROOT_DIR','PKG_CONFIG_PATH'):env.pop(key,None)
    env['PKG_CONFIG_SYSROOT_DIR']=str(sysroot)
    env['PKG_CONFIG_LIBDIR']=str(sysroot/'usr/lib/pkgconfig')+':'+str(sysroot/'usr/share/pkgconfig')
    common=['cmake','--fresh','-G','Ninja',f'-DCMAKE_TOOLCHAIN_FILE={toolchain}','-DCMAKE_BUILD_TYPE=Release']
    projects={
        'bootstrap':'project(SpiceOSLinkCheck LANGUAGES C CXX)\nadd_executable(c c.c)\nadd_executable(cxx cxx.cpp)\n',
        'threads':'project(SpiceOSThreads LANGUAGES C CXX)\nfind_package(Threads REQUIRED)\n',
        'spiceos_threads':'project(SpiceOSExecThreads LANGUAGES CXX)\ninclude(SpiceOSThreads)\n'
                       'add_executable(threads_consumer threads.cpp)\n'
                       'target_link_libraries(threads_consumer PRIVATE Threads::Threads)\n',
        'icu':'project(SpiceOSICU LANGUAGES C CXX)\nfind_package(ICU 70.1 REQUIRED COMPONENTS data i18n uc)\n'
              'add_executable(icu_consumer icu.cpp)\n'
              'target_link_libraries(icu_consumer PRIVATE ICU::i18n ICU::uc ICU::data)\n',
    }
    checks={}
    for name,body in projects.items():
        directory=out/f'probe-{name}';directory.mkdir(exist_ok=True)
        (directory/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.20)\n'+body)
        if name=='bootstrap':
            (directory/'c.c').write_text('#include <stdlib.h>\nint main(void){void*p=malloc(17);free(p);return 0;}\n')
            (directory/'cxx.cpp').write_text('#include <memory>\nint main(){auto p=std::make_unique<int>(17);return *p==17?0:1;}\n')
        elif name=='spiceos_threads':
            shutil.copyfile(staged/'Source/cmake/SpiceOSThreadsProbe.cpp', directory/'threads.cpp')
        elif name=='icu':
            shutil.copyfile(staged/'Source/cmake/SpiceOSICUProbe.cpp', directory/'icu.cpp')
        build=out/f'probe-{name}-build'
        check=run([*common,'-S',directory,'-B',build],out/f'{name}-configure.log',env=env)
        if name in ('bootstrap','spiceos_threads','icu') and check['passed']:
            check['build']=run(['cmake','--build',build,'--parallel',str(args.jobs)],out/f'{name}-build.log',env=env)
        checks[name]=check
    build=out/'build'
    configure=[*common,'-S',staged,'-B',build,'-DPORT=JSCOnly','-DENABLE_STATIC_JSC=ON',
               '-DEVENT_LOOP_TYPE=Generic','-DENABLE_JIT=OFF','-DENABLE_DFG_JIT=OFF','-DENABLE_FTL_JIT=OFF',
               '-DENABLE_WEBASSEMBLY=OFF','-DENABLE_C_LOOP=ON','-DUSE_SYSTEM_MALLOC=ON','-DUSE_MIMALLOC=OFF',
               '-DUSE_LIBBACKTRACE=OFF','-DENABLE_JSC_GLIB_API=OFF','-DENABLE_TOOLS=OFF',
               '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DDEVELOPER_MODE=OFF',
               '-DCMAKE_C_FLAGS='+shlex.join([*cflags, *webkit_feature_flags]),
               '-DCMAKE_CXX_FLAGS='+shlex.join(cxxflags)]
    if args.ruby:configure.append(f'-DRuby_EXECUTABLE={args.ruby.resolve()}')
    if configure_webcore:
        # SpiceOS has no Web Audio destination or FFT backend yet.
        configure.extend(('-DENABLE_XSLT=OFF', '-DENABLE_WEBGL=OFF', '-DENABLE_WEB_AUDIO=OFF',
                          '-DUSE_LCMS=OFF', '-DUSE_WOFF2=OFF', '-DUSE_CXX_STDLIB_ASSERTIONS=OFF',
                          f'-DSPICEOS_PROJECT_ROOT:PATH={ROOT}'))
        if local_gperf.is_file():
            configure.append(f'-DGPERF_EXECUTABLE={local_gperf}')
    # Replay the generated offlineasm offset table with the magic numbers that
    # asm.rb scans for in the linked extractor binary. asm.rb never executes the
    # extractor; the static table in .rodata carries header magic, entry magic,
    # and every offset/size/const value measured with the purecap layouts.
    checks['webkit_configure']=run(configure,out/'webkit-configure.log',env=env)
    commands_path = build/'compile_commands.json'
    commands = json.loads(commands_path.read_text()) if checks['webkit_configure']['passed'] and commands_path.exists() else []
    required_flags = ('-DJSC_PURECAP_VALUE_EXPERIMENT=1', '-DJSC_PURECAP_FRAME_EXPERIMENT=1',
                      '-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
                      '-DJSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT=1',
                      '-DJSC_PURECAP_CODEBLOCK_ENTRY_EXPERIMENT=1', '-D__SPICEOS__=1')
    missing = [flag for flag in required_flags
               if not any(flag in shlex.split(entry['command']) for entry in commands)]
    checks['compile_flags'] = {'passed': bool(commands) and not missing, 'commands': len(commands),
                               'missing': missing,
                               'scope': 'Target compile commands, not interpreter runtime'}
    if generate_llint and checks['webkit_configure']['passed'] and checks['compile_flags']['passed']:
        # These targets do not depend on the final offsets extractor or LLInt
        # assembly. Build them first even if stale headers already exist.
        checks['offset_prerequisites'] = run([
            'cmake', '--build', build, '--target',
            'JavaScriptCore/DerivedSources/LLIntDesiredOffsets.h',
            'JavaScriptCore_CopyHeaders', 'JavaScriptCore_CopyPrivateHeaders',
            'WTF_CopyHeaders', 'bmalloc_CopyHeaders', 'bmalloc_CopyPrivateHeaders',
            '--parallel', str(args.jobs)], out/'offset-prerequisites.log', env=env)
    offsets_header = build/'JavaScriptCore/DerivedSources/LLIntDesiredOffsets.h'
    entries_header = build/'JavaScriptCore/DerivedSources/PurecapOffsetTableEntries.h'
    if generate_llint and checks.get('offset_prerequisites', {}).get('passed', False):
        replay, configuration_index, entry_count = replay_table(offsets_header.read_text())
        entries_header.write_text(replay)
        checks['offset_table'] = {'passed': True, 'configuration_index': configuration_index,
                                 'entry_count': entry_count,
                                 'scope': 'Framing only; not interpreter ABI validation'}
        # Fold the symbolic OFFLINE_ASM_*/sizeof/constValue tokens into literal
        # values now: the replay emitter appended to LLIntOffsetsExtractor.cpp
        # must compile without JSC headers, and asm.rb only greps .rodata bytes.
        (build/'.spiceos-fold-flags.json').write_text(__import__('json').dumps(
            [str(x) for x in cxxflags] + ['-I', str(candidate/'webkit-runtime')]))
        fold = run([sys.executable, ROOT/'tools/fold_replay.py', entries_header, build,
                    candidate/'webkit-runtime'], out/'fold-replay.log', env=env)
        checks['fold_replay']=fold
        if fold['passed']:
            checks['llint_generation'] = run([
                'cmake', '--build', build, '--target',
                'JavaScriptCore/DerivedSources/LLIntAssembly.h',
                '--parallel', str(args.jobs)], out/'llint-generation.log', env=env)
    checks['wtf_build'] = {
        'attempted': False,
        'reason': ('WTF is a dependency of WebCore' if args.build_webcore else
                   'WebCore configuration only' if configure_webcore else
                   'WebKit configuration or offset replay did not complete'),
    }
    if not configure_webcore and checks['webkit_configure']['passed'] and checks.get('fold_replay', {'passed': True})['passed']:
        checks['wtf_build']=run(['cmake','--build',build,'--target','WTF','--parallel',str(args.jobs)],out/'wtf-build.log',env=env)
        checks['wtf_build']['attempted']=True
    bootstrap_ok=checks['bootstrap']['passed'] and checks['bootstrap'].get('build',{}).get('passed',False)
    threads_ok=checks['spiceos_threads']['passed'] and checks['spiceos_threads'].get('build',{}).get('passed',False)
    icu_ok=checks['icu']['passed'] and checks['icu'].get('build',{}).get('passed',False)
    passed=bootstrap_ok and threads_ok and icu_ok and checks['webkit_configure']['passed']
    if configure_webcore:
        webcore_commands = [entry for entry in commands if 'CMakeFiles/WebCore.dir/' in entry.get('output', entry['command'])]
        checks['webcore_compile_commands'] = {'passed': bool(webcore_commands), 'commands': len(webcore_commands)}
        passed = passed and checks['compile_flags']['passed'] and bool(webcore_commands)
    else:
        passed = passed and checks['wtf_build'].get('passed', False)
    if generate_llint:
        passed = (passed and checks.get('compile_flags', {}).get('passed', False)
                  and checks.get('offset_prerequisites', {}).get('passed', False)
                  and checks.get('fold_replay', {}).get('passed', False)
                  and checks.get('llint_generation', {}).get('passed', False))
        check_name, targets, log_name = (
            ('webcore_build', ['JavaScriptCoreJIT', 'WebCore', 'WebCoreDOMAndRendering',
                               'WebCoreStyle', 'WebCoreJSBindings', 'WebCoreInspector'],
             'webcore-build.log') if args.build_webcore else
            ('javascriptcore_build', ['JavaScriptCore', 'JavaScriptCoreJIT'], 'javascriptcore-build.log')
        )
        checks[check_name] = {
            'attempted': False, 'reason': 'SPICEOS configuration or dependency build failed',
        }
        if passed:
            checks[check_name] = run(
                ['cmake', '--build', build, '--target', *targets, '--parallel', str(args.jobs)],
                out/log_name, env=env)
            checks[check_name]['attempted'] = True
        passed = passed and checks[check_name].get('passed', False)
    if args.build_pal:
        checks['pal_build'] = {'attempted': False, 'reason': 'SPICEOS dependency build failed'}
        if passed:
            checks['pal_build'] = run(['cmake', '--build', build, '--target', 'PAL',
                '--parallel', str(args.jobs)], out/'pal-build.log', env=env)
            checks['pal_build']['attempted'] = True
        passed = passed and checks['pal_build'].get('passed', False)
    inputs={str(path):digest(path) for path in (*cmake_overlay,Path(__file__).resolve(),
        ROOT/'tools/webkit_offset_table.py', ROOT/'tools/fold_replay.py',
        ROOT/'tools/stage_webkit_cloop.py', cloop_backend, cloop_patch,
        toolchain,vfs,cxx_path,port_path,libc,libcxx,libm,
        source/'Source/cmake/OptionsJSCOnly.cmake',source/'Source/cmake/WebKitMacros.cmake',
        source/'Source/WTF/wtf/PlatformJSCOnly.cmake')}
    inputs[str(source/'Source/cmake/WebKitCommon.cmake')]=digest(source/'Source/cmake/WebKitCommon.cmake')
    if args.ruby:inputs[str(args.ruby.resolve())]=digest(args.ruby.resolve())
    if configure_webcore and local_gperf.is_file():
        inputs[str(local_gperf.resolve())] = digest(local_gperf)
    ruby_manifest=ROOT/'build/host-tools/ruby-packages/manifest.json'
    if args.ruby==local_ruby and ruby_manifest.exists():inputs[str(ruby_manifest)]=digest(ruby_manifest)
    report={'passed':passed,'revision':revision,'checks':checks,'toolchain':str(toolchain),'inputs':inputs,
            'bootstrap_is_link_only':True,'host_tools':{t:shutil.which(t) for t in ('cmake','ninja','ruby','perl','python3')},
            'target_dependency_search':'sysroot only; host programs allowed; executable link checks, no cached successes',
            'selected_jsc_only_platform':'Upstream non-Windows JSCOnly selects POSIX memory/threading sources; SPICEOS adaptation remains.',
            'ruby_override':str(args.ruby) if args.ruby else None,
            'ready_for_javascriptcore':checks.get('javascriptcore_build', {}).get('passed', False),
            'scope':('SPICEOS WebCore cross-build. No application link or runtime checks.' if args.build_webcore
                     else 'SPICEOS WebCore CMake configuration and target compile commands.' if configure_webcore
                     else 'SPICEOS JSCOnly cross-build. No application link or runtime checks.')}
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    # build_webkit_runtime.py must not restage the overlay from a snapshot this
    # run only just wrote; the marker is unambiguous even though the driver's
    # own log name does not follow the output directory.
    (out/'configure-in-progress').unlink(missing_ok=True)
    for name,check in checks.items():
        check_ok=check.get('passed') and check.get('build',{}).get('passed',True)
        print(('NOT ATTEMPTED' if check.get('attempted') is False else 'PASS' if check_ok else 'BLOCKED')+': '+name)
    print(f'Evidence: {out/"report.json"}')
    raise SystemExit(0 if passed else 1)


if __name__=='__main__':main()
