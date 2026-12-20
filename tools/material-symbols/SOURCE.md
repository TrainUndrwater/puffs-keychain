# Material Symbols (Rounded, filled), for Voice chat (beta)'s and home's glyphs

Owner, 19 Dec 2026 11:32 AM: the mic looked pixelated, "Do we use an icon library or something? ...
you figure it out". These are Google's Material Symbols, Apache License 2.0
(docs/licenses/MaterialSymbols-Apache-2.0.txt), from the official repository, pinned:

- Repository: https://github.com/google/material-design-icons
- Commit: 10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7
- Paths: symbols/web/<name>/materialsymbolsrounded/<name>_fill1_24px.svg

| File | sha256 |
|---|---|
| mic.svg | 35668638b23e0e8f673968ae1c563d9d0018cfdd1a0fbf0443bdc0ead485d857 |
| arrow_upward.svg | 28f6a3032188778a7760394d22a91b0b85aa20395c7da20e091f36b51dc5d8b5 |
| keyboard_arrow_down.svg | 6539a5949b9a64b83f13f23e95c21f25715f140f7eac8c70f4560dc96fd6836e |
| music_note.svg (drawn here, 19 Dec: a music note in the same 960-unit grid and rounded style; nothing downloaded) | c5ea199ec6b0b02300f854a39ca0005e0be0256b51d35a0080b02f37fb20c850 |
| LICENSE (as docs/licenses/MaterialSymbols-Apache-2.0.txt) | 58d1e17ffe5109a7ae296caafcadfdbe6a7d176f0bc4ab01e12a689b0499d8bd |

tools/make_vc_icons.py checks these hashes, then rasterizes each to an 8-bit alpha mask at the exact
size it's drawn (firmware/main/vc_icons.c). Nothing is scaled on the keychain.
