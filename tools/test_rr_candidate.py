"""Offline tests for rr_candidate.py. No fixture executable is ever run."""

from argparse import Namespace
from contextlib import redirect_stdout
import copy
import hashlib
import io
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import rr_candidate as rr


def pe64():
    header = bytearray(90)
    header[:2] = b"MZ"
    struct.pack_into("<I", header, 60, 64)
    header[64:68] = b"PE\0\0"
    struct.pack_into("<H", header, 68, 0x8664)
    struct.pack_into("<HH", header, 86, 0x2000, 0x20b)
    return header


SOURCE = "a" * 40
BUILD_ID = "0" * 32


def build_marker(commit, build_id):
    return f"PrivateBuild\0TRE rr-only-x64 {commit} {build_id}\0".encode("utf-16-le")


def readobj_output(imports="Import {\n  Name: KERNEL32.dll\n}\n", *, commit=None, build_id=BUILD_ID):
    headers = "  DataDirectory {\n    ExportTableRVA: 0x2000\n    ExportTableSize: 0x200\n  }\n"
    exports = "".join(f"Export {{\n  Ordinal: {i}\n  Name: {name}\n  RVA: 0x1010\n}}\n"
                      for i, name in enumerate(sorted(rr.CALLBACK_EXPORTS), 1))
    report = headers + imports + exports
    if commit:
        marker = build_marker(commit, build_id)
        dump = "".join(f"            {i:04X}: {marker[i:i + 16].hex().upper()} |...|\n"
                       for i in range(0, len(marker), 16))
        report += "Resources [\n  Type: VERSIONINFO (ID 16) [\n          Data (\n" + dump + "          )\n  ]\n]\n"
    return report


def elf(shared=False):
    header = bytearray(64)
    header[:7] = b"\x7fELF\x02\x01\x01"
    struct.pack_into("<HHIQ", header, 16, 3, 62, 1, 0 if shared else 64)
    return header


class PackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="tre-rr-input-fixture-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.client = self.root / "@tre"
        for name in ("mod.cpp", "meta.cpp", "tre_logo_medium_ca.paa", "keys/fixture.bikey"):
            self.put(f"@tre/{name}", b"synthetic, not a game artifact\n")
        for name in rr.CORE_PBOS:
            self.add_pbo(name)
        for name in rr.REQUIRED_DLLS:
            self.put(f"@tre/{name}", pe64())
        self.pins = {
            "schema": 2, "mode": "fixture", "profile": "rr-only-x64", "tre_version": "0.0.0.0",
            "client": {"path": "@tre", "origin": "synthetic fixture"},
            "linux_host": {**self.pin("stonks-rr-host", elf()), "origin": "synthetic fixture"},
            "relay": {"origin": "synthetic fixture",
                      "launcher": self.pin("tre-game-bridge.exe", b"#!/bin/sh\n# tre-game-bridge.exe.so\nexit 99\n"),
                      "library": self.pin("tre-game-bridge.exe.so", elf(shared=True))},
            "stonks_module": {"origin": "synthetic fixture", "binaries": {"stonks-app": self.pin("stonks-app", elf())}},
        }
        self.repin_client()

    def put(self, path, data):
        path = self.root / path
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(data)

    def add_pbo(self, name):
        self.put(f"@tre/addons/{name}", b"synthetic PBO\n")
        self.put(f"@tre/addons/{name}.fixture.bisign", b"synthetic signature\n")

    def pin(self, path, data):
        self.put(path, data)
        return {"path": path, "sha256": hashlib.sha256(data).hexdigest()}

    def cli(self, *args):
        return subprocess.run([sys.executable, rr.__file__, *args], capture_output=True, text=True, timeout=20)

    def repin_client(self):
        result = self.cli("hash-client", self.client)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.pins["client"]["tree_sha256"] = result.stdout.strip()

    def run_pins(self, command="preflight", pins=None, flags=()):
        path = self.root / "pins.json"
        path.write_text(json.dumps(self.pins if pins is None else pins), encoding="utf-8")
        return self.cli(command, path, *flags)

    def test_fixture_assembly_and_manifest(self):
        result = self.run_pins()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("Bundle:", result.stdout)
        result = self.run_pins("assemble")
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        bundle = Path(lines[1].removeprefix("Bundle: "))
        self.assertEqual(bundle.parent, rr.SCRATCH)
        self.assertTrue(bundle.name.startswith("tre-rr-fixture-"))
        self.addCleanup(shutil.rmtree, bundle)
        manifest_hash = lines[2].removeprefix("Manifest SHA-256: ")
        manifest = json.loads((bundle / rr.MANIFEST).read_bytes())
        self.assertEqual(manifest["mode"], "fixture")
        self.assertEqual(manifest["profile"], "rr-only-x64")
        self.assertEqual({path.name for path in (bundle / rr.CLIENT).glob("*.dll")},
                         {"tre_arma_x64.dll", "tre_x64.dll"})
        self.assertFalse((bundle / rr.CLIENT / "plugin").exists())
        for name in rr.RELAY_FILES:
            self.assertTrue((bundle / "linux/relay" / name).is_file())
            self.assertFalse((bundle / rr.CLIENT / name).exists())
        self.assertIs(manifest["playable"], False)
        self.assertEqual(manifest["runtime_evidence"], "not-verified")
        self.assertEqual(manifest["addon_signature_verification"], "skipped-synthetic-fixture")
        for name in rr.CORE_PBOS | {f"{pbo}.fixture.bisign" for pbo in rr.CORE_PBOS}:
            self.assertEqual((bundle / rr.SERVER_ADDONS / name).read_bytes(),
                             (bundle / rr.CLIENT / "addons" / name).read_bytes())
        self.assertEqual((bundle / rr.SERVER_KEYS / "fixture.bikey").read_bytes(),
                         (bundle / rr.CLIENT / "keys/fixture.bikey").read_bytes())
        self.assertFalse((bundle / "server/@tre/tre_arma_x64.dll").exists())
        self.assertFalse((bundle / "linux/relay/smoke-peer.exe").exists())
        self.assertTrue((bundle / "linux/host/stonks-rr-host").stat().st_mode & 0o100)
        verify = ("verify", bundle, "--manifest-sha256", manifest_hash)
        checked = self.cli(*verify)
        self.assertEqual(checked.returncode, 0, checked.stderr)
        (bundle / rr.SERVER_KEYS / "fixture.bikey").write_bytes(b"changed")
        self.assertIn("bundle file differs", self.cli(*verify).stderr)

    def test_missing_mismatched_or_private_signing_files(self):
        sign = self.client / "addons/tre_main.pbo.fixture.bisign"
        sign.rename(sign.with_name("tre_main.pbo.other.bisign"))
        self.assertIn("missing matching .bisign", self.run_pins().stderr)
        sign.with_name("tre_main.pbo.other.bisign").rename(sign)
        self.put("@tre/keys/fixture.biprivatekey", b"must not ship")
        result = self.run_pins("assemble")
        self.assertEqual(result.returncode, 1)
        self.assertIn("unexpected HEMTT payload", result.stderr)
        self.assertNotIn("Bundle:", result.stdout)

    def test_tree_binary_and_path_failures(self):
        original = (self.client / "mod.cpp").read_bytes()
        self.put("@tre/mod.cpp", b"tampered")
        self.assertIn("client tree SHA-256 mismatch", self.run_pins().stderr)
        self.put("@tre/mod.cpp", original)
        (self.client / "linked.dll").symlink_to(self.client / "tre_x64.dll")
        self.assertIn("symlink or special file", self.run_pins().stderr)
        (self.client / "linked.dll").unlink()
        (self.root / "tre-game-bridge.exe.so").unlink()
        self.assertIn("tre-game-bridge.exe.so", self.run_pins().stderr)
        self.put("tre-game-bridge.exe.so", elf(shared=True))
        self.put("stonks-app", b"not an ELF")
        self.assertIn("SHA-256 mismatch", self.run_pins().stderr)
        self.pins["stonks_module"]["binaries"]["stonks-app"] = self.pin("stonks-app", b"not an ELF")
        self.assertIn("expected executable artifact", self.run_pins().stderr)

    def test_rr_client_rejects_legacy_plugin_and_alternate_dlls(self):
        for name in ("tre_steam_x64.dll", "tre_steam.dll", "plugin/tre_win64.dll", "Plugin/TRE_WIN32.DLL",
                     "tre.dll", "vcruntime140.dll", "tre_arma_x64.dll.so"):
            with self.subTest(name=name):
                self.put(f"@tre/{name}", pe64())
                try:
                    self.assertIn(name, self.cli("hash-client", self.client).stderr)
                    result = self.run_pins("assemble")
                    self.assertEqual(result.returncode, 1)
                    self.assertIn(name, result.stderr)
                    self.assertNotIn("Bundle:", result.stdout)
                finally:
                    (self.client / name).unlink()
                    if "/" in name:
                        (self.client / name).parent.rmdir()

    def test_missing_engine_dll_fails_before_preflight(self):
        (self.client / "tre_x64.dll").unlink()
        result = self.run_pins()
        self.assertEqual(result.returncode, 1)
        self.assertIn("missing source-matched x64 Arma DLLs: tre_x64.dll", result.stderr)

    def test_legacy_inventory_is_only_available_to_upstream_diagnostic(self):
        for name in rr.DLLS - rr.REQUIRED_DLLS:
            self.put(f"@tre/{name}", pe64())
        records, *_ = rr.client_files(self.client)
        self.assertTrue(rr.DLLS <= records.keys())
        with patch.object(rr.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, readobj_output(), "")):
            self.assertIn("tre_steam_x64.dll", rr.audit_extensions(self.client, sys.executable))
        self.assertEqual(self.cli("hash-client", self.client).returncode, 1)
        self.assertEqual(self.cli("audit-extensions", self.client).returncode, 1)

    def test_audit_requires_real_named_exports_and_keeps_import_inventory(self):
        for name in rr.REQUIRED_DLLS - {rr.TRANSPORT_DLL}:
            (self.client / name).unlink()
        with self.assertRaisesRegex(rr.Blocked, "missing x64 client DLLs"):
            rr.audit_extensions(self.client, sys.executable, rr_only=True)
        text = readobj_output()
        with patch.object(rr.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, text, "")):
            report = rr.audit_extensions(self.client, sys.executable, rr_only=True, transport_only=True)
        self.assertEqual(report[rr.TRANSPORT_DLL]["imported_dlls"], ["KERNEL32.dll"])
        self.assertEqual(report[rr.TRANSPORT_DLL]["required_exports"], sorted(rr.CALLBACK_EXPORTS))
        text = text.replace("Name: RVExtensionRegisterCallback\n  RVA: 0x1010",
                            "Name: RVExtensionRegisterCallback\n  RVA: 0x2010")
        with patch.object(rr.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, text, "")):
            with self.assertRaisesRegex(rr.Blocked, "missing Arma exports: RVExtensionRegisterCallback"):
                rr.audit_extensions(self.client, sys.executable, rr_only=True, transport_only=True)

    def test_audit_rejects_unknown_imports_and_dynamic_crt(self):
        for kind, dll in (("Import", "VCRUNTIME140.dll"), ("DelayImport", "TS3CLIENT_WIN64.dll"),
                          ("Import", "missing.dll")):
            with self.subTest(kind=kind, dll=dll):
                text = readobj_output(f"{kind} {{\n  Name: {dll}\n  Import {{\n    Symbol: test\n  }}\n}}\n")
                with patch.object(rr.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, text, "")):
                    with self.assertRaisesRegex(rr.Blocked, f"unsupported imports.*{dll}"):
                        rr.audit_extensions(self.client, sys.executable, rr_only=True)

    def candidate(self, *, command="assemble", verify=True, config="", extra_addon=False, pbo_commit=SOURCE,
                  actual_hash="0" * 40, verified=True, dll_commit=SOURCE, dll_build_id=BUILD_ID):
        for name in ("LICENSE", "LICENSE-Apache-2.0.txt", "NOTICE.md"):
            self.put(f"@tre/{name}", b"synthetic")
        # A string appended to the file isn't a version resource; only the mocked readobj resource counts.
        self.put("@tre/tre_x64.dll", pe64() + build_marker(SOURCE, BUILD_ID))
        self.repin_client()
        pins = copy.deepcopy(self.pins)
        pins.update(mode="candidate", tre_version="1.1.0.1")
        pins["client"]["source_commit"] = SOURCE
        path = self.root / "pins.json"
        path.write_text(json.dumps(pins), encoding="utf-8")
        verifier = self.root / "fake-hemtt"
        verifier.write_bytes(b"mocked HEMTT executable")

        def run(argv, **_):
            if argv[0] == "git":
                if argv[3] == "cat-file":
                    return subprocess.CompletedProcess(argv, 0, "commit\n", "")
                if argv[3] == "show":
                    return subprocess.CompletedProcess(argv, 0, config, "")
                pbos = rr.CORE_PBOS | ({"tre_extra.pbo"} if extra_addon else set())
                text = "\n".join(f"addons/{Path(pbo).stem.removeprefix('tre_')}/config.cpp" for pbo in pbos)
            elif argv[0] == verifier:
                if argv[1] == "--version":
                    text = "hemtt fixture"
                else:
                    prefix = rr.tre_prefixes([argv[-2].name])[argv[-2].name]
                    text = "\n".join(["Signature: fixture.bisign", "  - Version: V3",
                                      f"  - Stored SHA1 Hash:  {'0' * 40}", f"  - Actual SHA1 Hash:  {actual_hash}",
                                      f"      - prefix: {prefix}", f"      - git: {pbo_commit}",
                                      "      - version: 1.1.0.1", "Verified!" if verified else "not verified"])
            else:
                self.assertEqual(argv[0], Path(sys.executable).resolve())
                if argv[-1].name == rr.TRANSPORT_DLL:
                    text = readobj_output(commit=SOURCE)
                else:
                    text = readobj_output(commit=dll_commit, build_id=dll_build_id)
            return subprocess.CompletedProcess(argv, 0, text, "")

        args = Namespace(command=command, pins=path, hemtt=verifier if verify else None)
        with patch.object(rr.subprocess, "run", side_effect=run), patch.object(rr.shutil, "which", return_value=sys.executable):
            with redirect_stdout(io.StringIO()) as output:
                rr.package(args)
        return output.getvalue()

    def test_candidate_requires_fork_source_and_complete_verified_addons(self):
        cases = [(dict(config='tooltipDelay = "steam_boot.sqf";'), "legacy installer hook"),
                 (dict(extra_addon=True), "addons do not match"),
                 (dict(verify=False), "requires --hemtt"),
                 (dict(verified=False), "did not confirm a V3 signature"),
                 (dict(actual_hash="1" * 40), "invalid stored PBO checksum"),
                 (dict(pbo_commit="b" * 40), "unexpected PBO git")]
        for args, error in cases:
            with self.subTest(error=error), self.assertRaisesRegex(rr.Blocked, error):
                self.candidate(**args)

    def test_candidate_rejects_stock_or_mixed_pe_even_with_new_tree_hash(self):
        for command in ("preflight", "assemble"):
            for commit in (None, "b" * 40):
                with self.subTest(command=command, commit=commit):
                    with self.assertRaisesRegex(rr.Blocked, "tre_x64.dll is not marked as an rr-only-x64 build"):
                        self.candidate(command=command, dll_commit=commit)
            with self.subTest(command=command), self.assertRaisesRegex(rr.Blocked, "same RR build"):
                self.candidate(command=command, dll_build_id="1" * 32)

    def test_candidate_checks_both_staged_dlls(self):
        self.assertNotIn("Bundle:", self.candidate(command="preflight"))
        output = self.candidate().splitlines()
        bundle = Path(output[1].removeprefix("Bundle: "))
        self.addCleanup(shutil.rmtree, bundle)
        manifest = json.loads((bundle / rr.MANIFEST).read_bytes())
        self.assertEqual(manifest["source_commit"], SOURCE)
        self.assertEqual(set(manifest["client_extension_audit"]), {"tre_arma_x64.dll", "tre_x64.dll"})
        self.assertEqual({report["build_id"] for report in manifest["client_extension_audit"].values()}, {BUILD_ID})
        self.assertFalse(manifest["playable"])


if __name__ == "__main__":
    unittest.main()
