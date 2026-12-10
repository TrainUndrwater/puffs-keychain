#!/usr/bin/env python3
"""Prepare the product photos for guide.html (needs Pillow; run once).

Save these three originals (right-click > Save Image As) into one folder:
  board-front.jpg  https://www.waveshare.com/img/devkit/ESP32-S3-Touch-AMOLED-1.75/ESP32-S3-Touch-AMOLED-1.75-B-2.jpg
  board-angle.jpg  https://www.waveshare.com/img/devkit/ESP32-S3-Touch-AMOLED-1.75/ESP32-S3-Touch-AMOLED-1.75-B-4.jpg
  battery.jpg      https://m.media-amazon.com/images/I/71IvkJGvYbL._AC_SL600_.jpg

    python3 tools/prep_product_photos.py FOLDER

writes docs/guide-images/device-front.webp (square crop, glass painted black so the
page can show the pal there), device-angle.webp and battery.webp.
Photos: Waveshare and the EEMB Amazon listing; removed on request.
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parents[1] / "docs" / "guide-images"
src = Path(sys.argv[1])

im = Image.open(src / "board-front.jpg").convert("RGB")           # 1600 x 1200
ImageDraw.Draw(im).ellipse((797.5 - 360, 595.5 - 360, 797.5 + 360, 595.5 + 360), fill=(0, 0, 0))
im.crop((348, 150, 1252, 1054)).resize((880, 880), Image.LANCZOS).save(OUT / "device-front.webp", quality=85)

im = Image.open(src / "board-angle.jpg").convert("RGB")
w, h = im.size
im.crop((int(w * .17), int(h * .12), int(w * .83), int(h * .88))).resize((800, 920 * 800 // 1056), Image.LANCZOS) \
  .save(OUT / "device-angle.webp", quality=85)

Image.open(src / "battery.jpg").convert("RGB").save(OUT / "battery.webp", quality=85)
for n in ("device-front.webp", "device-angle.webp", "battery.webp"):
    print(n, (OUT / n).stat().st_size // 1024, "KB")
