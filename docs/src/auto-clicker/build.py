#!/usr/bin/env python3
# Build docs/auto-clicker.html: one self-contained file from template.html,
# the JPEG images (embedded as data URIs) and data.json (measurement data).
# Usage: python3 docs/src/auto-clicker/build.py [srcdir] [out.html]
import base64, sys, pathlib
here = pathlib.Path(__file__).resolve().parent
d = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else here
out = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else here.parent.parent / 'auto-clicker.html'
t = (d / 'template.html').read_text()
def uri(name): return 'data:image/jpeg;base64,' + base64.b64encode((d / name).read_bytes()).decode()
for key, f in [('IMG_FULL','full_set.jpg'),('IMG_CLOSE','closeup.jpg'),('IMG_FRONT','front.jpg'),('IMG_BACK','back.jpg'),('CAM060','cam060.jpg'),('CAM066','cam066.jpg'),('CAM067','cam067.jpg'),('CAM080','cam080.jpg'),('IMG_SETUP','setup.jpg'),('IMG_STOCK1','stock1.jpg'),('IMG_STOCK2','stock2.jpg'),('IMG_OPEN_WHOLE','open_whole.jpg'),('IMG_OPEN_DISP','open_disp.jpg'),('IMG_OPEN_MCU','open_mcu.jpg'),('IMG_CLOSED_WIRES','closed_wires.jpg')]:
    t = t.replace('{{%s}}' % key, uri(f))
t = t.replace('{{DATA}}', (d / 'data.json').read_text())
assert '{{' not in t, t[t.index('{{'):t.index('{{')+40]
out.write_text(t); print(out, len(t)//1024, 'KiB')
