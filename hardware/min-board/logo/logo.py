"""TrueTick logo generator: one stroke geometry for SVG (web, docs) and PCB silkscreen.

The mark is a clock dial whose two hands make a tick (check mark): the short hour hand points to 10:30,
the long minute hand to about 1:05 and breaks out through the rim. The wordmark is drawn as monoline
strokes on the same pen: "True" light, "Tick" bold, the dot of the i is the dial's pivot.

usage: python logo.py OUTDIR   -> truetick-logo.svg, truetick-logo-dark.svg, truetick-mark.svg, truetick-logo.json
"""
import json, math, os, sys

ACCENT = '#c4512f'   # rust, from the clock's web page palette
INK = '#2b2118'
PAPER = '#f1e7cf'
MUSTARD = '#e3a92b'

strokes = []   # dicts: pts [(x,y)...], w, role ('ink'|'accent')
dots = []      # dicts: c (x,y), r, role

def line(pts, w, role='ink'): strokes.append({'pts': [tuple(map(float, p)) for p in pts], 'w': w, 'role': role})
def dot(c, r, role='ink'): dots.append({'c': tuple(map(float, c)), 'r': r, 'role': role})
def ell(cx, cy, rx, ry, a0, a1, n=28):
    """points on an ellipse, angles in degrees counter-clockwise on screen (y down)"""
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy - ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
def quad(p0, p1, p2, n=12):
    return [((1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0], (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]) for t in (i / n for i in range(n + 1))]

# ---------------------------------------------------------------- mark: dial + tick hands
C = (12.0, 13.0); R = 10.5; RW = 1.8
P = (C[0] - 1.8, C[1] + 3.2)                    # pivot sits low, where a tick's corner is
def ray(p, deg, L): return (p[0] + L * math.cos(math.radians(deg)), p[1] - L * math.sin(math.radians(deg)))
HOUR = ray(P, 135, 5.2)                          # 10:30
MIN_DEG = 57
MINUTE = ray(P, MIN_DEG, 16.0)                   # about 1:05, pokes through the rim
HW, MW = 2.6, 2.0
# rim with a gap where the minute hand crosses it
dx, dy = math.cos(math.radians(MIN_DEG)), -math.sin(math.radians(MIN_DEG))
fx, fy = P[0] - C[0], P[1] - C[1]
b = fx * dx + fy * dy; t = -b + math.sqrt(b * b - (fx * fx + fy * fy - R * R))
X = (P[0] + t * dx, P[1] + t * dy)
xa = math.degrees(math.atan2(-(X[1] - C[1]), X[0] - C[0]))
gap = math.degrees((MW / 2 + RW / 2 + 0.9) / R)
line(ell(C[0], C[1], R, R, xa + gap, xa + 360 - gap, 72), RW)
for a in (90, 0, 270, 180):                      # hour index dots at 12, 3, 6, 9
    dot((C[0] + 8.0 * math.cos(math.radians(a)), C[1] - 8.0 * math.sin(math.radians(a))), 0.65)
line([HOUR, P], HW, 'accent')
line([P, MINUTE], MW, 'accent')
dot(P, 1.75, 'accent')

# ---------------------------------------------------------------- wordmark
CAP, XH, BASE = 6.0, 10.0, 20.0
def glyphs(ch, x, w):
    """draw one letter at x with pen w; return advance"""
    if ch == 'T':
        line([(x, CAP), (x + 9, CAP)], w); line([(x + 4.5, CAP), (x + 4.5, BASE)], w); return 9
    if ch == 'r':
        line([(x, XH), (x, BASE)], w); line(quad((x, 15.2), (x, XH), (x + 4.8, XH)), w); return 4.8
    if ch == 'u':
        line([(x, XH), (x, 16.4)] + ell(x + 3.6, 16.4, 3.6, 3.6, 180, 360, 16)[1:] + [(x + 7.2, XH)], w)
        line([(x + 7.2, XH), (x + 7.2, BASE)], w); return 7.2
    if ch == 'e':
        line([(x, 15), (x + 8, 15)] + ell(x + 4, 15, 4, 5, 0, 318, 40)[1:], w); return 8
    if ch == 'i':
        line([(x, XH), (x, BASE)], w); dot((x, 6.9), w * 0.78, 'accent'); return 0
    if ch == 'c':
        line(ell(x + 4, 15, 4, 5, 42, 318, 36), w); return 7.4
    if ch == 'k':
        line([(x, CAP), (x, BASE)], w); line([(x, 16.2), (x + 6, XH)], w); line([(x + 2.3, 13.9), (x + 6.4, BASE)], w); return 6.4
    raise ValueError(ch)
