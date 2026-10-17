from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path

import pytest


def load_fetcher():
    path = Path(__file__).resolve().parents[2] / "tests/data/fetch_gltf_samples.py"
    spec = importlib.util.spec_from_file_location("fetch_gltf_samples", path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


@pytest.fixture
def package(tmp_path, monkeypatch):
    module = load_fetcher()
    payloads = {
        "Models/Scene/glTF/Scene.gltf": b'{"buffers": [{"uri": "Scene.bin"}]}',
        "Models/Scene/glTF/Scene.bin": b"geometry",
        "Models/Scene/glTF/color.png": b"texture",
    }
    manifest = tmp_path / "manifest.json"
    data = {
        "repository": "KhronosGroup/glTF-Sample-Assets",
        "commit": "pinned-commit",
        "samples": [{"name": "Scene", "tier": "scene", "license": "CC0-1.0",
                     "files": [{"path": p, "sha256": hashlib.sha256(b).hexdigest()}
                               for p, b in payloads.items()]}],
    }
    manifest.write_text(json.dumps(data), encoding="utf-8")
    requests = []

    def retrieve(url, filename):
        prefix = "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/pinned-commit/"
        assert url.startswith(prefix)
        requests.append(url)
        Path(filename).write_bytes(payloads[url.removeprefix(prefix)])

    monkeypatch.setattr(module.urllib.request, "urlretrieve", retrieve)
    return module, manifest, tmp_path / "assets", payloads, requests


def test_fetches_all_files_of_a_gltf_package(package):
    module, manifest, output, payloads, requests = package
    module.fetch_samples(manifest, output)
    assert len(requests) == 3
    for path, content in payloads.items():
        assert (output / path).read_bytes() == content
    assert (output / ".stamp").read_text() == (
        "pinned-commit\n" + hashlib.sha256(manifest.read_bytes()).hexdigest() + "\n"
    )


def test_hash_mismatch_fails_without_publishing_file_or_stamp(package):
    module, manifest, output, payloads, _ = package
    payloads["Models/Scene/glTF/Scene.bin"] = b"corrupted"
    with pytest.raises(ValueError, match="sha256 mismatch.*Scene.bin"):
        module.fetch_samples(manifest, output)
    assert not (output / ".stamp").exists()
    assert not (output / "Models/Scene/glTF/Scene.bin").exists()


def test_matching_stamp_skips_network(package):
    module, manifest, output, _, requests = package
    module.fetch_samples(manifest, output)
    requests.clear()
    module.fetch_samples(manifest, output)
    assert requests == []


def test_changed_manifest_invalidates_stamp(package):
    module, manifest, output, _, requests = package
    module.fetch_samples(manifest, output)
    manifest.write_text(manifest.read_text() + "\n", encoding="utf-8")
    requests.clear()
    module.fetch_samples(manifest, output)
    assert len(requests) == 3
    assert hashlib.sha256(manifest.read_bytes()).hexdigest() in (output / ".stamp").read_text()


def test_missing_file_invalidates_matching_stamp(package):
    module, manifest, output, _, requests = package
    module.fetch_samples(manifest, output)
    (output / "Models/Scene/glTF/color.png").unlink()
    requests.clear()
    module.fetch_samples(manifest, output)
    assert len(requests) == 3
    assert (output / "Models/Scene/glTF/color.png").is_file()


@pytest.mark.parametrize("path, damaged", [
    ("Models/Scene/glTF/color.png", b"edited texture"),
    ("Models/Scene/glTF/Scene.bin", b"geo"),
])
def test_changed_cached_bytes_are_reverified_before_cache_hit(package, path, damaged):
    module, manifest, output, payloads, requests = package
    module.fetch_samples(manifest, output)
    (output / path).write_bytes(damaged)
    requests.clear()
    module.fetch_samples(manifest, output)
    assert len(requests) == 3
    assert (output / path).read_bytes() == payloads[path]
