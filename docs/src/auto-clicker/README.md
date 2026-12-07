# Source of docs/auto-clicker.html

`docs/auto-clicker.html` is generated. Do not edit it directly: edit `template.html`, then rebuild:

    python3 docs/src/auto-clicker/build.py

- `template.html`: the page (HTML, CSS, JS) with `{{KEY}}` placeholders.
- `*.jpg`: the photos and camera frames. `build.py` embeds them as data URIs, so the output stays one self-contained file.
- `data.json`: the measured latency data that the charts use (`{{DATA}}`).
