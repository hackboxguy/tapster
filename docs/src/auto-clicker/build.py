#!/usr/bin/env python3
# Build docs/auto-clicker.html (reference manual) and docs/blog.html (blog post):
# self-contained files with the JPEG images embedded as data URIs and data.json
# (measurement data) inlined.
# blog.html takes the CSS, the script and marked figures (<!--snip:NAME-->...
# <!--/snip:NAME-->) from template.html, so both pages share one implementation.
# Usage: python3 docs/src/auto-clicker/build.py [srcdir] [outdir]
import base64, re, sys, pathlib
here = pathlib.Path(__file__).resolve().parent
d = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else here
outdir = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else here.parent.parent
IMAGES = [('IMG_FULL','full_set.jpg'),('IMG_CLOSE','closeup.jpg'),('IMG_FRONT','front.jpg'),('IMG_BACK','back.jpg'),('CAM060','cam060.jpg'),('CAM066','cam066.jpg'),('CAM067','cam067.jpg'),('CAM080','cam080.jpg'),('IMG_SETUP','setup.jpg'),('IMG_STOCK1','stock1.jpg'),('IMG_STOCK2','stock2.jpg'),('IMG_OPEN_WHOLE','open_whole.jpg'),('IMG_OPEN_DISP','open_disp.jpg'),('IMG_OPEN_MCU','open_mcu.jpg'),('IMG_CLOSED_WIRES','closed_wires.jpg')]
def uri(name): return 'data:image/jpeg;base64,' + base64.b64encode((d / name).read_bytes()).decode()
def finish(t, out):
    for key, f in IMAGES:
        if '{{%s}}' % key in t:
            t = t.replace('{{%s}}' % key, uri(f))
    t = t.replace('{{DATA}}', (d / 'data.json').read_text())
    assert '{{' not in t, t[t.index('{{'):t.index('{{')+40]
    out.write_text(t); print(out, len(t)//1024, 'KiB')
ref = (d / 'template.html').read_text()
finish(ref, outdir / 'auto-clicker.html')
blog = (d / 'blog.html').read_text()
css = re.search(r'<style>\n(.*?)</style>', ref, re.S).group(1)
script = re.search(r'<script>\n(.*?)</script>', ref, re.S).group(1)
snips = dict(re.findall(r'<!--snip:(\w+)-->(.*?)<!--/snip:\1-->', ref, re.S))
blog = blog.replace('{{CSS}}', css).replace('{{SCRIPT}}', script)
blog = re.sub(r'\{\{SNIP:(\w+)\}\}', lambda m: snips[m.group(1)], blog)
blog = blog.replace('scan cycle (see 6.2)', 'scan cycle (see above)')
finish(blog, outdir / 'blog.html')
