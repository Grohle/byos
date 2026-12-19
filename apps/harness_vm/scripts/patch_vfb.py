import sys, re
p = sys.argv[1]
s = open(p).read()
if 'HIBY' in s:
    print('already')
    sys.exit()
# Robust across vfb.c variants (Linux 6.1 and Letux 7.4): spacing/tabs differ.
s, n = re.subn(r'#define\s+VIDEOMEMSIZE\s+\(1\s*\*\s*1024\s*\*\s*1024\)\s*/\* 1 MB \*/',
               '#define VIDEOMEMSIZE (320*960*2) /* HIBY R3 II: 320x960x16 */', s)
if n == 0:
    print('patch_vfb: VIDEOMEMSIZE pattern not found', file=sys.stderr)
    sys.exit(1)
s = re.sub(r'(\.xres\s*=\s*)640(\s*,)', r'\g<1>320\g<2>', s, count=1)
s = re.sub(r'(\.yres\s*=\s*)480(\s*,)', r'\g<1>480\g<2>', s, count=1)
s = re.sub(r'(\.id\s*=\s*)"Virtual FB"', r'\g<1>"hiby-vfb"', s, count=1)
s = re.sub(r'(NULL,\s*0,\s*&vfb_default,\s*)8(\s*\))', r'\g<1>16\g<2>', s, count=1)
# RGB565 like the real LCD controller (R=11, G=5, B=0) in vfb_check_var.
s = re.sub(r'(else\s*\{\s*/\* RGB 565 \*/\s*)'
           r'var->red\.offset = 0;\s*var->red\.length = 5;\s*'
           r'var->green\.offset = 5;\s*var->green\.length = 6;\s*'
           r'var->blue\.offset = 11;',
           r'\1'
           r'var->red.offset = 11;\n\t\t\tvar->red.length = 5;\n\t\t\t'
           r'var->green.offset = 5;\n\t\t\tvar->green.length = 6;\n\t\t\t'
           r'var->blue.offset = 0;', s, count=1)
if 'vfb_fix.smem_start = (unsigned long) videomemory;' in s:
    s = s.replace('vfb_fix.smem_start = (unsigned long) videomemory;',
                  '/* HIBY: 320x480 visible, 320x960 virtual, RGB565 */\n'
                  '\tinfo->var.bits_per_pixel = 16;\n'
                  '\tinfo->var.xres_virtual = 320;\n'
                  '\tinfo->var.yres_virtual = 960;\n'
                  '\tinfo->var.red.offset = 11; info->var.red.length = 5;\n'
                  '\tinfo->var.green.offset = 5; info->var.green.length = 6;\n'
                  '\tinfo->var.blue.offset = 0; info->var.blue.length = 5;\n'
                  '\tinfo->var.transp.offset = 0; info->var.transp.length = 0;\n'
                  '\tvfb_fix.smem_start = (unsigned long) videomemory;', 1)
s = re.sub(r'static bool vfb_enable __initdata = 0;[^\n]*',
           'static bool vfb_enable __initdata = 1;\t/* HIBY: enabled by default */', s, count=1)
open(p, 'w').write(s)
print('patched', s.count('HIBY'))
