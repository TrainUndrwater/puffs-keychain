# Oswald (the UI v2 face clock)

- File: firmware/fonts/Oswald-wght.ttf (variable, wght 200-700), sha256 5b38c246e255a12f5712d640d56bcced0472466fc68983d2d0410ec0457c2817
- Licence: SIL Open Font License 1.1 (Oswald-OFL.txt, copied from firmware/fonts/OFL-Oswald.txt)
- Use: firmware/main/oswald_180_clock.c, digits and colon at 180 px, 4 bpp, instanced at wght 500 by
  tools/make_clock_font.py (Pillow/FreeType; no new download). Was lv_font_conv at the default wght 400.
