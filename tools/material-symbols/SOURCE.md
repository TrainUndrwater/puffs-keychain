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

## Voice notes' player

Same family and licence, from the npm package @material-symbols/svg-400 0.51.0 (rounded/<name>.svg; play_arrow and
pause are the -fill files). tools/make_note_icons.py checks these hashes and writes firmware/main/note_icons.c.

| File | sha256 |
|---|---|
| play_arrow.svg | 030e9c1d75421ff0ee11a3ff933808734b46753ae8c71fccf43fcc1703e53cf7 |
| pause.svg | c7e3775b44fd2a1680aa8e9a7135824592ebdc7c0f9194fa230aa513a27004bd |
| replay.svg | 8fa765c1381f3cbee473db90338affeae84d5ee0a75cc4fad9a681d613184b60 |
| check.svg | 2f7c9eb41873c85f3fce5233ed88e2cefc7b54d97b22653aeef6f711c3a0f9c8 |
