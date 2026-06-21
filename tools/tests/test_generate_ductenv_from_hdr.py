from array import array
import importlib.util
from pathlib import Path
import struct


def load_generator_module():
    script = Path(__file__).resolve().parents[1] / "generate_ductenv_from_hdr.py"
    spec = importlib.util.spec_from_file_location("generate_ductenv_from_hdr", script)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def face_with_value(value: float) -> array:
    pixels = array("f")
    for _ in range(4):
        pixels.extend([value, value + 0.25, value + 0.5])
    return pixels


def texels(blob: bytes):
    pixel = struct.Struct("<eeee")
    return [pixel.unpack_from(blob, offset) for offset in range(0, len(blob), pixel.size)]


def test_pack_mipped_faces_is_face_major():
    generator = load_generator_module()
    faces = [face_with_value(float(face_index + 1)) for face_index in range(6)]

    blob = generator.pack_mipped_faces(faces, 2, 2)
    decoded = texels(blob)

    assert len(decoded) == 30
    assert decoded[0][0] == 1.0
    assert decoded[3][0] == 1.0
    assert decoded[4][0] == 1.0
    assert decoded[5][0] == 2.0
