#!/usr/bin/env python3
# Build docs/video-draft.html from template.html and narration.md.
# The output is one self-contained file: the photos (shared with ../auto-clicker)
# are embedded as data URIs and the narration is filled into each scene.
#
#   python3 docs/src/video-draft/build.py [output.html]
import base64, html, os, re, sys

here = os.path.dirname(os.path.abspath(__file__))
photos = os.path.join(here, '..', 'auto-clicker')
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', '..', 'video-draft.html')

page = open(os.path.join(here, 'template.html'), encoding='utf-8').read()

# narration.md: "## scene-id" followed by the spoken text of that scene
narration = {}
for block in re.split(r'^## +', open(os.path.join(here, 'narration.md'), encoding='utf-8').read(), flags=re.M)[1:]:
    name, _, text = block.partition('\n')
    narration[name.strip()] = ' '.join(text.split())

def say(m):
    if m.group(1) not in narration:
        sys.exit('narration.md has no "## %s" block' % m.group(1))
    return html.escape(narration[m.group(1)], quote=True)

def img(m):
    with open(os.path.join(photos, m.group(1)), 'rb') as f:
        return 'data:image/jpeg;base64,' + base64.b64encode(f.read()).decode()

page = re.sub(r'\{\{SAY:([\w-]+)\}\}', say, page)
page = re.sub(r'\{\{IMG:([\w.-]+)\}\}', img, page)
unused = set(narration) - set(re.findall(r'data-id="([\w-]+)"', page))
if unused:
    print('warning: narration blocks without a scene:', ', '.join(sorted(unused)))

with open(out, 'w', encoding='utf-8') as f:
    f.write(page)
print('wrote %s (%d kB, %d scenes)' % (os.path.relpath(out), len(page) // 1024, page.count('<section class="scene')))
