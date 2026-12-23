#!/usr/bin/env python3
"""Isolated warm compile/relink. Never invokes a build in out/Prototype.

Run from anywhere: python3 -I /absolute/path/to/motion_ipc_warm_build.py
Optional --sdk /absolute/path/to/MacOSX.sdk overrides cached SDK-rooted flags
and generates separate matching module-map/PCM artifacts from existing rules.
Requires the owner's existing out/MotionBrowserView cache. Ninja tools only
query that cache; compiler and linker commands run exclusively in that output.
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'out/MotionBrowserView'
NINJA = ROOT / 'third_party/ninja/ninja'
STARTUP = 'chrome/browser/fork/motion_ipc/'
NEW = ['motion_ipc_' + name for name in
       ('bootstrap', 'capture', 'extension_bundle', 'extension_command', 'extension_provision',
        'hidden_policy', 'input', 'keyboard', 'service', 'tabs', 'transport')]
EXISTING = [
    'obj/chrome/chrome_dll/chrome_main_delegate.o',
    'obj/chrome/browser/core/chrome_browser_main_mac.o',
    'obj/chrome/browser/extensions/api/messaging/messaging/native_message_process_host.o',
    'obj/chrome/browser/ui/views/frame/browser_view/browser_view.o',
    'obj/chrome/browser/download/impl/download_request_limiter.o',
    'obj/chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate/browser_web_contents_delegate.o',
]


def query(tool, *args):
    return subprocess.check_output([NINJA, '-t', tool, *args], cwd=OUT, text=True)


def run(command):
    subprocess.run(command, cwd=OUT, check=True)


def sdk_command(command, sdk=None):
    """Replace only the cached Apple sysroot, preserving all toolchain flags."""
    command = list(command)
    positions = [index + 1 for index, flag in enumerate(command) if flag == '-isysroot']
    if not positions or any(index >= len(command) for index in positions):
        raise SystemExit('Missing cached -isysroot argument; refusing to guess SDK flags')
    if sdk is not None:
        sdk = Path(sdk)
        if not sdk.is_absolute():
            raise SystemExit('--sdk must be an absolute SDK directory')
        cached_roots = {command[index].rstrip('/') for index in positions}
        def sdk_path(value):
            for root in cached_roots:
                if value == root or value.startswith(root + '/'):
                    return str(sdk) + value[len(root):]
            return value
        for index, argument in enumerate(command):
            if index and command[index - 1] in ('-L', '-F'):
                command[index] = sdk_path(argument)
            elif argument.startswith(('-L', '-F')) and len(argument) > 2:
                command[index] = argument[:2] + sdk_path(argument[2:])
        for index in positions:
            command[index] = str(sdk)
    for index in positions:
        selected = Path(command[index])
        resolved = selected if selected.is_absolute() else OUT / selected
        if not resolved.is_dir() or not (resolved / 'SDKSettings.plist').is_file():
            raise SystemExit(f'Missing Apple SDK: {selected}. Pass --sdk /absolute/path/to/MacOSX.sdk')
    return command


def sdk_module_command(command):
    """Use separately generated module artifacts; never mix old-SDK PCM files."""
    replacements = {
        'gen/build/modules/module.modulemap': 'gen/build/modules/native-sdk.modulemap',
        'obj/build/modules/system/module.pcm': 'obj/build/modules/system/native-sdk.module.pcm',
    }
    result = []
    for argument in command:
        for old, new in replacements.items():
            argument = argument.replace(old, new)
        result.append(argument)
    return result


def prepare_sdk_modules(sdk):
    target = 'gen/build/modules/module.modulemap'
    generator = shlex.split(query('commands', '-s', target))
    cached_sdk = generator[generator.index('-isysroot') + 1]
    generator = sdk_command(generator, sdk)
    for index, argument in enumerate(generator):
        if argument.startswith(cached_sdk + '/'):
            generator[index] = str(Path(sdk) / argument[len(cached_sdk) + 1:])
    print('Generate isolated SDK module map', flush=True)
    run(sdk_module_command(generator))
    print('Compile isolated SDK system module', flush=True)
    pcm = shlex.split(query('commands', '-s', 'obj/build/modules/system/module.pcm'))
    run(sdk_module_command(sdk_command(pcm, sdk)))


def options(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', help='Explicit installed Apple SDK directory; replaces cached sysroot only')
    parser.add_argument('--compile-only', action='store_true')
    parser.add_argument('--test', action='store_true')
    parser.add_argument('--test-only', action='store_true')
    return parser.parse_args(argv)


def main():
    args = options()
    if not (OUT / 'libchrome_dll.dylib').is_file():
        raise SystemExit('Missing isolated warm cache; refusing to touch Prototype')
    template = sdk_command(shlex.split(query('commands', '-s', EXISTING[0])), args.sdk)
    if args.sdk:
        prepare_sdk_modules(args.sdk)
        template = sdk_module_command(template)
    original_source = next(arg for arg in template if arg.endswith('/chrome_main_delegate.cc'))
    output_index = template.index('-o') + 1
    objects = []
    for name in NEW:
        obj = 'obj/chrome/browser/core/' + name + '.o'
        command = list(template)
        command[command.index(original_source)] = '../../' + STARTUP + name + '.cc'
        command[output_index] = obj
        if '-MF' in command:
            command[command.index('-MF') + 1] = obj + '.d'
        if not args.test_only:
            print('Compile', name, flush=True)
            run(command)
        objects.append(obj)
    if not args.test_only:
        for obj in EXISTING:
            print('Compile', obj, flush=True)
            command = sdk_command(shlex.split(query('commands', '-s', obj)), args.sdk)
            run(sdk_module_command(command) if args.sdk else command)
    if args.test or args.test_only:
        tests = []
        for name in ('motion_ipc_contract_test', 'motion_ipc_extension_bundle_test'):
            obj = 'obj/chrome/browser/core/' + name + '.o'
            command = list(template)
            command[command.index(original_source)] = '../../' + STARTUP + name + '.cc'
            command[output_index] = obj
            if '-MF' in command:
                command[command.index('-MF') + 1] = obj + '.d'
            run(command)
            tests.append(obj)
        compiler = template[0]
        binary = OUT / 'motion_ipc_contract_test'
        run(sdk_command([compiler, '--target=arm64-apple-macos', '-isysroot',
             'sdk/xcode_links/MacOSX27.2.sdk', '-mmacos-version-min=13.0',
             '-nostdlib++', *tests, 'obj/chrome/browser/core/motion_ipc_transport.o',
             'obj/chrome/browser/core/motion_ipc_extension_bundle.o',
             'obj/components/crx_file/crx_file/id_util.o',
             '-L.', '-lbase', '-lurl', '-lcrcrypto', '-lc++_chrome', '-lc++abi',
             '-Wl,-rpath,@executable_path', '-o', str(binary)], args.sdk))
        native = ROOT.parent.parent / 'motionscript-native/scripts/browser-service'
        fixture = native / 'tests/fixtures/native-ipc-contract.json'
        subprocess.run([binary, fixture, native / 'vendor/extension'], cwd=OUT, check=True)
        print('PASS shared bootstrap/provision contract + real bundle/path/key validation + fragmented pipe + EOF + 16MiB cap', flush=True)
    if args.compile_only or args.test_only:
        return
    lib = 'libchrome_dll.dylib'
    command = shlex.split(query('commands', '-s', lib))
    expanded, = (shlex.split(entry['command']) for entry in
                 json.loads(query('compdb', '-x', 'solink'))
                 if entry['output'] == lib)
    index, = (i for i, arg in enumerate(command)
              if arg.startswith('@') and arg.endswith('.rsp'))
    end = len(expanded) - (len(command) - index - 1)
    if end != index + 1 or command[:index] != expanded[:index] or command[index + 1:] != expanded[end:]:
        raise SystemExit('Unexpected response-file expansion; refusing to relink')
    # Object paths contain no whitespace. Preserve Ninja's expanded response
    # verbatim; append the new source-set objects exactly once.
    (OUT / command[index][1:]).write_text(expanded[index] + ' ' + ' '.join(objects) + '\n')
    command = sdk_command(command, args.sdk)
    environment = dict(os.environ, ZERO_AR_DATE='1')
    version, *link = command
    if not version.startswith('TOOL_VERSION='):
        raise SystemExit('Unexpected linker rule')
    environment['TOOL_VERSION'] = version.split('=', 1)[1]
    print('Relink isolated libchrome_dll.dylib', flush=True)
    subprocess.run(link, cwd=OUT, env=environment, check=True)


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(f'Isolated build failed (exit {error.returncode})') from None
