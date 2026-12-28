import os

from PIL import Image, ImageDraw, ImageFilter

OUT = os.path.join(os.path.dirname(__file__), '..', 'resources')
SS = 4
U = 4 * SS
ORANGE = (255, 122, 38)
EMBER = (255, 74, 48)
CREAM = (255, 236, 214)
W = (255, 255, 255, 255)
CLEAR = (0, 0, 0, 0)


def canvas(w, h=None):
    im = Image.new('RGBA', (int(w * U), int((h or w) * U)), CLEAR)
    return im, ImageDraw.Draw(im)


def save(im, name):
    im.resize((im.width // SS, im.height // SS), Image.LANCZOS).save(os.path.join(OUT, name))


def S(*v):
    return [x * U for x in v]


def P(pts):
    return [(x * U, y * U) for x, y in pts]


def bez(p0, *curves, n=24):
    out = [p0]
    cur = p0
    for a, b, c in curves:
        for i in range(1, n + 1):
            t = i / n
            m = 1 - t
            out.append(tuple(m**3 * cur[k] + 3 * m * m * t * a[k] + 3 * m * t * t * b[k] + t**3 * c[k] for k in (0, 1)))
        cur = c
    return out


FLAME = bez(
    (52, 2),
    ((56, 20), (84, 32), (86, 62)),
    ((88, 84), (71, 98), (50, 98)),
    ((28, 98), (12, 83), (13, 61)),
    ((14, 46), (22, 40), (27, 27)),
    ((32, 33), (34, 38), (36, 43)),
    ((44, 33), (52, 20), (52, 2)),
)



def flame(size, col=ORANGE, inner=EMBER):
    im, d = canvas(size)
    k = size / 100
    grad = Image.new('RGBA', im.size)
    gd = ImageDraw.Draw(grad)
    for y in range(im.height):
        t = y / im.height
        gd.line([(0, y), (im.width, y)], fill=tuple(int(col[i] * (1 - t) + inner[i] * t) for i in range(3)) + (255,))
    mask = Image.new('L', im.size, 0)
    md = ImageDraw.Draw(mask)
    md.polygon(P([(x * k, y * k) for x, y in FLAME]), fill=255)
    tri = [(39, 49), (39, 83), (68, 66)]
    md.polygon(P([(x * k, y * k) for x, y in tri]), fill=0)
    im.paste(grad, (0, 0), mask)
    return im


def box(name, size, r, fill, outline=None, w=1.0):
    im, d = canvas(size)
    d.rounded_rectangle(S(0, 0, size, size - 1 / U), r * U, fill=fill, outline=outline, width=int(w * U))
    save(im, name)


def icon(name, draw):
    im, d = canvas(16)
    draw(d, im)
    save(im, name)


def main():
    os.makedirs(OUT, exist_ok=True)
    box('panel.png', 30, 8, (25, 20, 23, 255), (74, 56, 56, 255), 1)
    box('box.png', 18, 5, W)
    box('frame.png', 18, 5, CLEAR, W, 1)
    for on in (False, True):
        im, d = canvas(28, 15)
        d.rounded_rectangle(S(0, 0, 28, 15), 7.5 * U, fill=ORANGE + (255,) if on else (66, 55, 59, 255))
        x = 20.5 if on else 7.5
        d.ellipse(S(x - 5.5, 2, x + 5.5, 13), fill=CREAM + (255,) if on else (150, 136, 138, 255))
        save(im, 'toggle-on.png' if on else 'toggle-off.png')
    im, d = canvas(14)
    d.ellipse(S(0.5, 0.5, 13.5, 13.5), fill=ORANGE + (255,))
    d.ellipse(S(3, 3, 11, 11), fill=CREAM + (255,))
    save(im, 'thumb.png')
    im, d = canvas(16, 6)
    d.rounded_rectangle(S(0, 0, 16, 6), 3 * U, fill=(12, 9, 11, 255))
    save(im, 'groove.png')
    im, d = canvas(4, 4)
    d.rectangle(S(0, 0, 4, 4), fill=ORANGE + (255,))
    save(im, 'bar.png')
    save(flame(30), 'flame.png')
    save(flame(26, CREAM, (255, 205, 160)), 'pause-icon.png')

    def clips(d, im):
        d.rounded_rectangle(S(1, 2.5, 15, 13.5), 1.8 * U, fill=W)
        for x in (3, 6.4, 9.8, 13):
            for y in (3.7, 11):
                d.rectangle(S(x - 0.75, y, x + 0.75, y + 1.4), fill=CLEAR)
        d.rectangle(S(1, 5.9, 15, 6.6), fill=CLEAR)
        d.rectangle(S(1, 9.6, 15, 10.2), fill=CLEAR)

    def when(d, im):
        d.rectangle(S(2.6, 1.2, 4.2, 15), fill=W)
        d.polygon(P([(4.8, 1.8), (14.4, 1.8), (11.6, 5.3), (14.4, 8.8), (4.8, 8.8)]), fill=W)

    def video(d, im):
        d.rounded_rectangle(S(1, 2, 15, 11.4), 1.6 * U, outline=W, width=int(1.5 * U))
        d.rectangle(S(6.8, 11.4, 9.2, 13.4), fill=W)
        d.rounded_rectangle(S(4.4, 13, 11.6, 14.4), 0.7 * U, fill=W)

    def vertical(d, im):
        d.rounded_rectangle(S(3.6, 0.8, 12.4, 15.2), 1.8 * U, fill=W)
        d.rectangle(S(5.2, 2.6, 10.8, 6), fill=CLEAR)
        d.rectangle(S(5.2, 7, 10.8, 13.2), fill=CLEAR)
        d.polygon(P([(6.8, 8.2), (6.8, 12), (9.8, 10.1)]), fill=W)

    def raw(d, im):
        d.rounded_rectangle(S(1, 2.4, 15, 13.6), 1.4 * U, fill=W)
        for x in (2.4, 5.6, 8.8, 12):
            for y in (3.8, 10.8):
                d.rectangle(S(x, y, x + 1.6, y + 1.4), fill=CLEAR)
        d.rectangle(S(3.4, 6.4, 12.6, 9.6), fill=CLEAR)

    def sound(d, im):
        d.polygon(P([(1.4, 5.8), (4.4, 5.8), (8.4, 2.2), (8.4, 13.8), (4.4, 10.2), (1.4, 10.2)]), fill=W)
        for r in (3, 5.6):
            d.arc(S(8.6 - r, 8 - r, 8.6 + r, 8 + r), -48, 48, fill=W, width=int(1.4 * U))

    def voice(d, im):
        d.rounded_rectangle(S(5.6, 1, 10.4, 9.4), 2.4 * U, fill=W)
        d.arc(S(3, 3.2, 13, 12.2), 8, 172, fill=W, width=int(1.4 * U))
        d.rectangle(S(7.3, 12, 8.7, 14.2), fill=W)
        d.rounded_rectangle(S(4.8, 13.6, 11.2, 15), 0.7 * U, fill=W)

    def webcam(d, im):
        d.ellipse(S(2.4, 0.8, 13.6, 12), fill=W)
        d.ellipse(S(5, 3.4, 11, 9.4), fill=CLEAR)
        d.ellipse(S(6.5, 4.9, 9.5, 7.9), fill=W)
        d.rounded_rectangle(S(3.8, 13, 12.2, 14.8), 0.9 * U, fill=W)

    def heart(d, im):
        h = bez((8, 14.4), ((0.2, 9), (-0.2, 2.2), (4.6, 2)), ((6.6, 2), (7.6, 3.4), (8, 4.6)), ((8.4, 3.4), (9.4, 2), (11.4, 2)), ((16.2, 2.2), (15.8, 9), (8, 14.4)))
        d.polygon(P(h), fill=W)

    def folder(d, im):
        d.rounded_rectangle(S(1, 2.6, 7.6, 8), 1.2 * U, fill=W)
        d.rounded_rectangle(S(1, 4.6, 15, 13.4), 1.4 * U, fill=W)

    def play(d, im):
        d.polygon(P([(4, 2), (4, 14), (14, 8)]), fill=W)

    def trash(d, im):
        d.rounded_rectangle(S(2, 3, 14, 4.8), 0.8 * U, fill=W)
        d.rectangle(S(6, 1.4, 10, 3), fill=W)
        d.polygon(P([(3.2, 5.8), (12.8, 5.8), (12, 14.8), (4, 14.8)]), fill=W)
        for x in (6.3, 9.7):
            d.rectangle(S(x - 0.6, 7.4, x + 0.6, 13.2), fill=CLEAR)

    def chevron(d, im):
        d.line(P([(5.6, 2.6), (11, 8), (5.6, 13.4)]), fill=W, width=int(2.4 * U), joint='curve')

    def close(d, im):
        for a in ([(3, 3), (13, 13)], [(13, 3), (3, 13)]):
            d.line(P(a), fill=W, width=int(2.4 * U))

    def overlays(d, im):
        for y, a in ((10.4, 110), (7.6, 180), (4.8, 255)):
            pts = P([(8, y - 3.6), (15, y), (8, y + 3.6), (1, y)])
            d.line(pts + pts[:2], fill=CLEAR, width=int(1.8 * U))
            d.polygon(pts, fill=(255, 255, 255, a))

    def plus(d, im):
        d.rounded_rectangle(S(6.6, 2, 9.4, 14), 1 * U, fill=W)
        d.rounded_rectangle(S(2, 6.6, 14, 9.4), 1 * U, fill=W)

    def globe(d, im):
        w = int(1.4 * U)
        d.ellipse(S(1, 1, 15, 15), outline=W, width=w)
        d.ellipse(S(4.9, 1, 11.1, 15), outline=W, width=w)
        d.rectangle(S(1.6, 7.3, 14.4, 8.7), fill=W)

    def picture(d, im):
        d.rounded_rectangle(S(1, 2.2, 15, 13.8), 1.6 * U, outline=W, width=int(1.5 * U))
        d.ellipse(S(4, 4.8, 6.8, 7.6), fill=W)
        d.polygon(P([(3, 12.4), (6.4, 8.6), (8.2, 10.4), (10.8, 6.8), (13.2, 12.4)]), fill=W)

    def type_(d, im):
        d.rectangle(S(2.4, 2, 13.6, 4.6), fill=W)
        d.rectangle(S(6.6, 2, 9.4, 14), fill=W)
        d.rectangle(S(4.8, 12.2, 11.2, 14), fill=W)

    def progress(d, im):
        d.rounded_rectangle(S(1, 5, 15, 11), 3 * U, outline=W, width=int(1.4 * U))
        d.rounded_rectangle(S(3.2, 7.1, 9.6, 8.9), 0.9 * U, fill=W)

    def click(d, im):
        d.polygon(P([(4.6, 1.4), (4.6, 12.6), (7.4, 10.1), (9.3, 14.6), (11.4, 13.7), (9.5, 9.3), (13.2, 9.1)]), fill=W)

    icons = {
        'clips': clips, 'when': when, 'video': video, 'vertical': vertical, 'raw': raw, 'sound': sound,
        'voice': voice, 'webcam': webcam, 'heart': heart, 'folder': folder, 'play': play, 'trash': trash,
        'chevron': chevron, 'close': close, 'overlays': overlays, 'plus': plus, 'globe': globe,
        'picture': picture, 'type': type_, 'progress': progress, 'click': click,
    }
    for name, draw in icons.items():
        icon(f'i-{name}.png', draw)

    big = Image.new('RGBA', (336 * 2, 336 * 2), CLEAR)
    d = ImageDraw.Draw(big)
    d.rounded_rectangle((0, 0, 671, 671), 150, fill=(25, 20, 23, 255))
    d.rounded_rectangle((14, 14, 657, 657), 138, outline=(74, 56, 56, 255), width=8)
    f = flame(30).resize((460, 460), Image.LANCZOS)
    glow = Image.new('RGBA', big.size, CLEAR)
    glow.paste(f, (106, 96), f)
    glow = glow.filter(ImageFilter.GaussianBlur(34))
    glow.putalpha(glow.getchannel('A').point(lambda a: a * 45 // 100))
    big.alpha_composite(glow)
    big.alpha_composite(f, (106, 96))
    big.resize((336, 336), Image.LANCZOS).save(os.path.join(OUT, '..', 'logo.png'))


main()
