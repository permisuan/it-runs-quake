#!/usr/bin/env python3
"""Relabel a game's menu frames, in place, using the card's own pictures and font.
Usage: banner.py CARD TEXT FIRST LAST"""
import sys
from PIL import Image, ImageDraw, ImageFont

card, text, first, last = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
font = ImageFont.truetype(f"{card}/fonts/decker.ttf", 26)
for n in range(first, last + 1):
    path = f"{card}/bmp/{n:02d}.bmp"
    with open(path, "rb") as f:
        raw = bytearray(f.read())
    im = Image.open(path).convert("RGB")
    if im.size != (240, 320) or raw[10] != 54:
        sys.exit(f"{path}: unexpected format")
    d = ImageDraw.Draw(im)
    d.rectangle((108, 30, 232, 74), fill=(110, 0, 0), outline=(255, 160, 0), width=2)
    d.text((170, 52), text, font=font, fill=(255, 200, 60), anchor="mm")
    # Keep the original header: the stock menu is only known to read this exact layout.
    px = im.transpose(Image.FLIP_TOP_BOTTOM).tobytes("raw", "BGR")
    raw[54:54 + len(px)] = px
    with open(path, "wb") as f:
        f.write(raw)
