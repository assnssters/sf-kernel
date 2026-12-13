"""Rasterize desktop fonts and an original layered landscape at build time."""
import math
import ctypes as ct
from pathlib import Path
import random
import sys
from PIL import Image, ImageDraw, ImageFont


def fonts(path):
    mask=bytearray()
    with path.open('w') as f:
        f.write('static const struct Glyph { int start,advance,width,height,top; } glyphs[][95]={\n')
        for name,size in [('DejaVuSans',12),('DejaVuSans-Bold',13),('DejaVuSans',15),('DejaVuSans-Bold',22)]:
            face=ImageFont.truetype(name+'.ttf',size)
            f.write('{\n')
            for letter in map(chr,range(32,127)):
                bitmap=face.getmask(letter,mode='L')
                w,h=bitmap.size
                _,y,_,_=face.getbbox(letter)
                f.write(f'{{{len(mask)},{round(face.getlength(letter))},{w},{h},{y}}},\n')
                mask.extend(bytes(bitmap))
            f.write('},\n')
        f.write('};\nstatic const unsigned char mask[]={\n')
        for pos in range(0,len(mask),64):
            f.write(','.join(map(str,mask[pos:pos+64]))+',\n')
        f.write('};\n')


def landscape(path):
    w,h=1024,768
    art=Image.new('RGB',(w,h))
    pen=ImageDraw.Draw(art)
    rng=random.Random(54)
    for y in range(h):
        t=min(1,y/440)
        pen.line((0,y,w,y),fill=tuple(round(a+(b-a)*t) for a,b in zip((19,51,94),(255,186,142))))
    for _ in range(120):
        x,y=rng.randrange(w),rng.randrange(190)
        pen.point((x,y),fill='#96b1ce')
    pen.ellipse((699,183,799,283),fill='#ffe8bf')
    for layer,color in enumerate(('#a88698','#7b7791','#485c7b','#24445f','#16354e','#0c263c')):
        edge=[]
        for x in range(w):
            y=324+layer*70+67*math.sin(x/167+layer*2)+38*math.cos(x/63+layer)+8*math.sin(x/12)
            edge.append((x,int(y+rng.uniform(-3,3))))
        pen.polygon([(0,h),*edge,(w,h)],fill=color)
        if layer<3:
            continue
        for x,y in edge[::4]:
            height=rng.randint(6,29)*(layer-2)
            for i in range(4):
                half=height*(i+3)//36
                top=y-height+height*i//5
                pen.polygon([(x,top),(x-half,top+height//2),(x+half,top+height//2)],fill=color)
    path.write_bytes(art.tobytes('raw','BGRX'))


def keymap(path):
    lib=ct.CDLL('libxkbcommon.so.0')
    lib.xkb_context_new.restype=lib.xkb_keymap_new_from_names.restype=ct.c_void_p
    lib.xkb_keymap_get_as_string.restype=ct.c_char_p
    context=lib.xkb_context_new(2)  # Ignore host XKB_DEFAULT_* overrides.
    if not context:
        raise RuntimeError('xkb_context_new failed')
    layout=lib.xkb_keymap_new_from_names(ct.c_void_p(context),None,0)
    if not layout:
        raise RuntimeError('Missing XKB data. Install xkb-data.')
    path.write_bytes(lib.xkb_keymap_get_as_string(ct.c_void_p(layout),1)+b'\0')
    lib.xkb_keymap_unref(ct.c_void_p(layout))
    lib.xkb_context_unref(ct.c_void_p(context))


output=Path(sys.argv[1])
keymap(output/'keymap')
fonts(output/'glyphs.h')
landscape(output/'sky.rgb')
