# UI Font Source Assets

These files are source UI font assets for the editor theme. Runtime copies live under
`resources/engine/ui/fonts/` so the `/engine` VFS mount can resolve them.

## Provenance

| File | Source | Version | License | SHA256 |
|---|---|---|---|---|
| `Inter-Regular.ttf` | `https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip` (`extras/ttf/Inter-Regular.ttf`) | Inter v4.1 | SIL Open Font License 1.1 (`Inter-LICENSE.txt`) | `40D692FCE188E4471E2B3CBA937BE967878F631AD3EBBBDCD587687C7EBE0C82` |
| `Inter-Medium.ttf` | `https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip` (`extras/ttf/Inter-Medium.ttf`) | Inter v4.1 | SIL Open Font License 1.1 (`Inter-LICENSE.txt`) | `97AD806F526E41546D46365BB3A393145F75B7B1568913DB74549AD8B8DBA872` |
| `Inter-SemiBold.ttf` | `https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip` (`extras/ttf/Inter-SemiBold.ttf`) | Inter v4.1 | SIL Open Font License 1.1 (`Inter-LICENSE.txt`) | `78A843FADE9D4612A5567302FB595B56976EB5FCEBF4FEA5A5912D638BAFCDE3` |
| `JetBrainsMono-Regular.ttf` | `https://raw.githubusercontent.com/JetBrains/JetBrainsMono/master/fonts/ttf/JetBrainsMono-Regular.ttf` | JetBrains Mono `master` at retrieval time | SIL Open Font License 1.1 (`JetBrainsMono-OFL.txt`) | `E6FD0D7E91550B3ED2B735D4312474362C4716EDC4FC0577A0F61ED782D5AED1` |
| `DuctImeProbe-Regular.otf` | Noto Sans CJK SC Regular at `notofonts/noto-cjk@f8d157532fbfaeda587e826d4cd5b21a49186f7c` (`Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf`, source SHA256 `2C76254F6FC379FDDFCE0A7E84FB5385BB135D3E399294F6EEB6680D0365B74B`); subset with fontTools 4.59.0 to ASCII plus `中文输入测试`, then renamed `Duct IME Probe` | certification subset, generated 2026-07-23 | SIL Open Font License 1.1 (`DuctImeProbe-OFL.txt`) | `54299D1D033354717755D117B008845C630960903CD41B9BA09104EB4EFB2019` |

Retrieved for Duct Engine Batch 3 Asset-Backed Font Registry.

`DuctImeProbe-Regular.otf` is intentionally a narrow M1 IME certification asset, not the Editor's
product CJK fallback font. Its only non-ASCII code points are the fixed probe phrase above.
