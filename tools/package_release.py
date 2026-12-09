#!/usr/bin/env python3
"""Collect a firmware build into release files.

    tools/package_release.py [--build build] [--out dist] [--notes TEXT]

Writes into the output directory:
  <name>_<version>.bin       the application image; this is what the device downloads
  <name>_<version>_usb.zip   bootloader, partition table, OTA data and application
                             with flash_args, for a first install over USB
  latest.json                the manifest Software Update reads (svc/update.h)

The download URL in the manifest points at the GitHub release tagged <version>.
"""
import argparse
import hashlib
import json
import os
import shutil
import sys
import zipfile

REPOSITORY = "ljishen/ESP32-S3-Touch-RLCD-4.2B"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--build", default="build")
    parser.add_argument("--out", default="dist")
    parser.add_argument("--notes", default="")
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY", REPOSITORY))
    args = parser.parse_args()

    with open(os.path.join(args.build, "project_description.json")) as f:
        project = json.load(f)
    with open(os.path.join(args.build, "flasher_args.json")) as f:
        flash = json.load(f)
    name, version = project["project_name"], project["project_version"]
    app = os.path.join(args.build, project["app_bin"])

    os.makedirs(args.out, exist_ok=True)
    image = f"{name}_{version}.bin"
    shutil.copyfile(app, os.path.join(args.out, image))
    with open(app, "rb") as f:
        data = f.read()

    manifest = {
        "version": version,
        "url": f"https://github.com/{args.repository}/releases/download/{version}/{image}",
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
        "notes": args.notes,
    }
    with open(os.path.join(args.out, "latest.json"), "w") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
        f.write("\n")

    # flash_args as esptool reads it with @flash_args, paths flattened into the zip.
    lines = [" ".join(flash["write_flash_args"])]
    with zipfile.ZipFile(os.path.join(args.out, f"{name}_{version}_usb.zip"), "w", zipfile.ZIP_DEFLATED) as bundle:
        for offset, path in sorted(flash["flash_files"].items(), key=lambda item: int(item[0], 16)):
            bundle.write(os.path.join(args.build, path), os.path.basename(path))
            lines.append(f"{offset} {os.path.basename(path)}")
        bundle.writestr("flash_args", "\n".join(lines) + "\n")

    print(f"{image}: {len(data)} bytes, sha256 {manifest['sha256']}")


if __name__ == "__main__":
    sys.exit(main())
