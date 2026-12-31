#!/usr/bin/env python3
"""Tests of tools/hako.py (no build, no network)."""
from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.dont_write_bytecode = True
SPEC = importlib.util.spec_from_file_location("athrill_xtensa_hako", Path(__file__).with_name("hako.py"))
assert SPEC is not None and SPEC.loader is not None
hako = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = hako
SPEC.loader.exec_module(hako)
BOARD = Path(__file__).resolve().parents[1] / "test/board/board.expected"


class HakoTest(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve() / "athrill-target-xtensa"
        self.root.mkdir()

    def context(self, platform_name: str, text: str = "version: 1\n") -> "hako.BuildContext":
        manifest = self.root / "hakoniwa-build.yaml"
        manifest.write_text(text, encoding="utf-8")
        with mock.patch.object(hako, "_host_platform", return_value=(platform_name, "x64")):
            return hako.create_context(manifest, self.root)

    def test_manifest_of_the_repository_is_the_default(self) -> None:
        manifest = Path(__file__).resolve().parents[1] / "hakoniwa-build.yaml"
        self.assertEqual(hako.resolve_config(hako.load_simple_yaml(manifest)), hako.DEFAULT_CONFIG)

    def test_unknown_key_is_an_error(self) -> None:
        with self.assertRaises(hako.ConfigError):
            self.context("linux", "version: 1\nfeatures:\n  multi_instances: true\n")

    def test_windows_builds_with_zig_and_other_hosts_with_their_compiler(self) -> None:
        toolchain = self.root.parent / "athrill-device" / "cmake" / "zig-windows.cmake"
        self.assertIn(f"-DCMAKE_TOOLCHAIN_FILE={toolchain}", hako.configure_command(self.context("windows")))
        for name in ("macos", "linux"):
            command = hako.configure_command(self.context(name))
            self.assertNotIn("CMAKE_TOOLCHAIN_FILE", "\n".join(command))
            self.assertIn(f"-DATHRILL_DEVICE_YAML_SOURCE_DIR={self.root.parent / 'libyaml'}", command)
            for option in ("ATHRILL_ENABLE_MULTI_INSTANCE", "ATHRILL_ENABLE_JIT", "ATHRILL_ENABLE_POLL_FAST_FORWARD", "ATHRILL_DEVICE_ENABLE_TICK_SKIP"):
                self.assertIn(f"-D{option}=ON", command)
        self.assertIn("-DATHRILL_ENABLE_JIT=OFF", hako.configure_command(self.context("windows")))

    def test_smoke_asks_for_the_output_the_clock_limit_and_the_fast_settings(self) -> None:
        expected = BOARD.read_text(encoding="utf-8")
        output = f"{expected}EXIT for timeout({hako.SMOKE_CLOCKS}).\ndevice tick skipping on\nPOLL FAST FORWARD loops=0 clocks=0\nXTENSA JIT: 9 blocks, 31 native,\n"
        self.assertIsNone(hako.smoke_problem(output, expected, 1, True))
        self.assertIsNotNone(hako.smoke_problem(output, expected, 0, True))
        self.assertIsNotNone(hako.smoke_problem(output.replace("calls of the other core: 200", "calls of the other core: 199"), expected, 1, True))
        self.assertIsNotNone(hako.smoke_problem(output.replace("EXIT", ""), expected, 1, True))
        self.assertIsNotNone(hako.smoke_problem(output.replace("skipping on", "skipping off"), expected, 1, True))
        self.assertIsNotNone(hako.smoke_problem(output.replace("POLL", ""), expected, 1, True))
        self.assertIsNotNone(hako.smoke_problem(output.replace("31 native", "0 native"), expected, 1, True))
        self.assertIsNone(hako.smoke_problem(output.replace("31 native", "0 native"), expected, 1, False))

    def test_receipt_names_the_sources_and_the_toolchain(self) -> None:
        text = hako.write_receipt(self.context("windows"), self.root / "prefix").read_text(encoding="utf-8")
        for line in ("  id: athrill-target-xtensa", "  toolchain: zig", "  target_esp32s3: true", "  multi_instance: true",
                     "  jit: false", "  poll_fast_forward: true", "  tick_skip: true", "  sljit_commit: ",
                     "  libyaml_commit: ", '  - path: "bin/athrill3-esp32s3.exe"'):
            self.assertIn(line, text)


if __name__ == "__main__":
    unittest.main()
