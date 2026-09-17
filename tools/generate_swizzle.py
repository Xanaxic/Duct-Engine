#!/usr/bin/env python3
"""Generate swizzle free functions for float2/3/4."""

import argparse
import itertools
import sys
from pathlib import Path

CHARS = {2: 'xy', 3: 'xyz', 4: 'xyzw'}
RETURN_TYPES = {2: 'float2', 3: 'float3', 4: 'float4'}
INPUT_TYPES = {2: 'float2', 3: 'float3', 4: 'float4'}

DIMENSIONS = (2, 3, 4)


def generate_swizzle_functions(in_dim, out_dim):
    chars = CHARS[in_dim]  # Only chars that this vector has
    ret = RETURN_TYPES[out_dim]
    in_type = INPUT_TYPES[in_dim]
    funcs = []
    for p in itertools.product(chars, repeat=out_dim):
        name = ''.join(p)
        args = ', '.join(f'v.{c}' for c in p)
        funcs.append(
            f'[[nodiscard]] constexpr {ret} {name}({in_type} v) '
            f'{{ return {{{args}}}; }}'
        )
    return funcs


def render_swizzle_file(in_dim):
    funcs = []
    for out_dim in DIMENSIONS:
        funcs.extend(generate_swizzle_functions(in_dim, out_dim))
    lines = [f'// Auto-generated — {len(funcs)} swizzle functions for float{in_dim}']
    lines.extend(funcs)
    return '\n'.join(lines) + '\n'


def output_path(in_dim):
    return Path(__file__).resolve().parent / f'swizzle_float{in_dim}_gen.inl'


def write_swizzle_file(in_dim):
    content = render_swizzle_file(in_dim)
    output_path(in_dim).write_text(content, encoding='utf-8')
    print(f'  tools/swizzle_float{in_dim}_gen.inl: {len(content.splitlines()) - 1} functions')


def check_swizzle_file(in_dim):
    path = output_path(in_dim)
    if not path.is_file():
        print(f'ERROR: {path}: generated file is missing')
        return False

    expected = render_swizzle_file(in_dim)
    actual = path.read_text(encoding='utf-8').replace('\r\n', '\n')
    if actual == expected:
        print(f'  tools/swizzle_float{in_dim}_gen.inl: up to date')
        return True

    expected_lines = expected.splitlines()
    actual_lines = actual.splitlines()
    for index in range(max(len(expected_lines), len(actual_lines))):
        expected_line = expected_lines[index] if index < len(expected_lines) else '<missing line>'
        actual_line = actual_lines[index] if index < len(actual_lines) else '<missing line>'
        if expected_line != actual_line:
            print(f'ERROR: {path}:{index + 1}: differs from regenerated output')
            print(f'  expected: {expected_line}')
            print(f'  actual:   {actual_line}')
            return False

    print(f'ERROR: {path}: differs from regenerated output')
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true',
                        help='verify the committed generated files without writing them')
    args = parser.parse_args()

    if args.check:
        print('Checking swizzle code...')
        if all([check_swizzle_file(in_dim) for in_dim in DIMENSIONS]):
            print('Done.')
            return 0
        return 1

    print('Generating swizzle code...')
    for in_dim in DIMENSIONS:
        write_swizzle_file(in_dim)
    print('Done.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