x = 28.0
for word, w, gapw in (('True', 1.5, 2.6), ('Tick', 2.4, 3.0)):
    for ch in word:
        x += glyphs(ch, x, w) + gapw + w
    x += 0.8

# ---------------------------------------------------------------- bounds and output
def bounds(sel):
    xs, ys = [], []
    for s in strokes:
        if sel(s):
            for px, py in s['pts']: xs += [px - s['w'] / 2, px + s['w'] / 2]; ys += [py - s['w'] / 2, py + s['w'] / 2]
    for d in dots:
        if sel(d): xs += [d['c'][0] - d['r'], d['c'][0] + d['r']]; ys += [d['c'][1] - d['r'], d['c'][1] + d['r']]
    return min(xs), min(ys), max(xs), max(ys)
def paint(k, c): return f'style="{k}:{c}"' if c.startswith('var(') else f'{k}="{c}"'
def path(pts): return 'M' + ' L'.join(f'{px:.2f},{py:.2f}' for px, py in pts)
def svg(sel, ink, accent, title, pad=0.6):
    x0, y0, x1, y1 = bounds(sel); x0 -= pad; y0 -= pad; x1 += pad; y1 += pad
    col = {'ink': ink, 'accent': accent}
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{x0:.2f} {y0:.2f} {x1 - x0:.2f} {y1 - y0:.2f}" role="img" aria-label="{title}">',
         f'<title>{title}</title><g fill="none" stroke-linecap="round" stroke-linejoin="round">']
    for s in strokes:
        if sel(s): o.append(f'<path d="{path(s["pts"])}" {paint("stroke", col[s["role"]])} stroke-width="{s["w"]}"/>')
    o.append('</g>')
    for d in dots:
        if sel(d): o.append(f'<circle cx="{d["c"][0]:.2f}" cy="{d["c"][1]:.2f}" r="{d["r"]:.2f}" {paint("fill", col[d["role"]])}/>')
    o.append('</svg>')
    return ''.join(o)
allp = lambda s: True
markp = lambda s: (s['pts'][0][0] if 'pts' in s else s['c'][0]) < 26
out = sys.argv[1] if len(sys.argv) > 1 else '.'
os.makedirs(out, exist_ok=True)
open(os.path.join(out, 'truetick-logo.svg'), 'w', encoding='utf-8').write(svg(allp, INK, ACCENT, 'TrueTick'))
open(os.path.join(out, 'truetick-logo-dark.svg'), 'w', encoding='utf-8').write(svg(allp, PAPER, MUSTARD, 'TrueTick'))
open(os.path.join(out, 'truetick-mark.svg'), 'w', encoding='utf-8').write(svg(markp, INK, ACCENT, 'TrueTick'))
# themable inline version for the web page: ink = currentColor, accent = CSS variable
open(os.path.join(out, 'truetick-logo-inline.svg'), 'w', encoding='utf-8').write(svg(allp, 'currentColor', 'var(--tt-accent,#c4512f)', 'TrueTick'))
json.dump({'bounds': bounds(allp), 'strokes': strokes, 'dots': dots}, open(os.path.join(out, 'truetick-logo.json'), 'w'), indent=0)
print('ok', [round(v, 2) for v in bounds(allp)])
