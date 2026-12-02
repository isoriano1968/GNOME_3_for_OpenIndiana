#!/usr/bin/env python3
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# Copyright 2026 isoriano1968
#
"""mk-volumeicon.py [--plate] LOGO.png OUT.icns [PREVIEW.png]

The Mac boot picker (Option at power-on) shows a volume with the icon in
.VolumeIcon.icns at the root of the FAT/HFS volume that holds
EFI/BOOT/BOOTX64.EFI.  This makes that icon from OpenIndiana's own logo
(boot/openindiana.png of system/boot/loader, the loader branding of OI's
illumos-gate component, or OI's "oi" mark): by default the logo alone,
trimmed and centred on a transparent background, as Apple's own volume
icons are; --plate puts it on a light rounded plate instead.

Entries (the set Apple's firmware and macOS read; Ubuntu's icon has the
same plus it32):
  is32 + s8mk   16x16  ARGB as RLE RGB + 8-bit mask
  il32 + l8mk   32x32
  it32 + t8mk  128x128
  ic07         128x128 PNG
  ic08         256x256 PNG
  ic09         512x512 PNG
Needs Pillow.
"""
import io
import struct
import sys

from PIL import Image, ImageDraw


def plate(logo, size):
	"""The logo on a rounded light plate, size x size, RGBA."""
	ss = 4                      # supersample the plate's edge
	big = size * ss
	img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
	d = ImageDraw.Draw(img)
	m = big // 32
	d.rounded_rectangle((m, m, big - 1 - m, big - 1 - m),
	    radius=big // 6, fill=(245, 245, 247, 255),
	    outline=(200, 200, 205, 255), width=max(1, big // 128))
	img = img.resize((size, size), Image.LANCZOS)
	w = int(size * 0.86)
	h = max(1, round(logo.height * w / logo.width))
	l = logo.resize((w, h), Image.LANCZOS)
	img.alpha_composite(l, ((size - w) // 2, (size - h) // 2))
	return img


def plain(logo, size):
	"""The logo alone, fitted into size x size, transparent background."""
	img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
	f = 0.92 * size / max(logo.width, logo.height)
	w = max(1, round(logo.width * f))
	h = max(1, round(logo.height * f))
	l = logo.resize((w, h), Image.LANCZOS)
	img.alpha_composite(l, ((size - w) // 2, (size - h) // 2))
	return img


def rle(chan):
	"""Apple's icns RLE of one 8-bit channel."""
	out = bytearray()
	i, n = 0, len(chan)
	while i < n:
		run = 1
		while i + run < n and run < 130 and chan[i + run] == chan[i]:
			run += 1
		if run >= 3:
			out += bytes((0x80 + run - 3, chan[i]))
			i += run
			continue
		j = i
		lit = bytearray()
		while j < n and len(lit) < 128:
			if (j + 2 < n and chan[j] == chan[j + 1] == chan[j + 2]):
				break
			lit.append(chan[j])
			j += 1
		out += bytes((len(lit) - 1,)) + lit
		i = j
	return bytes(out)


def rgb_rle(img, pad):
	r, g, b, _ = img.split()
	return pad + b"".join(rle(c.tobytes()) for c in (r, g, b))


def png(img):
	buf = io.BytesIO()
	img.save(buf, "PNG", optimize=True)
	return buf.getvalue()


def entry(t, data):
	return t + struct.pack(">I", len(data) + 8) + data


def main():
	args = sys.argv[1:]
	draw = plain
	if args and args[0] == "--plate":
		draw = plate
		args = args[1:]
	if len(args) not in (2, 3):
		sys.exit(__doc__)
	logo = Image.open(args[0]).convert("RGBA")
	logo = logo.crop(logo.getbbox())
	icon = {s: draw(logo, s) for s in (16, 32, 128, 256, 512)}
	ents = [
	    entry(b"is32", rgb_rle(icon[16], b"")),
	    entry(b"s8mk", icon[16].getchannel("A").tobytes()),
	    entry(b"il32", rgb_rle(icon[32], b"")),
	    entry(b"l8mk", icon[32].getchannel("A").tobytes()),
	    entry(b"it32", rgb_rle(icon[128], b"\0\0\0\0")),
	    entry(b"t8mk", icon[128].getchannel("A").tobytes()),
	    entry(b"ic07", png(icon[128])),
	    entry(b"ic08", png(icon[256])),
	    entry(b"ic09", png(icon[512])),
	]
	body = b"".join(ents)
	with open(args[1], "wb") as f:
		f.write(b"icns" + struct.pack(">I", len(body) + 8) + body)
	if len(args) == 3:
		icon[512].save(args[2])


if __name__ == "__main__":
	main()
