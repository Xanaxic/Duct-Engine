#!/usr/bin/env python3
"""Fetch pinned optional glTF sample assets into the build tree."""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import sys
import tempfile
import urllib.request
import zipfile


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    return parser.parse_args()


def sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    args = parse_args()
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    repository = manifest["repository"]
    commit = manifest["commit"]
    samples = manifest["samples"]

    archive_url = f"https://github.com/{repository}/archive/{commit}.zip"
    archive_prefix = f"{repository.split('/')[-1]}-{commit}/"

    args.output.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="duct_gltf_samples_", dir=args.output) as tmp:
        archive_path = pathlib.Path(tmp) / "samples.zip"
        urllib.request.urlretrieve(archive_url, archive_path)

        with zipfile.ZipFile(archive_path) as archive:
            names = set(archive.namelist())
            for sample in samples:
                source_name = archive_prefix + sample["path"]
                if source_name not in names:
                    print(f"missing sample in archive: {sample['path']}", file=sys.stderr)
                    return 1

                output_path = args.output / sample["path"]
                output_path.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(source_name) as src, output_path.open("wb") as dst:
                    dst.write(src.read())

                expected_sha256 = sample.get("sha256")
                if expected_sha256 is not None:
                    actual_sha256 = sha256_file(output_path)
                    if actual_sha256.lower() != expected_sha256.lower():
                        print(
                            f"sha256 mismatch for {sample['name']}: "
                            f"expected {expected_sha256}, got {actual_sha256}",
                            file=sys.stderr,
                        )
                        return 1

                print(f"fetched {sample['name']}: {output_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
