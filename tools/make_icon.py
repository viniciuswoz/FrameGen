"""Gera res/framegen.ico (e res/framegen.png para o README).

Uso:  python tools/make_icon.py      (precisa do Pillow: pip install pillow)

Visual: "squircle" preto com brilho roxo e tres quadros sobrepostos,
o da frente em degrade lilas -> roxo, sugerindo quadros gerados em sequencia.
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageChops

S = 1024                       # desenha grande e reduz (antialias)
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "res"


def squircle_mask(size, n=5.0, pad=0.0):
    m = Image.new("L", (size, size), 0)
    px = m.load()
    r = size / 2 - pad
    c = size / 2 - 0.5
    for y in range(size):
        dy = abs((y - c) / r)
        if dy > 1:
            continue
        # |x|^n + |y|^n <= 1  ->  |x| <= (1 - |y|^n)^(1/n)
        xmax = (1 - dy ** n) ** (1 / n) * r
        x0 = int(round(c - xmax))
        x1 = int(round(c + xmax))
        for x in range(max(0, x0), min(size, x1 + 1)):
            px[x, y] = 255
    return m


def vgradient(size, top, bottom):
    w, h = size
    g = Image.new("RGBA", size)
    d = ImageDraw.Draw(g)
    for y in range(h):
        t = y / max(1, h - 1)
        col = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(4))
        d.line([(0, y), (w, y)], fill=col)
    return g


def rounded(size, radius):
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, size[0] - 1, size[1] - 1], radius, fill=255)
    return m


def build():
    # Fundo: preto com leve degrade roxo no topo
    bg = vgradient((S, S), (34, 16, 58, 255), (8, 6, 12, 255))

    # Brilho roxo difuso atras dos quadros
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse([S * 0.18, S * 0.30, S * 0.86, S * 0.94], fill=(124, 58, 237, 150))
    glow = glow.filter(ImageFilter.GaussianBlur(S * 0.11))
    bg = Image.alpha_composite(bg, glow)

    # Tres quadros (retangulos arredondados) deslocados na diagonal
    fw, fh = int(S * 0.44), int(S * 0.34)
    rad = int(S * 0.07)
    frames = [
        (0.20, 0.25, (109, 40, 217, 95), None),
        (0.27, 0.32, (139, 92, 246, 170), None),
        (0.34, 0.39, None, ((221, 214, 254, 255), (139, 92, 246, 255))),
    ]
    for fx, fy, solid, grad in frames:
        x, y = int(S * fx), int(S * fy)
        mask = rounded((fw, fh), rad)
        if grad:
            fill = vgradient((fw, fh), grad[0], grad[1])
            # sombra suave embaixo do quadro da frente
            sh = Image.new("RGBA", (S, S), (0, 0, 0, 0))
            sh.paste((0, 0, 0, 170), (x, y + int(S * 0.025)), mask)
            sh = sh.filter(ImageFilter.GaussianBlur(S * 0.03))
            bg = Image.alpha_composite(bg, sh)
        else:
            fill = Image.new("RGBA", (fw, fh), solid)
        layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
        fa = fill.split()[3]
        layer.paste(fill, (x, y), ImageChops.multiply(mask, fa))
        bg = Image.alpha_composite(bg, layer)

    # "Play" sutil no quadro da frente
    fx, fy = int(S * 0.34), int(S * 0.39)
    cx, cy = fx + fw / 2, fy + fh / 2
    tri = [(cx - S * 0.045, cy - S * 0.065), (cx - S * 0.045, cy + S * 0.065), (cx + S * 0.07, cy)]
    play = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(play).polygon(tri, fill=(46, 16, 101, 235))
    bg = Image.alpha_composite(bg, play)

    # Recorta no formato squircle
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(bg, (0, 0), squircle_mask(S, pad=S * 0.02))

    # Filete claro na borda (acabamento "vidro")
    edge = squircle_mask(S, pad=S * 0.02)
    inner = squircle_mask(S, pad=S * 0.02 + 6)
    rim = ImageChops.subtract(edge, inner)
    rim_layer = Image.new("RGBA", (S, S), (196, 181, 253, 0))
    rim_layer.putalpha(rim.point(lambda v: v * 60 // 255))
    out = Image.alpha_composite(out, rim_layer)
    return out


def main():
    OUT.mkdir(exist_ok=True)
    img = build()
    img.resize((256, 256), Image.LANCZOS).save(OUT / "framegen.png")
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    img.save(OUT / "framegen.ico", sizes=[(s, s) for s in sizes])
    print("Gerado:", OUT / "framegen.ico")


if __name__ == "__main__":
    main()
