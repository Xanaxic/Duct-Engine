# Editor Startup Bootstrap Loose Bundle

This directory is the physical bootstrap loose bundle used before VFS/cook mounting. It is contract-valid provisional artwork supplied for the S1 product-loading batch; the canonical master can be replaced later without changing startup code or layout.

Only repo-run availability is closed. Install/package staging is not implemented in this repository and must not be claimed by downstream packaging work.

## Background provenance

- Original logical file: `download1.jpg` (2752 x 1536, SHA-256 `ecc6826aa1eb213d0a91320edfef6e936aba008faab2ebe1872bfcec0b2a988e`). The repository copy lives at `resources/source/design/startup/download1.jpg`.
- Rights basis: Provided by the Duct Engine project owner for product startup use in this task on 2026-07-22.
- Master import: Center-crop the original by 16 px left/right and 3 px top/bottom to 2720 x 1530, then resize to 3200 x 1800 with Pillow 12.1.1 LANCZOS (reducing_gap=3.0).
- Color management: The original JPEG carried no ICC profile; its existing RGB values were assigned the standard Pillow sRGB display profile without a color-value transform.
- Replacement policy: Replace only the checked-in 3200 x 1800 master with the final clean plate, preserve the fixed visual slots, and rerun the generator and checker; no startup code path or asset name changes are required.

## Checked-in image contract

| Role | File | Pixels | Color | SHA-256 |
|---|---|---:|---|---|
| Canonical master | `editor_startup_background_master.png` | 3200 x 1800 | sRGB ICC | `6887ff1407e105d4a3634f7106170e52c1e5693db2d9c8ef9b1048fe25df0176` |
| 100% runtime tier | `editor_startup_background_1x.jpg` | 800 x 450 | sRGB ICC | `da4f98b2ed12ab656df2b3cc5eb230c5bc99366eca07da6ab0af0157edc6764e` |
| 200% runtime tier | `editor_startup_background_2x.jpg` | 1600 x 900 | sRGB ICC | `36b25c9669faa0778fd8a027369c40d41019ffb47564811871f51330cf67ee46` |
| 400% runtime tier | `editor_startup_background_4x.jpg` | 3200 x 1800 | sRGB ICC | `8def849b1cf46ab6977a1de4c87df0731140145e94c748a8fad8bff810d233bd` |

All background files are opaque exact 16:9 images. The JPEG tiers are generated from the master with Pillow 12.1.1, LANCZOS resampling, quality 95, 4:4:4 chroma (`subsampling=0`), non-progressive output, and the master's embedded sRGB profile.

## Private startup fonts

These copies are deliberately independent from `resources/engine/ui/` so future Editor UI replacement cannot remove startup presentation dependencies.

| Role | Font | Font SHA-256 | License | License SHA-256 |
|---|---|---|---|---|
| mono | `JetBrainsMono-Regular.ttf` | `e6fd0d7e91550b3ed2b735d4312474362c4716edc4fc0577a0f61ed782d5aed1` | `JetBrainsMono-OFL.txt` | `c1ab7c666206842a02b35b30770dac0d7a10156ed401c9defc3f02a754d89e90` |
| subject | `Inter-Regular.ttf` | `40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82` | `Inter-LICENSE.txt` | `262481e844521b326f5ecd053e59b98c8b2da78c8ee1bdbb6e8174305e54935a` |

Both font binaries are byte-identical copies of the source files under `resources/source/ui/fonts/`. Their checked-in SIL Open Font License 1.1 texts use canonical UTF-8 LF bytes so manifest hashes are checkout-platform independent.

## Regeneration and validation

```powershell
python tools/startup_assets/build_editor_startup_assets.py --repo-root .
python tools/startup_assets/check_editor_startup_assets.py --repo-root .
python -m pytest tools/tests/test_editor_startup_assets.py -q -rs
```

The builder requires the exact Pillow version recorded in `editor_startup_assets.json`. The checker intentionally uses only the Python standard library so the asset gate runs in the default CI tools environment.

The eight builder tests require Pillow 12.1.1 installed locally. CI skips those tests when Pillow is absent; run the pytest command above for local validation.
