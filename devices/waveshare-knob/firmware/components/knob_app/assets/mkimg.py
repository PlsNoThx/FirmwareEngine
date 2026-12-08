# Convert a PNG to an LVGL 9 ARGB8888 image descriptor (C source).
import sys
from PIL import Image
src, out, name, size = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
im = Image.open(src).convert('RGBA')
bbox = im.getbbox(); im = im.crop(bbox)
im.thumbnail((size, size), Image.LANCZOS)
w, h = im.size
data = bytearray()
for r, g, b, a in im.getdata():
    data += bytes((b, g, r, a))
with open(out, 'w') as f:
    f.write('/* Generated from Ian\'s site favicon (ianquimby.com) by mkimg.py; %dx%d ARGB8888. */\n' % (w, h))
    f.write('#include "lvgl.h"\n\n')
    f.write('static const uint8_t %s_map[] = {\n' % name)
    for i in range(0, len(data), 24):
        f.write('    ' + ','.join('0x%02x' % x for x in data[i:i+24]) + ',\n')
    f.write('};\n\n')
    f.write('const lv_image_dsc_t %s = {\n' % name)
    f.write('    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = %d, .h = %d, .stride = %d},\n' % (w, h, w*4))
    f.write('    .data_size = sizeof(%s_map),\n    .data = %s_map,\n};\n' % (name, name))
print(w, h)
