#!/usr/bin/env python3
"""Offline SDK-override contract tests; never compiles or starts Chromium."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('warm_build', Path(__file__).with_name('motion_ipc_warm_build.py'))
warm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(warm)


class SdkCommandTest(unittest.TestCase):
    def test_override_all_command_kinds_preserves_flags(self):
        with tempfile.TemporaryDirectory() as directory:
            sdk = Path(directory) / 'MacOSX27.3.sdk'
            sdk.mkdir()
            (sdk / 'SDKSettings.plist').write_text('fixture')
            for command in [
                ['clang++', '-isysroot', 'stale.sdk', '-mmacos-version-min=13.0', '-c', 'source.cc'],
                ['clang++', '-isysroot', 'stale.sdk', '-mmacos-version-min=13.0', '-o', 'test'],
                ['TOOL_VERSION=fixture', 'clang++', '-isysroot', 'stale.sdk', '@link.rsp'],
            ]:
                result = warm.sdk_command(command, str(sdk))
                expected = list(command)
                expected[expected.index('-isysroot') + 1] = str(sdk)
                self.assertEqual(result, expected)
                self.assertIn('stale.sdk', command)
            self.assertEqual(warm.sdk_command(result), result)

    def test_only_sdk_rooted_library_and_framework_paths_change(self):
        with tempfile.TemporaryDirectory() as directory:
            sdk = Path(directory)
            (sdk / 'SDKSettings.plist').write_text('fixture')
            command = ['clang++', '-isysroot', 'sdk/old.sdk', '-Lsdk/old.sdk/usr/lib',
                       '-Fsdk/old.sdk/System/Library/Frameworks', '-L', 'sdk/old.sdk/usr/lib',
                       '-F', 'sdk/old.sdk/System/Library/Frameworks', '-Lsdk/old.sdk-other/lib',
                       '-L./other/sdk/old.sdk/lib', '-o', 'sdk/old.sdk/unchanged-output']
            result = warm.sdk_command(command, str(sdk))
            self.assertEqual(result[3], '-L' + str(sdk / 'usr/lib'))
            self.assertEqual(result[4], '-F' + str(sdk / 'System/Library/Frameworks'))
            self.assertEqual(result[6], str(sdk / 'usr/lib'))
            self.assertEqual(result[8], str(sdk / 'System/Library/Frameworks'))
            self.assertEqual(result[9:], command[9:])

    def test_rejects_relative_missing_or_non_sdk_override(self):
        for value in ['relative.sdk', '/does-not-exist/MacOSX.sdk']:
            with self.assertRaises(SystemExit):
                warm.sdk_command(['clang++', '-isysroot', 'stale.sdk'], value)
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(SystemExit):
                warm.sdk_command(['clang++', '-isysroot', 'stale.sdk'], directory)

    def test_missing_default_has_actionable_error(self):
        with self.assertRaisesRegex(SystemExit, 'Pass --sdk'):
            warm.sdk_command(['clang++', '-isysroot', '/does-not-exist/MacOSX.sdk'])

    def test_never_guesses_sysroot_position(self):
        for command in [['clang++'], ['clang++', '-isysroot']]:
            with self.assertRaises(SystemExit):
                warm.sdk_command(command)

    def test_module_paths_are_isolated_for_map_pcm_and_dependency(self):
        command = ['clang++', '-fmodule-map-file=gen/build/modules/module.modulemap',
                   '-fmodule-file=//build/modules:system=obj/build/modules/system/module.pcm',
                   'gen/build/modules/module.modulemap', '-MF', 'obj/build/modules/system/module.pcm.d']
        result = warm.sdk_module_command(command)
        self.assertEqual(result, ['clang++', '-fmodule-map-file=gen/build/modules/native-sdk.modulemap',
                                  '-fmodule-file=//build/modules:system=obj/build/modules/system/native-sdk.module.pcm',
                                  'gen/build/modules/native-sdk.modulemap', '-MF', 'obj/build/modules/system/native-sdk.module.pcm.d'])
        self.assertIn('gen/build/modules/module.modulemap', command)

    def test_arguments(self):
        args = warm.options(['--compile-only', '--test', '--sdk', '/fixture.sdk'])
        self.assertTrue(args.compile_only)
        self.assertTrue(args.test)
        self.assertFalse(args.test_only)
        self.assertEqual(args.sdk, '/fixture.sdk')


if __name__ == '__main__':
    unittest.main()
