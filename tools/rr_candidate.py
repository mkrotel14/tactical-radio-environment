#!/usr/bin/env python3
"""Assemble or preflight pinned TRE/Stonks artifacts for local Linux testing only."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile


SCRATCH = Path("/tmp")
REPO = Path(__file__).resolve().parent.parent
MANIFEST = "manifest.json"
CLIENT = Path("client/@tre")
SERVER_ADDONS = Path("server/@tre/addons")
SERVER_KEYS = Path("server/keys")
CORE_PBOS = {f"tre_{name}.pbo" for name in ("main", "sys_core", "sys_io", "sys_rpc", "sys_server")}
LEGACY_EXPORTS = {"RVExtension", "RVExtensionVersion"}
CALLBACK_EXPORTS = LEGACY_EXPORTS | {"RVExtensionArgs", "RVExtensionRegisterCallback"}
PROFILE = "rr-only-x64"
SCHEMA = 2
TRANSPORT_DLL = "tre_arma_x64.dll"
CLIENT_EXPORTS = {TRANSPORT_DLL: CALLBACK_EXPORTS, "tre_x64.dll": CALLBACK_EXPORTS}
REQUIRED_DLLS = set(CLIENT_EXPORTS)
WINDOWS_IMPORTS = {"kernel32.dll", "advapi32.dll", "ws2_32.dll"}
# Legacy inventory for the separate, pinned upstream diagnostic; not a candidate profile.
UPSTREAM_EXPORTS = {**CLIENT_EXPORTS, "tre_steam_x64.dll": LEGACY_EXPORTS}
DLLS = {"tre.dll", "tre_arma.dll", "tre_steam.dll", "plugin/tre_win32.dll", "plugin/tre_win64.dll"} | UPSTREAM_EXPORTS.keys()
MOD_FILES = {"mod.cpp", "meta.cpp", "tre_logo_medium_ca.paa", "README.md", "LICENSE",
             "LICENSE-Apache-2.0.txt", "NOTICE.md"}
RELAY_FILES = ("tre-game-bridge.exe", "tre-game-bridge.exe.so")
PORTABLE = re.compile(r"[A-Za-z0-9_@-][A-Za-z0-9_@. -]*")
SHA256 = re.compile(r"[0-9a-f]{64}")
COMMIT = re.compile(r"[0-9a-f]{40}")


class Blocked(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise Blocked(message)


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode("ascii")


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, f"duplicate JSON field: {key}")
        result[key] = value
    return result


def fields(value, expected, label):
    require(isinstance(value, dict) and value.keys() == set(expected.split()),
            f"{label}: expected exactly {expected}")
    return value


def safe_name(name):
    return bool(PORTABLE.fullmatch(name)) and not name.endswith((".", " ")) and not re.fullmatch(
        r"(?i:con|prn|aux|nul|com[0-9]|lpt[0-9])", name.split(".", 1)[0])


def open_file(path):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    if not stat.S_ISREG(os.fstat(fd).st_mode):
        os.close(fd)
        raise Blocked(f"not a regular file: {path}")
    return os.fdopen(fd, "rb")


def fingerprint(path, target=None):
    digest = hashlib.sha256()
    size = 0
    with open_file(path) as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
            size += len(chunk)
            if target is not None:
                target.write(chunk)
    require(size > 0, f"empty file: {path}")
    return {"sha256": digest.hexdigest(), "size": size}


def scan_tree(root):
    require(not root.is_symlink() and root.is_dir(), f"missing or not a plain directory: {root}")
    paths = {}
    pending = [root]
    while pending:
        directory = pending.pop()
        names = set()
        for path in sorted(directory.iterdir()):
            folded = path.name.casefold()
            require(safe_name(path.name) and folded not in names, f"unsafe or case-colliding path: {path}")
            names.add(folded)
            mode = path.lstat().st_mode
            if stat.S_ISDIR(mode):
                pending.append(path)
            else:
                require(stat.S_ISREG(mode), f"symlink or special file is not allowed: {path}")
                paths[path.relative_to(root).as_posix()] = path
    return paths


def client_files(root, *, addons_only=False, rr_only=False):
    paths = scan_tree(root)
    # The upstream diagnostic imports this helper with its legacy inventory; CLI packaging selects RR explicitly.
    dlls = REQUIRED_DLLS if rr_only else DLLS
    if rr_only:
        foreign = {name for name in paths if name.casefold().startswith("plugin/") or
                   (name.casefold().endswith(".dll") and name not in dlls)}
        require(not foreign, f"not an {PROFILE} client; foreign plugin or DLL payload: {', '.join(sorted(foreign))}")
        if not addons_only:
            missing = dlls - paths.keys()
            require(not missing, f"missing source-matched x64 Arma DLLs: {', '.join(sorted(missing))}")
    required = {f"addons/{pbo}" for pbo in CORE_PBOS}
    if not addons_only:
        required |= {"mod.cpp", "meta.cpp", "tre_logo_medium_ca.paa"}
        if not rr_only:
            required |= UPSTREAM_EXPORTS.keys()
    require(required <= paths.keys(), f"client mod missing: {', '.join(sorted(required - paths.keys()))}")
    keys = [name for name in paths if re.fullmatch(r"keys/[A-Za-z0-9_.-]+\.bikey", name)]
    require(len(keys) == 1, "client mod must have exactly one public .bikey in keys/")
    key = keys[0]
    pbos = sorted(name for name in paths if re.fullmatch(r"addons/tre_[a-z0-9_]+\.pbo", name))
    signatures = {f"{pbo}.{Path(key).stem}.bisign" for pbo in pbos}
    addon_files = set(pbos) | signatures
    require(addon_files <= paths.keys(), f"missing matching .bisign: {', '.join(sorted(addon_files - paths.keys()))}")
    allowed = MOD_FILES | dlls | addon_files | {key}
    if not rr_only:
        allowed.add("extras/Wav2B64.exe")
    for name in paths.keys() - allowed:
        require(re.fullmatch(r"extras/examples/(?:[^/]+/)?[^/]+\.(?:sqm|sqf)", name),
                f"unexpected HEMTT payload (not copied): {name}")
    records = {name: fingerprint(path) for name, path in paths.items()
               if not addons_only or name in addon_files or name == key}
    return records, pbos, signatures, key


def require_source_commit(value):
    require(isinstance(value, str) and COMMIT.fullmatch(value), "expected a full TRE Git commit SHA")


def require_checkout_addons(pbos, source_commit):
    def git(*args):
        result = subprocess.run(["git", "--no-pager", "--no-replace-objects", *args], cwd=REPO,
                                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30, check=False)
        require(result.returncode == 0, f"cannot inspect TRE source commit {source_commit}: {result.stderr.strip()}")
        return result.stdout

    require(git("cat-file", "-t", source_commit).strip() == "commit", "TRE source SHA must identify a commit")
    # Matching a version and a set of filenames is not enough: a stock source commit still invokes tre_steam.
    config = git("show", f"{source_commit}:addons/sys_core/config.cpp")
    require(not re.search(r"\b(?:steam_boot|tre_steam)\b", config, re.I),
            f"TRE source commit {source_commit} still has the legacy installer hook; use the RR fork source")
    tree = git("ls-tree", "-r", "--name-only", source_commit, "--", "addons")
    expected = {f"addons/tre_{Path(name).parent.name}.pbo" for name in tree.splitlines()
                if re.fullmatch(r"addons/[^/]+/config\.cpp", name)}
    require(len(expected) >= len(CORE_PBOS) and expected == set(pbos),
            f"client addons do not match TRE source {source_commit}; "
            f"missing: {', '.join(sorted(expected - set(pbos))) or 'none'}; "
            f"extra: {', '.join(sorted(set(pbos) - expected)) or 'none'}")


def validate_image(path, kind):
    # These are format/architecture checks, not a dependency or loader check.
    with open_file(path) as stream:
        header = stream.read(64)
        if kind == "launcher":
            stream.seek(0)
            script = stream.read(8192)
            valid = script.startswith(b"#!/bin/sh\n") and b"tre-game-bridge.exe.so" in script
        elif kind.startswith("pe"):
            wide = kind == "pe64"
            valid = False
            if len(header) == 64 and header.startswith(b"MZ"):
                offset = struct.unpack_from("<I", header, 60)[0]
                if 64 <= offset <= 1024 * 1024:
                    stream.seek(offset)
                    pe = stream.read(26)
                    valid = (len(pe) == 26 and pe[:4] == b"PE\0\0"
                             and struct.unpack_from("<H", pe, 4)[0] == (0x8664 if wide else 0x14c)
                             and struct.unpack_from("<H", pe, 22)[0] & 0x2000
                             and struct.unpack_from("<H", pe, 24)[0] == (0x20b if wide else 0x10b))
        else:
            valid = False
            if len(header) == 64 and header[:7] == b"\x7fELF\x02\x01\x01":
                image_type, machine, version, entry = struct.unpack_from("<HHIQ", header, 16)
                valid = machine == 62 and version == 1 and (image_type == 3 if kind == "shared" else
                                                            image_type in (2, 3) and entry != 0)
    require(valid, f"expected {kind} artifact: {path}")


def rr_build_id(report, source_commit):
    # llvm-readobj prints decoded resource types followed by a hex dump of each resource's data.
    version = re.search(r"^  Type: VERSIONINFO \(ID 16\) \[\n(.*?)^  \]", report, re.M | re.S)
    if not version:
        return None
    marker = f"PrivateBuild\0TRE {PROFILE} {source_commit} ".encode("utf-16-le")
    for dump in re.findall(r"^ +Data \(\n(.*?)^ +\)", version[1], re.M | re.S):
        data = bytes.fromhex(" ".join(re.findall(r"^ +[0-9a-f]+: ([0-9a-f ]+)\|", dump, re.M | re.I)))
        match = re.search(re.escape(marker) + rb"((?:[0-9a-f]\x00){32})\x00\x00", data)
        if match:
            return match[1].decode("utf-16-le")
    return None


def audit_extensions(root, reader, *, transport_only=False, rr_only=False, source_commit=None):
    expected_exports = CLIENT_EXPORTS if rr_only else UPSTREAM_EXPORTS
    names = [TRANSPORT_DLL] if transport_only else sorted(expected_exports)
    if rr_only:
        foreign = [path.name for path in root.iterdir() if path.name.casefold() == "plugin" or
                   (path.name.casefold().endswith(".dll") and path.name not in REQUIRED_DLLS)]
        require(not foreign, f"not an {PROFILE} DLL directory; foreign payload: {', '.join(sorted(foreign))}")
    if source_commit is not None:
        require_source_commit(source_commit)
    missing = [name for name in names if not (root / name).is_file()]
    require(not missing, f"missing x64 client DLLs: {', '.join(missing)}")
    require(reader is not None, "llvm-readobj is required for the x64 client export audit")
    reader = Path(reader).resolve(strict=True)
    flags = ["--coff-exports", "--coff-imports"]
    if rr_only:
        flags.append("--file-headers")
    if source_commit is not None:
        flags.append("--coff-resources")
    reports = {}
    for name in names:
        path = root / name
        validate_image(path, "pe64")
        result = subprocess.run([reader, *flags, path.absolute()],
                                stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                errors="replace", timeout=30, check=False)
        require(result.returncode == 0 and not result.stderr.strip(),
                f"could not inspect {path} with llvm-readobj: {result.stderr.strip()}")
        build_id = None
        if source_commit is not None:
            build_id = rr_build_id(result.stdout, source_commit)
            require(build_id is not None, f"{path} is not marked as an {PROFILE} build of {source_commit}")
        export_start = export_end = 0
        if rr_only:
            table = re.search(r"^    ExportTableRVA: (0x[0-9a-f]+)\n    ExportTableSize: (0x[0-9a-f]+)$",
                              result.stdout, re.M | re.I)
            require(table is not None, f"could not read the export table bounds in {path}")
            export_start = int(table[1], 16)
            export_end = export_start + int(table[2], 16)
        exports = set()
        for block in re.findall(r"^Export \{\n([^}]+)^\}", result.stdout, re.M):
            symbol = re.search(r"^  Name: (\S+)$", block, re.M)
            rva = re.search(r"^  RVA: (0x[0-9a-fA-F]+)$", block, re.M)
            address = int(rva[1], 16) if rva else 0
            # A forwarder points into the export table, even if llvm-readobj does not label it.
            if symbol and address and not export_start <= address < export_end and "  ForwardedTo:" not in block:
                exports.add(symbol[1])
        missing = expected_exports[name] - exports
        require(not missing, f"{path} is missing Arma exports: {', '.join(sorted(missing))}")
        # DelayImport blocks can contain nested symbol records; stop at the unindented closing brace.
        imports = set()
        for block in re.findall(r"^(?:Import|DelayImport) \{\n(.*?)^\}", result.stdout, re.M | re.S):
            imported = re.findall(r"^  Name: (\S+)$", block, re.M)
            require(len(imported) == 1, f"could not read an import name in {path}")
            imports.add(imported[0])
        if rr_only:
            require(imports, f"could not confirm any Win32 imports in {path}")
            unexpected = {dll for dll in imports if dll.casefold() not in WINDOWS_IMPORTS}
            require(not unexpected, f"{path} has unsupported imports for the static-CRT {PROFILE} build: "
                    f"{', '.join(sorted(unexpected))}")
        reports[name] = {"required_exports": sorted(expected_exports[name]), "imported_dlls": sorted(imports),
                         "sha256": fingerprint(path)["sha256"]}
        if build_id is not None:
            reports[name]["build_id"] = build_id
    if source_commit is not None:
        require(len({report["build_id"] for report in reports.values()}) == 1,
                "the x64 Arma DLLs must come from the same RR build")
    return reports


def require_pin(value, label):
    require(isinstance(value, str) and SHA256.fullmatch(value), f"{label}: expected lowercase SHA-256")


def input_path(base, path):
    require(isinstance(path, str) and path.strip(), "artifact path must be a nonempty string")
    return base / path


def plan(pins_path):
    with open_file(pins_path) as source:
        raw_pins = source.read()
    pins = fields(json.loads(raw_pins, object_pairs_hook=unique_object),
                  "schema mode profile tre_version client linux_host relay stonks_module", "pins")
    require(type(pins["schema"]) is int and pins["schema"] == SCHEMA, "unsupported pins schema")
    require(pins["profile"] == PROFILE, f"pins must use the {PROFILE} profile")
    mode = pins["mode"]
    require(mode in ("candidate", "fixture"), "mode must be candidate or fixture")
    version = pins["tre_version"]
    require(isinstance(version, str) and re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", version),
            "tre_version must be the four-part TRE extension version")
    require(mode != "fixture" or version == "0.0.0.0", "fixtures must use TRE version 0.0.0.0")
    require(mode != "candidate" or version != "0.0.0.0", "candidate mode requires a real TRE version")
    base = pins_path.absolute().parent
    outputs = {}
    origins = {}

    def origin(item, role):
        value = item["origin"]
        require(isinstance(value, str) and value.strip(), f"{role}: record a build/source reference")
        origins[role] = value

    def artifact(item, dest, kind, *, executable=False):
        source = input_path(base, item["path"])
        require_pin(item["sha256"], dest)
        record = fingerprint(source)
        require(record["sha256"] == item["sha256"], f"SHA-256 mismatch: {source}")
        validate_image(source, kind)
        outputs[dest] = (source, record, executable or kind in ("launcher", "executable"))

    client = fields(pins["client"], "path tree_sha256 origin" + (" source_commit" if mode == "candidate" else ""),
                    "client")
    origin(client, "client")
    root = input_path(base, client["path"])
    require_pin(client["tree_sha256"], "client.tree_sha256")
    records, pbos, signs, key = client_files(root, rr_only=True)
    if mode == "candidate":
        require_source_commit(client["source_commit"])
        require_checkout_addons(pbos, client["source_commit"])
        missing = {"LICENSE", "LICENSE-Apache-2.0.txt", "NOTICE.md"} - records.keys()
        require(not missing, f"client mod missing notices: {', '.join(sorted(missing))}")
    require(hashlib.sha256(canonical(records)).hexdigest() == client["tree_sha256"],
            f"client tree SHA-256 mismatch: {root}")
    for name in REQUIRED_DLLS:
        validate_image(root / name, "pe64")
    for name, record in records.items():
        outputs[CLIENT / name] = (root / name, record, False)
    for name in set(pbos) | signs:
        outputs[SERVER_ADDONS / Path(name).name] = (root / name, records[name], False)
    outputs[SERVER_KEYS / Path(key).name] = (root / key, records[key], False)

    host = fields(pins["linux_host"], "path sha256 origin", "linux_host")
    origin(host, "linux_host")
    require(input_path(base, host["path"]).name == "stonks-rr-host", "expected Linux stonks-rr-host, not a probe")
    artifact(host, Path("linux/host/stonks-rr-host"), "executable")
    relay = fields(pins["relay"], "origin launcher library", "relay")
    origin(relay, "relay")
    for role, name, kind in zip(("launcher", "library"), RELAY_FILES, ("launcher", "shared")):
        item = fields(relay[role], "path sha256", f"relay.{role}")
        require(input_path(base, item["path"]).name == name, f"expected Winelib companion name {name}")
        artifact(item, Path("linux/relay") / name, kind, executable=True)
    require(outputs[Path("linux/relay") / RELAY_FILES[0]][0].parent ==
            outputs[Path("linux/relay") / RELAY_FILES[1]][0].parent,
            "take the Winelib pair from the same build directory")

    module = fields(pins["stonks_module"], "origin binaries", "stonks_module")
    origin(module, "stonks_module")
    binaries = module["binaries"]
    require(isinstance(binaries, dict) and binaries, "pin at least one Stonks RR module binary")
    names = set()
    for name, item in binaries.items():
        folded = name.casefold()
        require(safe_name(name) and folded not in names and folded not in
                {"tre-game-probe", "tre-game-smoke", "smoke-peer.exe", "stonks-rr-host"},
                f"invalid, duplicate, or diagnostic-only module name: {name}")
        names.add(folded)
        fields(item, "path sha256", f"stonks_module.binaries.{name}")
        require(input_path(base, item["path"]).name == name, f"module binary basename must be {name}")
        artifact(item, Path("linux/stonks-module") / name, "shared" if name.endswith(".so") else "executable")

    manifest = {
        "schema": SCHEMA, "mode": mode, "profile": PROFILE, "tre_version": version, "declared_origins": origins,
        "pins_sha256": hashlib.sha256(raw_pins).hexdigest(),
        "scope": "local-only", "runtime_evidence": "not-verified", "playable": False,
        "files": {path.as_posix(): {**record, "executable": executable}
                  for path, (_, record, executable) in sorted(outputs.items())},
    }
    if mode == "candidate":
        manifest["source_commit"] = client["source_commit"]
    return outputs, manifest, pbos, key


def tre_prefixes(pbos):
    return {pbo: r"z\tre\addons" + "\\" + Path(pbo).stem.removeprefix("tre_") for pbo in pbos}


def hemtt_check(hemtt, cwd, addon_dir, pbos, key, prefixes, *, properties=None):
    require(hemtt is not None, "candidate mode requires a trusted HEMTT executable (--hemtt)")
    hemtt = hemtt.resolve(strict=True)

    def run(*args):
        result = subprocess.run([hemtt, *args], cwd=cwd, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                errors="replace", timeout=60, check=False)
        require(result.returncode == 0, f"HEMTT {' '.join(map(str, args))} failed:\n{result.stdout.strip()}")
        return result.stdout.strip()

    version = run("--version")
    require(re.fullmatch(r"hemtt \S+", version), f"unexpected HEMTT version output: {version}")
    for pbo in pbos:
        path = addon_dir / Path(pbo).name
        output = run("utils", "verify", "--no-color", path, key)
        lines = output.splitlines()
        require(lines[-1:] == ["Verified!"] and "  - Version: V3" in lines,
                f"HEMTT did not confirm a V3 signature for {path}:\n{output}")
        # HEMTT 1.24 can print Verified! and exit zero despite a corrupt PBO checksum trailer.
        hashes = re.findall(r"^  - (Stored|Actual) SHA1 Hash: +([0-9a-f]{40})$", output, re.M)
        require(len(hashes) == 2 and hashes[0][0] == "Stored" and hashes[1][0] == "Actual" and
                hashes[0][1] == hashes[1][1] and not re.search(r"^\s*(?:WARN\b|Verification Warning:)", output, re.M),
                f"HEMTT reported a warning or invalid stored PBO checksum for {path}:\n{output}")
        require(f"      - prefix: {prefixes[pbo]}" in lines, f"unexpected PBO prefix: {path}")
        for prop, value in (properties or {}).items():
            require(f"      - {prop}: {value}" in lines, f"unexpected PBO {prop} (expected {value}): {path}")
    return {"method": "HEMTT utils verify (V3)", "version": version, "verifier_sha256": fingerprint(hemtt)["sha256"]}


def copy_outputs(outputs, root):
    for dest, (source, record, executable) in sorted(outputs.items()):
        target = root / dest
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as file:
            require(fingerprint(source, file) == record, f"source changed since preflight: {source}")
        target.chmod(0o700 if executable else 0o600)


def pin_addons(args):
    require_source_commit(args.source_commit)
    require(re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", args.tre_version), "expected the four-part TRE version")
    records, pbos, _, key = client_files(args.client, addons_only=True, rr_only=True)
    require_checkout_addons(pbos, args.source_commit)
    outputs = {Path(name): (args.client / name, record, False) for name, record in records.items()}
    with tempfile.TemporaryDirectory(prefix="tre-rr-addon-check-", dir=SCRATCH) as work:
        root = Path(work)
        copy_outputs(outputs, root)
        verification = hemtt_check(args.hemtt, root, root / "addons", pbos, root / key, tre_prefixes(pbos),
                                   properties={"git": args.source_commit, "version": args.tre_version})
    return {"schema": SCHEMA, "mode": "signed-addons-only", "profile": PROFILE, "scope": "local-only", "playable": False,
            "runtime_evidence": "not-verified", "extension_audit": "not-performed", "source_commit": args.source_commit,
            "tre_version": args.tre_version, "addon_signature_verification": verification,
            "tree_sha256": hashlib.sha256(canonical(records)).hexdigest(), "files": records}


def package(args):
    outputs, manifest, pbos, key = plan(args.pins)
    fixture = manifest["mode"] == "fixture"
    require(not fixture or args.hemtt is None, "fixture mode does not invoke HEMTT")
    require(fixture or args.hemtt is not None, "candidate mode requires --hemtt for cryptographic verification")
    # Use a private scratch snapshot for verification, not the operator's source or game tree.
    root = Path(tempfile.mkdtemp(prefix=f"tre-rr-{manifest['mode']}-", dir=SCRATCH))
    complete = False
    try:
        if args.command == "assemble":
            copy_outputs(outputs, root)
        elif not fixture:
            copy_outputs({dest: item for dest, item in outputs.items()
                          if dest.parts[0] == "server" or (dest.parent == CLIENT and dest.name in REQUIRED_DLLS)}, root)
        if fixture:
            manifest["addon_signature_verification"] = "skipped-synthetic-fixture"
        else:
            with tempfile.TemporaryDirectory(prefix="verify-", dir=root) as work:
                manifest["addon_signature_verification"] = hemtt_check(
                    args.hemtt, Path(work), root / SERVER_ADDONS, pbos, root / SERVER_KEYS / Path(key).name,
                    tre_prefixes(pbos), properties={"git": manifest["source_commit"], "version": manifest["tre_version"]})
            manifest["client_extension_audit"] = audit_extensions(
                root / CLIENT, shutil.which("llvm-readobj"), rr_only=True, source_commit=manifest["source_commit"])
        if args.command == "assemble":
            path = root / MANIFEST
            path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
            digest = fingerprint(path)["sha256"]
            complete = True
    finally:
        if not complete:
            shutil.rmtree(root)
    label = "SYNTHETIC FIXTURE" if fixture else "LOCAL CANDIDATE"
    print(f"{label}: artifact {args.command} passed; runtime not verified, not marked playable")
    if complete:
        print(f"Bundle: {root}\nManifest SHA-256: {digest}")


def verify_bundle(root, expected):
    require_pin(expected, "manifest SHA-256")
    with open_file(root / MANIFEST) as source:
        raw = source.read()
    require(hashlib.sha256(raw).hexdigest() == expected, "manifest SHA-256 mismatch")
    manifest = json.loads(raw, object_pairs_hook=unique_object)
    require(isinstance(manifest, dict) and manifest.get("schema") == SCHEMA and manifest.get("profile") == PROFILE and
            manifest.get("mode") in ("fixture", "candidate") and manifest.get("scope") == "local-only" and
            manifest.get("playable") is False and manifest.get("runtime_evidence") == "not-verified",
            "not an unverified local RR bundle manifest")
    files = manifest.get("files")
    require(isinstance(files, dict) and files, "manifest has no payload records")
    paths = scan_tree(root)
    require(paths.keys() == files.keys() | {MANIFEST}, "bundle has missing or unexpected files")
    for name, record in files.items():
        mode = paths[name].stat().st_mode
        actual = {**fingerprint(paths[name]), "executable": bool(mode & stat.S_IXUSR)}
        require(actual == record, f"bundle file differs from manifest: {name}")
    mode = "SYNTHETIC FIXTURE" if manifest["mode"] == "fixture" else "LOCAL CANDIDATE"
    print(f"{mode}: matches pinned manifest; runtime not verified, not marked playable")


def inspect_local(args):
    steam = args.steam_root
    apps = steam / "steamapps"
    arma = apps / "common/Arma 3"
    workshop = apps / "workshop/content/107410"
    probes = [
        ("Arma 3 x64", arma / "arma3_x64.exe", Path.is_file, True),
        ("CBA A3 addons", workshop / "450814997/addons", Path.is_dir, True),
        ("ACE3 addons", workshop / "463939057/addons", Path.is_dir, False),
        ("Arma 3 Proton prefix (not opened)", apps / "compatdata/107410/pfx", Path.is_dir, False),
        ("Steam Arma dedicated-server app manifest", apps / "appmanifest_233780.acf", Path.is_file, False),
    ]
    for label, path in (("Proton launcher", args.proton),
                        ("Proton wineserver", args.proton.parent / "files/bin/wineserver"),
                        ("Steam Linux Runtime launcher", args.steam_runtime)):
        probes.append((label, path, lambda p: p.is_file() and os.access(p, os.X_OK), True))
    missing = False
    for label, path, probe, required in probes:
        present = probe(path)
        missing |= required and not present
        print(f"{'FOUND' if present else 'MISSING'}{' (optional)' if not required else ''}: {label}: {path}")
    print("File inventory only; no launch, runtime compatibility, or two-client readiness check performed.")
    return 1 if missing else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    hash_command = commands.add_parser("hash-client", help=f"fingerprint an extracted {PROFILE} HEMTT client tree")
    hash_command.add_argument("client", type=Path)
    addons = commands.add_parser("pin-addons", help="verify and fingerprint signed addons only (not a DLL or candidate check)")
    addons.add_argument("client", type=Path, help="HEMTT release directory with addons/ and keys/")
    addons.add_argument("--hemtt", type=Path, required=True)
    addons.add_argument("--source-commit", required=True)
    addons.add_argument("--tre-version", required=True)
    extensions = commands.add_parser("audit-extensions", help="inspect required x64 PE exports/imports without loading DLLs")
    extensions.add_argument("client", type=Path, help="directory holding the DLLs to audit")
    extensions.add_argument("--transport-only", action="store_true", help="inspect only tre_arma_x64.dll, not the full client")
    extensions.add_argument("--source-commit", help="also require the RR build marker for this full TRE Git SHA")
    for command in ("preflight", "assemble"):
        sub = commands.add_parser(command)
        sub.add_argument("pins", type=Path)
        sub.add_argument("--hemtt", type=Path, help="trusted local HEMTT for candidate signature verification")
    verify = commands.add_parser("verify", help="check a bundle against the recorded manifest hash")
    verify.add_argument("bundle", type=Path)
    verify.add_argument("--manifest-sha256", required=True)
    local = commands.add_parser("inspect-local", help="read-only file inventory for an explicit Proton selection")
    local.add_argument("--steam-root", type=Path, required=True, help="Steam library containing Arma and its mods")
    local.add_argument("--proton", type=Path, required=True)
    local.add_argument("--steam-runtime", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.command == "hash-client":
            records, *_ = client_files(args.client, rr_only=True)
            print(hashlib.sha256(canonical(records)).hexdigest())
        elif args.command == "pin-addons":
            print(json.dumps(pin_addons(args), indent=2, sort_keys=True))
        elif args.command == "audit-extensions":
            result = audit_extensions(args.client, shutil.which("llvm-readobj"), transport_only=args.transport_only,
                                      rr_only=True, source_commit=args.source_commit)
            print(json.dumps({"scope": "static PE audit only", "runtime_evidence": "not-verified", "files": result},
                             indent=2, sort_keys=True))
        elif args.command == "inspect-local":
            return inspect_local(args)
        elif args.command == "verify":
            verify_bundle(args.bundle, args.manifest_sha256)
        else:
            package(args)
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        print(f"BLOCKED: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
