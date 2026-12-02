# Generator czcionek dla NaszOS: zamienia fonty DejaVu Sans (TTF) na gotowe
# bitmapy z wygladzaniem i zapisuje je jako tablice C w src/font_data.c.
#
# Kazdy kroj (zwykly, gruby, kursywa, gruba kursywa) jest w wielu rozmiarach,
# zeby font-size z CSS dawal naprawde rozne wielkosci. Piksel bitmapy to
# przezroczystosc 0-15 (4 bity, dwa piksle w bajcie - polowa miejsca).
# Do tego tabela kerningu (pary liter jak "AV", "To" - dosuniete blizej)
# odczytana z tabeli GPOS fontu.
#
# Uzycie:  python tools/make_font.py [katalog z plikami DejaVuSans*.ttf]
# Bez argumentu bierze fonty z pakietu matplotlib (venv w projekcie):
#   python -m venv .venv ; .venv\Scripts\python -m pip install matplotlib pillow
#   .venv\Scripts\python tools\make_font.py
# Licencja fontow: fonts/LICENSE_DEJAVU.txt

import os
import sys
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

# Rodziny (0 = sans, 1 = serif, 2 = monospace) po 4 style: zwykly, gruby,
# kursywa, gruba kursywa. Numer stylu w tablicach = rodzina * 4 + styl.
STYLES = ['DejaVuSans.ttf', 'DejaVuSans-Bold.ttf', 'DejaVuSans-Oblique.ttf', 'DejaVuSans-BoldOblique.ttf',
          'DejaVuSerif.ttf', 'DejaVuSerif-Bold.ttf', 'DejaVuSerif-Italic.ttf', 'DejaVuSerif-BoldItalic.ttf',
          'DejaVuSansMono.ttf', 'DejaVuSansMono-Bold.ttf', 'DejaVuSansMono-Oblique.ttf',
          'DejaVuSansMono-BoldOblique.ttf']

# Stare nazwy (uzywane przez okna systemu) - musza byc pierwsze, w tej kolejnosci
LEGACY = [('FONT_SMALL', 0, 12), ('FONT_REGULAR', 0, 15), ('FONT_BOLD', 1, 15),
          ('FONT_ITALIC', 2, 15), ('FONT_H2', 1, 20), ('FONT_H1', 0, 28)]

SIZES = {                         # styl -> rozmiary w pikselach
    0: list(range(10, 21)) + [22, 24, 28, 32, 48],
    1: list(range(10, 21)) + [22, 24, 28, 32, 48],
    2: list(range(11, 19)) + [20, 24, 28, 32],
    3: list(range(11, 19)) + [20, 24, 28, 32],
    4: [13, 14, 16, 18, 20, 24, 32],               # serif - mniej rozmiarow (rzadziej uzywany)
    5: [13, 14, 16, 18, 20, 24, 32],
    6: [14, 16],
    7: [14, 16],
    8: [12, 13, 14, 16],                           # monospace - glownie kod (13 px w Chrome)
    9: [12, 13, 14, 16],
    10: [13],
    11: [13],
}
MAX_PX = 48

# ASCII + polskie litery + najczestsze znaki z innych jezykow i typografii
EXTRA = ('ĄąĆćĘęŁłŃńÓóŚśŹźŻż'
         'ÀÁÂÄÇÈÉÊËÍÎÏÑÒÔÖÙÚÛÜßàáâäçèéêëíîïñòôöùúûüýÿčďěňřšťůžČŠŽŘĚ'
         '‘’“”„–—…•·«»©®™€£°×÷±½¼¾²³§¡¿→←↑↓≈≠≤≥')
CHARS = sorted(set(chr(c) for c in range(32, 127)) | set(EXTRA) | {'�'})


