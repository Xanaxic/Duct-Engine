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


def fetch_samples(manifest_path: pathlib.Path, output: pathlib.Path) -> None:
    manifest_bytes = manifest_path.read_bytes()
    manifest = json.loads(manifest_bytes)
    repository = manifest["repository"]
    commit = manifest["commit"]
    samples = manifest["samples"] + manifest.get("fixtures", [])
    stamp = output / ".stamp"
    stamp_content = f"{commit}\n{hashlib.sha256(manifest_bytes).hexdigest()}\n"
    files = [file for sample in samples for file in sample["files"]]
    if (
        stamp.is_file()
        and stamp.read_text(encoding="utf-8") == stamp_content
        and all(
            (output / file["path"]).is_file()
            and sha256_file(output / file["path"]).lower() == file["sha256"].lower()
            for file in files
        )
    ):
        print(f"glTF samples cache hit: {output}", flush=True)
        return

    output.mkdir(parents=True, exist_ok=True)
    stamp.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(prefix="duct_gltf_samples_", dir=output) as tmp:
        temporary = pathlib.Path(tmp) / "download"
        for file in files:
            path = file["path"]
            url = f"https://raw.githubusercontent.com/{repository}/{commit}/{path}"
            print(f"fetching {path}", flush=True)
            urllib.request.urlretrieve(url, temporary)
            actual = sha256_file(temporary)
            if actual.lower() != file["sha256"].lower():
                raise ValueError(
                    f"sha256 mismatch for {path}: expected {file['sha256']}, got {actual}"
                )
            destination = output / path
            destination.parent.mkdir(parents=True, exist_ok=True)
            temporary.replace(destination)
    stamp.write_text(stamp_content, encoding="utf-8")
    print(f"fetched {len(files)} verified files: {output}", flush=True)


def main() -> int:
    args = parse_args()
    try:
        fetch_samples(args.manifest, args.output)
    except (OSError, ValueError) as error:
        print(f"glTF sample fetch failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
