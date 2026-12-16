#!/usr/bin/env python3
"""Builds and signs the store's catalog, and lays out the files the device downloads.

    tools/store_publish.py [--key ~/.config/rlcd-store/online.pem] [--revoke ID@VERSION ...]
                           [--out build/store] [PACKAGE_DIR...]

Each PACKAGE_DIR holds manifest.json, app.wasm and icon.pbm, as /data/apps does
(sdk/examples/counter after tools/build_wasm.sh), and may hold store.json, what
the Store shows of the app beyond its package, each a text by language tag
with "en" required, as the manifest's name:

    {"subtitle": {...}, "description": {...}, "whats_new": {...}}   all optional

The output directory gets:

    catalog.json                  what the store offers; an app's subtitle is in it
    catalog.sig                   ECDSA P-256 over the exact bytes of catalog.json:
                                  r then s, 32 bytes each (not DER)
    <id>-<version>-<file>         each package file, named so all fit in one flat
                                  release (GitHub release assets have no folders)
    <id>-<version>-details.json   the description and what is new, when store.json
                                  has either; the catalog lists its size and SHA-256
                                  under the app's "extras"

Upload them as the assets of the release tagged "store", where the firmware looks:

    gh release upload store build/store/* --clobber

The catalog's format and limits are in main/svc/store_catalog.h; this script
reads the limits from there and from main/core/app_manifest.h, and refuses a
catalog a device would refuse, since one bad listing hides the whole store.
It does not check the rest of what wasm::readPackage checks (permissions,
the icon's format): run the package in the simulator before publishing.

The serial is the time of signing, so it only goes up; a device refuses a
catalog older than one it has accepted. A revoked version is never installed,
and a device that has it removes it. Signing runs `openssl` on this machine:
the private key stays here and is never copied into the repository or the
build container.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
DEFAULT_KEY = os.path.expanduser("~/.config/rlcd-store/online.pem")


def der_to_raw(der):
    """An ECDSA-Sig-Value (SEQUENCE of two INTEGERs) as r || s, 32 bytes each."""
    def length(at):
        first = der[at]
        if first < 0x80:
            return first, at + 1
        count = first & 0x7F
        return int.from_bytes(der[at + 1:at + 1 + count], "big"), at + 1 + count

    if der[0] != 0x30:
        raise ValueError("signature is not a DER sequence")
    _, at = length(1)
    parts = []
    for _ in range(2):
        if der[at] != 0x02:
            raise ValueError("signature part is not an integer")
        size, at = length(at + 1)
        value = int.from_bytes(der[at:at + size], "big")
        at += size
        parts.append(value.to_bytes(32, "big"))
    return b"".join(parts)


def sign(key, data):
    der = subprocess.run(["openssl", "dgst", "-sha256", "-sign", key], input=data, capture_output=True,
                         check=True).stdout
    return der_to_raw(der)


def cpp_constant(header, name):
    """The value of `inline constexpr <type> <name> = <a> [* <b>];` in a header."""
    with open(os.path.join(ROOT, header)) as f:
        match = re.search(rf"\b{name} = (\d+)(?: \* (\d+))?;", f.read())
    if match is None:
        sys.exit(f"store_publish: {name} not found in {header}")
    return int(match.group(1)) * int(match.group(2) or 1)


MANIFEST = "main/core/app_manifest.h"
CATALOG = "main/svc/store_catalog.h"
# The files of a package and the most bytes a device takes of each (kPackageFiles).
FILES = {"manifest.json": cpp_constant(MANIFEST, "kMaxAppManifestBytes"),
         "app.wasm": cpp_constant(MANIFEST, "kMaxAppModuleBytes"),
         "icon.pbm": cpp_constant(MANIFEST, "kMaxAppIconBytes")}
DETAILS = "details.json"  # kDetailsFile
# What store.json may hold: where each text goes, and its limit in bytes.
STORE_TEXTS = {"subtitle": cpp_constant(CATALOG, "kMaxSubtitleBytes"),
               "description": cpp_constant(CATALOG, "kMaxDescriptionBytes"),
               "whats_new": cpp_constant(CATALOG, "kMaxWhatsNewBytes")}
# The rules of core::validAppId, validAppVersion and readLocalized (core/app_manifest.cpp).
PART = r"[a-z0-9-]+"
VERSION = re.compile(r"(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})")
LANGUAGE_TAG = re.compile(r"[a-z]{2,3}(-[A-Za-z0-9]{1,8})*")


def check(ok, message):
    if not ok:
        sys.exit(f"store_publish: {message}")


def check_id(app_id, where):
    check(isinstance(app_id, str) and len(app_id) <= cpp_constant(MANIFEST, "kMaxAppIdLength")
          and re.fullmatch(rf"{PART}(\.{PART})+", app_id) and not app_id.rsplit(".", 1)[1].isdigit(),
          f"{where}: id {app_id!r} is not valid (core::validAppId)")


def check_version(version, where):
    check(isinstance(version, str) and VERSION.fullmatch(version),
          f"{where}: version {version!r} is not MAJOR.MINOR.PATCH")


def check_texts(texts, most, what):
    """A text map as core::readLocalized reads one: language tags to 1 to `most` bytes, with "en"."""
    check(isinstance(texts, dict) and "en" in texts
          and all(LANGUAGE_TAG.fullmatch(tag) and isinstance(text, str) and 1 <= len(text.encode()) <= most
                  for tag, text in texts.items()),
          f"{what} must map language tags to 1 to {most} bytes, with \"en\"")


def store_texts(directory):
    """The subtitle (or None) and the bytes of details.json (or None) from the package's store.json."""
    path = os.path.join(directory, "store.json")
    if not os.path.exists(path):
        return None, None
    with open(path, "rb") as f:
        texts = json.loads(f.read())
    check(isinstance(texts, dict) and set(texts) <= set(STORE_TEXTS),
          f"{path}: an object of {', '.join(STORE_TEXTS)} only")
    for key, value in texts.items():
        check_texts(value, STORE_TEXTS[key], f"{path}: {key}")
    details = {key: texts[key] for key in ("description", "whats_new") if key in texts}
    if not details:
        return texts.get("subtitle"), None
    data = json.dumps(details, ensure_ascii=False, separators=(",", ":")).encode()
    most = cpp_constant(CATALOG, "kMaxDetailsBytes")
    check(len(data) <= most, f"{path}: {DETAILS} would be {len(data)} bytes, over kMaxDetailsBytes ({most})")
    return texts.get("subtitle"), data