def render(path, size):
    font = ImageFont.truetype(path, size)
    ascent, descent = font.getmetrics()
    glyphs = []
    for ch in CHARS:
        adv16 = int(round(font.getlength(ch) * 16))        # szerokosc w 1/16 piksela
        pad = size
        img = Image.new('L', (adv16 // 16 + 2 * pad, ascent + descent + pad), 0)
        ImageDraw.Draw(img).text((pad, 0), ch, font=font, fill=255)   # gora obrazka = linia ascent
        box = img.getbbox()
        if box is None:
            glyphs.append((ord(ch), 0, 0, 0, 0, adv16, b''))
            continue
        x0, y0, x1, y1 = box
        w, h = x1 - x0, y1 - y0
        px = img.crop(box).tobytes()
        data = bytearray()
        for y in range(h):                                 # 4 bity: dwa piksle w bajcie, wiersz do pelnego bajtu
            row = [(v * 15 + 127) // 255 for v in px[y * w:(y + 1) * w]]
            if w & 1:
                row.append(0)
            for i in range(0, len(row), 2):
                data.append(row[i] | row[i + 1] << 4)
        glyphs.append((ord(ch), x0 - pad, y0, w, h, adv16, bytes(data)))
    return ascent, descent, glyphs


def kerning(path):
    """Pary znakow ASCII z poprawka odstepu w 1/1000 em (z tabeli GPOS 'kern')."""
    tt = TTFont(path)
    upem = tt['head'].unitsPerEm
    cmap = tt.getBestCmap()
    if 'GPOS' not in tt:                                   # np. Mono - bez kerningu
        return []
    gpos = tt['GPOS'].table
    idx = sorted({i for fr in gpos.FeatureList.FeatureRecord if fr.FeatureTag == 'kern'
                  for i in fr.Feature.LookupListIndex})
    subs = []
    for i in idx:
        lk = gpos.LookupList.Lookup[i]
        for st in lk.SubTable:
            if lk.LookupType == 9:
                st = st.ExtSubTable
            if st.LookupType == 2:
                subs.append(st)

    def pair(a, b):
        for st in subs:
            cov = st.Coverage.glyphs
            if a not in cov:
                continue
            if st.Format == 1:
                ps = st.PairSet[cov.index(a)]
                for r in ps.PairValueRecord:
                    if r.SecondGlyph == b:
                        v = r.Value1
                        return getattr(v, 'XAdvance', 0) if v else 0
            else:
                c1 = st.ClassDef1.classDefs.get(a, 0)
                c2 = st.ClassDef2.classDefs.get(b, 0)
                v = st.Class1Record[c1].Class2Record[c2].Value1
                k = getattr(v, 'XAdvance', 0) if v else 0
                if k:
                    return k
        return 0

    out = []
    chars = [chr(c) for c in range(33, 127)]
    for x in chars:
        for y in chars:
            if ord(x) in cmap and ord(y) in cmap:
                k = pair(cmap[ord(x)], cmap[ord(y)])
                k = int(round(k * 1000 / upem))
                if k:
                    out.append((ord(x) << 8 | ord(y), k))
    return out


def main():
    if len(sys.argv) > 1:
        font_dir = sys.argv[1]
    else:
        import matplotlib
        font_dir = os.path.join(os.path.dirname(matplotlib.__file__), 'mpl-data', 'fonts', 'ttf')
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    # lista krojow: najpierw stare nazwy, potem reszta
    faces = [(s, px) for _, s, px in LEGACY]
    for s in range(len(STYLES)):
        for px in SIZES[s]:
            if (s, px) not in faces:
                faces.append((s, px))

    out = []
    out.append('/* Wygenerowane przez tools/make_font.py - nie edytowac recznie.')
    out.append(' * Czcionki DejaVu: (c) Bitstream (Bitstream Vera), zmiany DejaVu w domenie')
    out.append(' * publicznej, znaki z Arev (c) Tavmjong Bah - licencja w fonts/LICENSE_DEJAVU.txt */')
    out.append('')
    out.append('#include "font.h"')
    out.append('')
    klen = []
    for s, file in enumerate(STYLES):
        kern = kerning(os.path.join(font_dir, file))
        out.append('static const struct font_kern kern%d[%d] = {' % (s, max(len(kern), 1)))
        for i in range(0, len(kern), 8):
            out.append('    ' + ' '.join('{ 0x%04X, %d },' % kv for kv in kern[i:i + 8]))
        out.append('};')
        out.append('')
        klen.append(len(kern))
    faces_c = []
    total = 0
    for n, (s, px) in enumerate(faces):
        ascent, descent, glyphs = render(os.path.join(font_dir, STYLES[s]), px)
        ident = 'f%d' % n
        alpha = bytearray()
        rows = []
        for cp, xoff, yoff, w, h, adv16, data in glyphs:
            rows.append('    { 0x%04X, %d, %d, %d, %d, %d, %d },' % (cp, xoff, yoff, w, h, adv16, len(alpha)))
            alpha += data
        total += len(alpha)
        out.append('static const uint8_t %s_alpha[%d] = {' % (ident, max(len(alpha), 1)))
        for i in range(0, len(alpha), 24):
            out.append('    ' + ','.join('%d' % b for b in alpha[i:i + 24]) + ',')
        out.append('};')
        out.append('')
        out.append('static const struct font_glyph %s_glyphs[%d] = {' % (ident, len(glyphs)))
        out.extend(rows)
        out.append('};')
        out.append('')
        faces_c.append('    { %d, %d, %d, %d, %d, %s_glyphs, %s_alpha, kern%d, %d },' % (
            ascent + descent, ascent, px, s, len(glyphs), ident, ident, s, klen[s]))
    out.append('const struct font_face font_faces[%d] = {' % len(faces))
    out.extend(faces_c)
    out.append('};')
    out.append('const int font_face_count = %d;' % len(faces))
    out.append('')
    # dla kazdego stylu i rozmiaru 0..MAX_PX: najblizszy dostepny kroj
    out.append('const uint8_t font_pick_table[%d][%d] = {' % (len(STYLES), MAX_PX + 1))
    for s in range(len(STYLES)):
        row = []
        for px in range(MAX_PX + 1):
            best = min(SIZES[s], key=lambda q: (abs(q - px), q))
            row.append(str(faces.index((s, best))))
        out.append('    { ' + ','.join(row) + ' },')
    out.append('};')
    path = os.path.join(root, 'src', 'font_data.c')
    with open(path, 'w', encoding='ascii', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    print('Zapisano %s: %d znakow, %d krojow, bitmapy %d KB' % (path, len(CHARS), len(faces), total // 1024))


if __name__ == '__main__':
    main()
