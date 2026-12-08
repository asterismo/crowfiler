#!/usr/bin/env python3
# make_icons.py - genera el ícono de CrowFiler (pixel art) en todos los tamaños.
#
# Un cuervo negro con una carpeta amarilla en el pico. Es provisorio: la
# familia de íconos se va a rediseñar toda junta en estilo GNUstep.
#
# El dibujo está acá abajo como texto: cada letra es un color de la paleta
# y "." es transparente. Es un dibujo de 16x16 que se agranda sin suavizar
# (x2, x3, x4…) para los demás tamaños; en 22 y 24 px va centrado con margen.
#
# Uso (desde la raíz del proyecto):  make icons
#                               o:  python3 data/icons/make_icons.py
# Solo usa la biblioteca estándar de Python (no hace falta Pillow).
#
# Copyright (C) 2026 Sculptor Astro Soft. Logo: CC BY-SA 4.0
import os
import struct
import zlib

PAL = {
    "o": "#1e2430",  # contorno (el mismo de LynxView y RhinoChat)
    "k": "#0c0e14",  # pupilas
    "b": "#343c4e",  # plumas
    "s": "#5d6880",  # brillo de las plumas
    "w": "#ffffff",  # brillo del ojo
    "p": "#f2a0b4",  # cachetes
    "g": "#9aa6bc",  # pico
    "G": "#5d6880",  # pico, sombra
    "y": "#ffc93c",  # carpeta
    "Y": "#ff9f1c",  # carpeta, pestaña y borde (naranja de la familia)
    "T": "#d97b0c",  # carpeta, base
}

# 16x16
R16 = [
"................",
"......o..o......",
".....oboobo.....",
"...oobbbbbboo...",
"..obsbbbbbbbbo..",
".obsbbbbbbbbbbo.",
".obwkbbbbbbkwbo.",
".obkkbbbbbbkkbo.",
".opbbbbbbbbbbpo.",
".obbbbogggobbbo.",
"..obbbogGGooooo.",
"..obboyogGoyyyo.",
"...ooyyyooyyyyyo",
"....oYyyyyyyyyyo",
"....oYyyyyyyyyyo",
"....oTTTTTTTTTTo",
]


def rgb(c):
    return tuple(int(c[i:i + 2], 16) for i in (1, 3, 5))


def write_png(rows, scale, path):
    n = len(rows[0])
    raw = bytearray()
    for r in rows:
        line = bytearray()
        for ch in r:
            px = (0, 0, 0, 0) if ch == "." else rgb(PAL[ch]) + (255,)
            line += bytes(px) * scale
        for _ in range(scale):
            raw += b"\0" + line

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)

    data = (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", n * scale, len(rows) * scale,
                                       8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
            chunk(b"IEND", b""))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def write_svg(rows, path):
    n = len(rows)
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           '<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" '
           'viewBox="0 0 %d %d" shape-rendering="crispEdges">' % (n, n),
           '<!-- CrowFiler (pixel art %dx%d): logo original (Sculptor Astro Soft), '
           'CC BY-SA 4.0 -->' % (n, n)]
    for y, r in enumerate(rows):
        x = 0
        while x < n:            # junta los píxeles iguales seguidos
            ch, x0 = r[x], x
            while x < n and r[x] == ch:
                x += 1
            if ch != ".":
                out.append('<rect x="%d" y="%d" width="%d" height="1" fill="%s"/>'
                           % (x0, y, x - x0, PAL[ch]))
    out.append("</svg>")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    base = os.path.join(os.path.dirname(os.path.abspath(__file__)), "hicolor")
    r16 = R16
    for r in r16:
        assert len(r) == 16 and len(r16) == 16, r
    for size, scale in ((16, 1), (32, 2), (48, 3), (64, 4), (128, 8), (256, 16)):
        write_png(r16, scale,
                  os.path.join(base, "%dx%d" % (size, size), "apps", "crowfiler.png"))
    for size in (22, 24):       # el de 16 centrado, sin deformar píxeles
        pad = (size - 16) // 2
        rows = (["." * size] * pad + ["." * pad + r + "." * (size - 16 - pad) for r in r16]
                + ["." * size] * (size - 16 - pad))
        write_png(rows, 1, os.path.join(base, "%dx%d" % (size, size), "apps", "crowfiler.png"))
    write_svg(r16, os.path.join(base, "scalable", "apps", "crowfiler.svg"))
    print("Íconos generados en", base)