def uleb(data, at):
    """A LEB128 number in `data` at `at`, and where it ends."""
    value = shift = 0
    while True:
        byte = data[at]
        at += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if byte < 0x80:
            return value, at


def import_level(module):
    """The highest API level whose imports a module uses: rlcd_*_vN is level N."""
    level, at = 1, 8
    while at < len(module):
        section, at = module[at], at + 1
        size, at = uleb(module, at)
        end = at + size
        if section == 2:
            count, at = uleb(module, at)
            for _ in range(count):
                names = []
                for _ in range(2):
                    length, at = uleb(module, at)
                    names.append(module[at:at + length].decode("utf-8", "replace"))
                    at += length
                match = re.fullmatch(r"rlcd_\w+_v(\d+)", names[0])
                level = max(level, int(match.group(1)) if match else 1)
                kind, at = module[at], at + 1
                if kind == 0:
                    _, at = uleb(module, at)
                elif kind in (1, 2):
                    at += kind == 1  # a table's element type
                    flags, at = uleb(module, at)
                    _, at = uleb(module, at)
                    if flags & 1:
                        _, at = uleb(module, at)
                else:
                    at += 2  # a global's type and mutability
            return level
        at = end
    return level


def ref(data):
    """How the catalog names a file: its size and SHA-256."""
    return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def package(directory):
    """The listing of the package in `directory`, and the bytes of each file published for it."""
    files = {}
    for name, most in FILES.items():
        with open(os.path.join(directory, name), "rb") as f:
            files[name] = f.read()
        check(1 <= len(files[name]) <= most, f"{directory}: {name} is {len(files[name])} bytes, 1 to {most} allowed")
    manifest = json.loads(files["manifest.json"])
    entry = {key: manifest.get(key) for key in ("id", "version", "api", "name")}
    check_id(entry["id"], directory)
    check_version(entry["version"], directory)
    check(type(entry["api"]) is int and 1 <= entry["api"] <= cpp_constant(CATALOG, "kMaxApi"),
          f"{directory}: api {entry['api']!r} out of range")
    check_texts(entry["name"], cpp_constant(MANIFEST, "kMaxAppNameBytes"), f"{directory}: name")
    needs = import_level(files["app.wasm"])
    check(type(entry["api"]) is not int or entry["api"] >= needs,
          f"{directory}: app.wasm imports API level {needs} but the manifest says api {entry['api']}")
    routes = manifest.get("routes")
    route_max, length = cpp_constant(MANIFEST, "kMaxAppRoutes"), cpp_constant(MANIFEST, "kMaxAppRouteLength")
    check(routes is None or (entry["api"] >= 2 and isinstance(routes, dict) and len(routes) <= route_max
                             and all(re.fullmatch(rf"[a-z0-9_]{{1,{length}}}", r) and type(screen) is int
                                     and 1 <= screen <= cpp_constant(MANIFEST, "kMaxAppRouteScreen")
                                     for r, screen in routes.items())),
          f"{directory}: routes need api 2 and must map up to {route_max} names to screens (core::readAppRoutes)")
    subtitle, details = store_texts(directory)
    if subtitle is not None:
        entry["subtitle"] = subtitle
    entry["files"] = {n: ref(data) for n, data in files.items()}
    # Never under "files": firmware before extras refuses a listing without exactly three.
    if details is not None:
        entry["extras"] = {DETAILS: ref(details)}
        files = {**files, DETAILS: details}
    return entry, files


