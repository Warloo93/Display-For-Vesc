# Make a synthetic oblique of a static TTF (shear like a browser's faux italic).
import sys
from fontTools.ttLib import TTFont
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.transformPen import TransformPen
src, dst, shear = sys.argv[1], sys.argv[2], float(sys.argv[3])
f = TTFont(src)
gs = f.getGlyphSet(); glyf = f['glyf']
new = {}
for name in f.getGlyphOrder():
    pen = TTGlyphPen(gs)
    gs[name].draw(TransformPen(pen, (1, 0, shear, 1, 0, 0)))
    new[name] = pen.glyph()
for name, g in new.items():
    glyf[name] = g
    g.recalcBounds(glyf)
f['post'].italicAngle = -14.0
f.save(dst)
