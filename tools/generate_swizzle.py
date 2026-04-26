#!/usr/bin/env python3
"""Generate swizzle free functions for float2/3/4."""

import itertools

CHARS = {2: 'xy', 3: 'xyz', 4: 'xyzw'}
RETURN_TYPES = {2: 'float2', 3: 'float3', 4: 'float4'}
INPUT_TYPES = {2: 'float2', 3: 'float3', 4: 'float4'}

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

def main():
    for in_dim in [2, 3, 4]:
        funcs = []
        for out_dim in [2, 3, 4]:
            funcs.extend(generate_swizzle_functions(in_dim, out_dim))
        out_name = f'tools/swizzle_float{in_dim}_gen.inl'
        with open(out_name, 'w') as f:
            f.write(f'// Auto-generated — {len(funcs)} swizzle functions for float{in_dim}\n')
            for func in funcs:
                f.write(func + '\n')
        print(f'  {out_name}: {len(funcs)} functions')

if __name__ == '__main__':
    print('Generating swizzle code...')
    main()
    print('Done.')