def output_name(name):
    """Whether `name` is a file this script writes."""
    return name in ("catalog.json", "catalog.sig") or any(name.endswith("-" + f) for f in [*FILES, DETAILS])


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("packages", nargs="*")
    parser.add_argument("--key", default=DEFAULT_KEY)
    parser.add_argument("--revoke", action="append", default=[], metavar="ID@VERSION")
    parser.add_argument("--out", default="build/store")
    parser.add_argument("--serial", type=int, help="default: the time now in UTC seconds")
    args = parser.parse_args()

    packages = sorted((package(d) for d in args.packages), key=lambda p: p[0]["id"])
    apps = [entry for entry, _ in packages]
    ids = [a["id"] for a in apps]
    check(len(ids) == len(set(ids)), "an id is given twice")
    check(len(apps) <= cpp_constant(CATALOG, "kMaxCatalogApps"), "too many apps")
    revoked = []
    for item in args.revoke:
        app_id, _, version = item.partition("@")
        check_id(app_id, f"--revoke {item}")
        check_version(version, f"--revoke {item}")
        revoked.append({"id": app_id, "version": version})
    check(len(revoked) <= cpp_constant(CATALOG, "kMaxRevoked"), "too many revoked versions")
    serial = int(time.time()) if args.serial is None else args.serial
    check(0 < serial < 2**53, "the serial must be positive and below 2^53 (a JSON number the device reads exactly)")
    catalog = {"format": 1, "serial": serial, "revoked": revoked, "apps": apps}
    text = json.dumps(catalog, ensure_ascii=False, separators=(",", ":")).encode()
    check(len(text) <= cpp_constant(CATALOG, "kMaxCatalogBytes"), f"the catalog is {len(text)} bytes, over kMaxCatalogBytes")
    signature = sign(args.key, text)  # before anything is written: no catalog.json goes out unsigned

    os.makedirs(args.out, exist_ok=True)
    present = os.listdir(args.out)
    others = [name for name in present if not output_name(name) or not os.path.isfile(os.path.join(args.out, name))]
    check(not others, f"{args.out} holds files this script did not write ({', '.join(sorted(others)[:3])}); give an empty --out")
    for old in present:
        os.remove(os.path.join(args.out, old))
    for entry, files in packages:
        for name, data in files.items():
            with open(os.path.join(args.out, f"{entry['id']}-{entry['version']}-{name}"), "wb") as f:
                f.write(data)
    with open(os.path.join(args.out, "catalog.sig"), "wb") as f:
        f.write(signature)
    with open(os.path.join(args.out, "catalog.json"), "wb") as f:
        f.write(text)
    print(f"store_publish: serial {serial}, {len(apps)} apps, {len(revoked)} revoked, in {args.out}")


if __name__ == "__main__":
    main()
