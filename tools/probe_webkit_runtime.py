#!/usr/bin/env python3
"""Probe baseline or staged WTF headers and the remaining JSC value boundary."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from probe_newlib_runtime import ROOT, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--webkit', type=Path, default=ROOT / 'WebKit')
    parser.add_argument('--patched', action='store_true', help='Probe the isolated purecap header overlay and JSC representation guard')
    args = parser.parse_args()
    candidate, source = args.candidate.resolve(), args.webkit.resolve()
    cxx = candidate / 'cxx/report.json'
    if not cxx.exists():
        parser.error('build the C++ foundation with make newlib-cxx first')
    foundation = json.loads(cxx.read_text())
    if not foundation['passed']:
        parser.error('the C++ foundation build did not pass')
    revision = subprocess.check_output(['git', '-C', source, 'rev-parse', 'HEAD'], text=True).strip()
    expected = '78c26c626da9a882c878c9e055c1a148d093eb3c'
    if revision != expected:
        parser.error('WebKit revision differs from the recorded port baseline; record/audit the change first')
    port = None
    if args.patched:
        port_path = candidate / 'webkit-runtime/report.json'
        if not port_path.exists():
            parser.error('run make webkit-runtime first')
        port = json.loads(port_path.read_text())
        if not port['passed'] or any(hashlib.sha256(Path(p).read_bytes()).hexdigest() != h
                                    for p, h in {**port['inputs'], **port['patches']}.items()):
            parser.error('purecap overlay failed or its inputs changed; rebuild make webkit-runtime')
    output = candidate / ('webkit-probe-purecap' if args.patched else 'webkit-probe')
    output.mkdir(exist_ok=True)
    probe = output / 'platform.cpp'
    probe.write_text('#include <wtf/Platform.h>\nstatic_assert(sizeof(void*) == 16);\n')
    command = port['command'] if port else [*foundation['command'], '-I', str(source / 'Source/WTF')]
    check = run([*command, '-c', probe,
                 '-o', output / 'platform.o'], output / 'platform.log')
    diagnostic = Path(check['log']).read_text()
    platform = source / 'Source/WTF/wtf/PlatformCPU.h'
    report = {'passed': check['passed'], 'revision': revision,
              'foundation_report_sha256': hashlib.sha256(cxx.read_bytes()).hexdigest(),
              'platform_cpu_sha256': hashlib.sha256(platform.read_bytes()).hexdigest(),
              'check': check, 'unsupported_pointer_width': 'Unsupported pointer width' in diagnostic,
              'scope': 'Upstream WTF Platform.h compile gate only; not a JavaScriptCore build.',
              'ready_for_javascriptcore': False}
    if port:
        encoded=output/'encoded.cpp'
        encoded.write_text('#include <EncodedValueDescriptor.h>\n')
        overlay=candidate/'webkit-runtime/overlay'
        jsc=run([*command,'-I',overlay/'Source/JavaScriptCore/runtime',
                 '-I',source/'Source/JavaScriptCore/runtime','-c',encoded,'-o',output/'encoded.o'],output/'encoded.log')
        raw=output/'upstream-value.cpp'
        original=source/'Source/JavaScriptCore/runtime/EncodedValueDescriptor.h'
        raw.write_text('#include "'+str(original)+'"\n'
                       'static_assert(sizeof(JSC::EncodedJSValue)>=sizeof(JSC::JSCell*),\n'
                       '"EncodedJSValue cannot store a capability pointer");\n')
        layout=run([*command,'-c',raw,'-o',output/'upstream-value.o'],output/'upstream-value.log')
        experiment=output/'value-experiment.cpp'
        experiment.write_text('#include <EncodedValueDescriptor.h>\n'
                              'static_assert(sizeof(JSC::EncodedJSValue)==32);\n'
                              'static_assert(alignof(JSC::EncodedJSValue)==16);\n')
        value_command=[*command,'-DJSC_PURECAP_VALUE_EXPERIMENT=1',
                       '-I',overlay/'Source/JavaScriptCore/runtime','-I',source/'Source/JavaScriptCore/runtime']
        value_check=run([*value_command,'-c',experiment,'-o',output/'value-experiment.o'],output/'value-experiment.log')
        consumer=output/'consumer.cpp'
        consumer.write_text('#include <JSCJSValue.h>\n')
        consumer_check=run([*value_command,'-c',consumer,'-o',output/'consumer.o'],output/'consumer.log')
        consumer_guard=not consumer_check['passed'] and 'Purecap JSValue consumers and interpreter slots are not migrated' in Path(consumer_check['log']).read_text()
        primitive=output/'primitive.cpp'
        primitive.write_text('#include <JSCJSValue.h>\nstatic_assert(sizeof(JSC::JSValue)==32);\n'
                             'int f(){return JSC::JSValue(17).asInt32();}\n')
        primitive_command=[*value_command,'-DJSC_PURECAP_JSVALUE_EXPERIMENT=1']
        primitive_check=run([*primitive_command,'-c',primitive,'-o',output/'primitive.o'],output/'primitive.log')
        slots=output/'slots.cpp'
        slots.write_text('#include <Register.h>\n')
        slot_check=run([*primitive_command,'-I',overlay/'Source/JavaScriptCore/interpreter',
                        '-I',source/'Source/JavaScriptCore/interpreter','-c',slots,'-o',output/'slots.o'],output/'slots.log')
        slot_guard=not slot_check['passed'] and 'Purecap interpreter Register and CallFrame slots are not migrated' in Path(slot_check['log']).read_text()
        registers=output/'registers.cpp'
        registers.write_text('#include <Register.h>\n#include <PurecapCallFrameStorage.h>\n'
                             'static_assert(sizeof(JSC::Register)==32);\n'
                             'static_assert(sizeof(JSC::PurecapCallFrameHeader)==96);\n')
        register_command=[*primitive_command,'-DJSC_PURECAP_REGISTER_EXPERIMENT=1',
                          '-I',overlay/'Source/JavaScriptCore/interpreter','-I',source/'Source/JavaScriptCore/interpreter']
        register_check=run([*register_command,'-c',registers,'-o',output/'registers.o'],output/'registers.log')
        frame=output/'frame.cpp';frame.write_text('#include <CallFrame.h>\n')
        frame_check=run([*register_command,'-c',frame,'-o',output/'frame.o'],output/'frame.log')
        frame_guard=not frame_check['passed'] and 'Purecap CallFrame VM and stack-walker consumers are not migrated' in Path(frame_check['log']).read_text()
        frames=output/'frames.cpp'
        frames.write_text('#include <CallFrame.h>\n#include <StackVisitor.h>\n'
                          'void f(){JSC::PurecapFrameStack s;JSC::StackVisitor::visit(s,[](const JSC::CallFrame&,size_t){return true;});}\n')
        frame_command=[*register_command,'-DJSC_PURECAP_FRAME_EXPERIMENT=1',
                       '-I',overlay/'Source/JavaScriptCore/bytecode','-I',overlay/'private-headers']
        owned_check=run([*frame_command,'-c',frames,'-o',output/'frames.o'],output/'frames.log')
        cloop=output/'cloop.cpp';cloop.write_text('#include <LLIntCLoop.h>\n')
        cloop_check=run([*frame_command,'-I',overlay/'Source/JavaScriptCore/llint','-I',source/'Source/JavaScriptCore/llint',
                         '-c',cloop,'-o',output/'cloop.o'],output/'cloop.log')
        cloop_guard=not cloop_check['passed'] and 'Purecap C-loop operands and entry ABI are not migrated' in Path(cloop_check['log']).read_text()
        operands=output/'operands.cpp'
        operands.write_text('#include <LLIntCLoop.h>\n'
                            'bool decode(std::span<const uint8_t> bytes) { return JSC::PurecapBytecodeOperand::decode(bytes, JSC::PurecapBytecodeOperand::Width::Narrow).has_value(); }\n')
        operand_check=run([*frame_command,'-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
                           '-I',overlay/'Source/JavaScriptCore/llint','-I',overlay/'Source/JavaScriptCore/bytecode',
                           '-c',operands,'-o',output/'operands.o'],output/'operands.log')
        dispatch=output/'dispatch.cpp'
        dispatch.write_text('#include <LLIntCLoop.h>\n'
                            'auto execute(std::span<const uint8_t> code, std::span<const JSC::JSValue> arguments) { return JSC::LLInt::executePurecapSlice(code, arguments, 1, {}); }\n')
        dispatch_check=run([*frame_command,'-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
                            '-DJSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT=1',
                            '-I',overlay/'Source/JavaScriptCore/llint','-I',overlay/'Source/JavaScriptCore/bytecode',
                            '-I',candidate/'webkit-runtime/bytecode-generated',
                            '-c',dispatch,'-o',output/'dispatch.o'],output/'dispatch.log')
        report.update(platform_passed=check['passed'],jsc_check=jsc,upstream_value_layout=layout,
                      owned_frame_experiment=owned_check,operand_experiment=operand_check,dispatch_experiment=dispatch_check,cloop_check=cloop_check,cloop_guard_detected=cloop_guard,
                      register_experiment=register_check,frame_check=frame_check,frame_guard_detected=frame_guard,
                      primitive_experiment=primitive_check,slot_check=slot_check,slot_guard_detected=slot_guard,
                      value_experiment=value_check,consumer_check=consumer_check,consumer_guard_detected=consumer_guard,
                      value_guard_detected='Purecap JSC value representation is not implemented' in Path(jsc['log']).read_text(),
                      passed=check['passed'] and jsc['passed'],patched=True,
                      scope='Patched WTF platform-header and remaining JSC representation gate; not an engine build.')
    (output / 'report.json').write_text(json.dumps(report, indent=2)+'\n')
    print(('PASS' if check['passed'] else 'BLOCKED') + ': ' + ('patched' if port else 'upstream') + ' WTF platform-header compile gate')
    if port and report['value_guard_detected']:
        if report['value_experiment']['passed']:
            print('PASS: opt-in 32-byte capability-preserving value record')
        if report['primitive_experiment']['passed']:
            print('PASS: opt-in primitive JSValue constructors, extraction and encode/decode')
        if report['register_experiment']['passed']:
            print('PASS: opt-in 32-byte value registers and typed frame-header storage')
        if report['owned_frame_experiment']['passed']:
            print('PASS: opt-in owned frames and managed-chain walking')
        if report['operand_experiment']['passed']:
            print('PASS: opt-in typed C-loop operands')
        if report['dispatch_experiment']['passed']:
            print('PASS: opt-in C-loop dispatch')
        print('BLOCKED: full C-loop entry, VM/native stack integration and GC are not migrated.')
    if report['unsupported_pointer_width']:
        print('WTF rejects the real 16-byte capability pointer width; a purecap platform/representation audit is required.')
    print(f'Evidence: {output / "report.json"}')
    raise SystemExit(0 if report['passed'] else 1)


if __name__ == '__main__':
    main()
