#!/usr/bin/env python3
# Build docs/video-draft.html from template.html and narration.md, and optionally
# render it to an MP4 file for upload.
#
#   python3 docs/src/video-draft/build.py                 # docs/video-draft.html
#   python3 docs/src/video-draft/build.py --mp4           # ... and docs/video-draft.mp4
#   python3 docs/src/video-draft/build.py --mp4 --narration DIR --fps 30 --height 1080
#
# The HTML is one self-contained file: the photos (shared with ../auto-clicker) are
# embedded as data URIs and the narration is filled into each scene.
#
# --mp4 needs Chromium (or Chrome) and ffmpeg. A headless browser plays the page on a
# simulated clock, so every frame is exact and the speed of the computer does not
# matter. The music and the tap sounds are rendered by the page itself. The browser voice cannot be
# recorded: for a spoken track, give --narration a directory with one audio file per
# scene, named after the scene id (intro.wav, hack.mp3, ...; ids are in narration.md).
# A scene stays on screen until its audio file has ended.
#
# --tts makes those files with the ElevenLabs text-to-speech service, from narration.md:
#
#   python3 docs/src/video-draft/build.py --tts-list                  # voices of the account, characters left
#   python3 docs/src/video-draft/build.py --tts --voice NAME          # voice/<scene id>.mp3 for every scene
#   python3 docs/src/video-draft/build.py --tts --voice NAME --mp4    # ... and the MP4 with that voice
#
# The API key is read from the environment variable ELEVENLABS_API_KEY or from the file
# ~/.elevenlabs_key. A scene is only sent again when its text, the voice or the model changes.
import argparse, base64, hashlib, html, json, os, re, shutil, subprocess, sys, tempfile, time, wave
import urllib.error, urllib.request

here = os.path.dirname(os.path.abspath(__file__))
photos = os.path.join(here, '..', 'auto-clicker')
docs = os.path.normpath(os.path.join(here, '..', '..'))


def read_narration():
    # narration.md: "## scene-id" followed by the spoken text of that scene
    narration = {}
    for block in re.split(r'^## +', open(os.path.join(here, 'narration.md'), encoding='utf-8').read(), flags=re.M)[1:]:
        name, _, text = block.partition('\n')
        narration[name.strip()] = ' '.join(text.split())
    return narration


def build_html(out):
    page = open(os.path.join(here, 'template.html'), encoding='utf-8').read()
    narration = read_narration()

    def say(m):
        if m.group(1) not in narration:
            sys.exit('narration.md has no "## %s" block' % m.group(1))
        return html.escape(narration[m.group(1)], quote=True)

    def img(m):
        own = os.path.join(here, m.group(1))          # a picture next to this script, else a photo of the manual
        with open(own if os.path.exists(own) else os.path.join(photos, m.group(1)), 'rb') as f:
            return 'data:image/jpeg;base64,' + base64.b64encode(f.read()).decode()

    page = re.sub(r'\{\{SAY:([\w-]+)\}\}', say, page)
    page = re.sub(r'\{\{IMG:([\w.-]+)\}\}', img, page)
    data = json.load(open(os.path.join(photos, 'data.json'), encoding='utf-8'))   # measured latency data of the manual
    page = re.sub(r'\{\{DATA:(\w+)\}\}', lambda m: json.dumps(data[m.group(1)]), page)
    ids = re.findall(r'<section class="scene[^>]*data-id="([\w-]+)"', page)
    unused = set(narration) - set(ids)
    if unused:
        print('warning: narration blocks without a scene:', ', '.join(sorted(unused)))
    with open(out, 'w', encoding='utf-8') as f:
        f.write(page)
    print('wrote %s (%d kB, %d scenes)' % (os.path.relpath(out), len(page) // 1024, len(ids)))
    return ids


# ---------------------------------------------------------------- narration with ElevenLabs

API = 'https://api.elevenlabs.io/v1'


def eleven(path, body=None):
    key = os.environ.get('ELEVENLABS_API_KEY')
    if not key:
        try:
            key = open(os.path.expanduser('~/.elevenlabs_key')).read().strip()
        except OSError:
            sys.exit('no ElevenLabs API key: set ELEVENLABS_API_KEY or put the key in ~/.elevenlabs_key')
    req = urllib.request.Request(API + path, headers={'xi-api-key': key, 'Content-Type': 'application/json'},
                                 data=None if body is None else json.dumps(body).encode())
    try:
        with urllib.request.urlopen(req, timeout=180) as r:
            data = r.read()
            return data if r.headers.get('Content-Type', '').startswith('audio') else json.loads(data)
    except urllib.error.HTTPError as e:
        try:
            detail = json.loads(e.read()).get('detail')
            detail = detail.get('message', detail) if isinstance(detail, dict) else detail
        except Exception:
            detail = ''
        sys.exit('ElevenLabs: HTTP %d for %s: %s' % (e.code, path.split('?')[0], detail or e.reason))
    except urllib.error.URLError as e:
        sys.exit('ElevenLabs: cannot connect: %s' % e.reason)


def tts_quota():
    try:
        s = eleven('/user/subscription')
        return s['character_limit'] - s['character_count'], s['character_limit']
    except SystemExit:           # the key may not have the permission to read the account
        return None, None


def tts_list():
    voices = eleven('/voices')['voices']
    print('%-24s %-22s %-12s %s' % ('name', 'voice id', 'category', 'description'))
    for v in sorted(voices, key=lambda v: (v.get('category', ''), v['name'])):
        lab = v.get('labels') or {}
        print('%-24s %-22s %-12s %s' % (v['name'][:24], v['voice_id'], v.get('category', ''),
              ', '.join(x for x in (lab.get('gender'), lab.get('age'), lab.get('accent'), lab.get('descriptive') or lab.get('description'), lab.get('use_case')) if x)))
    left, limit = tts_quota()
    if left is not None:
        print('characters left in this period: %d of %d' % (left, limit))
    print('narration.md has %d characters' % sum(len(t) for t in read_narration().values()))


def tts_build(ids, a):
    narration, out = read_narration(), a.narration
    wanted = [i for i in ids if i in narration and (not a.tts_scenes or i in a.tts_scenes.split(','))]
    voices = eleven('/voices')['voices']
    match = [v for v in voices if a.voice in (v['voice_id'], v['name'])] or [v for v in voices if v['name'].lower().startswith(a.voice.lower())]
    if len(match) != 1:
        sys.exit('voice "%s" %s; see --tts-list' % (a.voice, 'is not in this account' if not match else 'fits more than one voice: ' + ', '.join(v['name'] for v in match)))
    voice = match[0]
    os.makedirs(out, exist_ok=True)
    meta_file = os.path.join(out, 'made.json')       # what each file was made from, to send only the changed scenes
    meta = json.load(open(meta_file)) if os.path.exists(meta_file) else {}
    stamp = lambda i: hashlib.sha256('|'.join((voice['voice_id'], a.tts_model, narration[i])).encode()).hexdigest()
    todo = [i for i in wanted if meta.get(i) != stamp(i) or not os.path.exists(os.path.join(out, i + '.mp3'))]
    need = sum(len(narration[i]) for i in todo)
    left, limit = tts_quota()
    print('voice %s (%s), model %s: %d of %d scenes to make, %d characters%s' % (voice['name'], voice['voice_id'], a.tts_model, len(todo), len(wanted), need,
          '' if left is None else ', %d left in this period' % left))
    if left is not None and need > left:
        sys.exit('not enough characters left; use --tts-scenes to make a part of the scenes')
    for i in todo:
        k = ids.index(i)                     # the text of the neighbour scenes keeps the tone of voice continuous
        audio = eleven('/text-to-speech/%s?output_format=mp3_44100_128' % voice['voice_id'], {
            'text': narration[i], 'model_id': a.tts_model,
            'previous_text': narration.get(ids[k - 1], '') if k else '',
            'next_text': narration.get(ids[k + 1], '') if k + 1 < len(ids) else ''})
        with open(os.path.join(out, i + '.mp3'), 'wb') as f:
            f.write(audio)
        meta[i] = stamp(i)
        json.dump(meta, open(meta_file, 'w'), indent=1)
        print('  %-14s %5.1f s  (%d characters)' % (i, audio_length(os.path.join(out, i + '.mp3')), len(narration[i])), flush=True)
    print('narration files are in %s' % os.path.relpath(out))


# ---------------------------------------------------------------- MP4 rendering

# Runs in the page before its own scripts: replaces the clocks and timers with a
# simulated clock that only moves when __tick(ms) is called (once per video frame).
# CSS animations and transitions and SVG animations are paused and set to that time.
CLOCK_JS = r'''
(() => {
  let now = 0, seq = 1, rafs = [];
  const timers = new Map(), born = new WeakMap(), t0 = Date.now();
  performance.now = () => now;
  Date.now = () => t0 + now;
  window.setTimeout = (fn, d, ...a) => { timers.set(seq, { t: now + Math.max(0, +d || 0), fn, a }); return seq++; };
  window.setInterval = (fn, d, ...a) => { const e = Math.max(1, +d || 0); timers.set(seq, { t: now + e, fn, a, e }); return seq++; };
  window.clearTimeout = window.clearInterval = i => { timers.delete(i); };
  window.requestAnimationFrame = fn => { rafs.push(fn); return seq++; };
  window.cancelAnimationFrame = () => {};
  window.__tick = dt => {
    const target = now + dt;
    for (;;) {                                   // timers that are due, in time order
      let id = 0, best = null;
      for (const [i, t] of timers) if (t.t <= target && (!best || t.t < best.t)) { best = t; id = i; }
      if (!best) break;
      now = Math.max(now, best.t);
      if (best.e) best.t += best.e; else timers.delete(id);
      try { best.fn(...best.a); } catch (err) { console.error(err); }
    }
    now = target;
    const run = rafs; rafs = [];
    run.forEach(fn => { try { fn(now); } catch (err) { console.error(err); } });
    document.querySelectorAll('svg').forEach(s => { if (!s.ownerSVGElement) { s.pauseAnimations(); s.setCurrentTime(now / 1000); } });
    document.getAnimations().forEach(a => { if (!born.has(a)) born.set(a, now); a.pause(); a.currentTime = now - born.get(a); });
    return window.__done ? 1 : 0;
  };
})();
'''


class Browser:
    """Headless Chromium, driven with the DevTools protocol over a pipe (no extra Python packages)."""

    def __init__(self, exe, profile):
        to_r, to_w = os.pipe()          # we write commands, the browser reads them on fd 3
        from_r, from_w = os.pipe()      # the browser writes replies on fd 4
        cmd = 'exec "$0" "$@" 3<&%d 4>&%d' % (to_r, from_w)
        flags = ['--headless=new', '--remote-debugging-pipe', '--user-data-dir=' + profile, '--hide-scrollbars',
                 '--mute-audio', '--no-first-run', '--disable-extensions', '--force-color-profile=srgb']
        if os.environ.get('CHROME_NO_SANDBOX') or (hasattr(os, 'geteuid') and os.geteuid() == 0):
            flags.append('--no-sandbox')
        self.proc = subprocess.Popen(['sh', '-c', cmd, exe] + flags, pass_fds=(to_r, from_w),
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(to_r); os.close(from_w)
        self.w, self.r, self.buf, self.n, self.session, self.events = to_w, from_r, b'', 0, None, []

    def _read(self):
        while b'\0' not in self.buf:
            chunk = os.read(self.r, 1 << 20)
            if not chunk:
                sys.exit('the browser closed the connection (try CHROME_NO_SANDBOX=1 if it cannot start)')
            self.buf += chunk
        msg, _, self.buf = self.buf.partition(b'\0')
        return json.loads(msg)

    def call(self, method, **params):
        self.n += 1
        msg = {'id': self.n, 'method': method, 'params': params}
        if self.session:
            msg['sessionId'] = self.session
        os.write(self.w, json.dumps(msg).encode() + b'\0')
        while True:
            m = self._read()
            if m.get('id') == self.n:
                if 'error' in m:
                    sys.exit('browser: %s failed: %s' % (method, m['error'].get('message')))
                return m['result']
            self.events.append(m)

    def wait_event(self, name):
        while True:
            for m in self.events:
                if m.get('method') == name:
                    self.events.remove(m)
                    return m
            self.events.append(self._read())

    def js(self, expr, wait=False):
        r = self.call('Runtime.evaluate', expression=expr, returnByValue=True, awaitPromise=wait)
        if 'exceptionDetails' in r:
            sys.exit('page script failed: %s' % json.dumps(r['exceptionDetails'])[:600])
        return r['result'].get('value')

    def close(self):
        try:
            self.session = None
            self.n += 1
            os.write(self.w, json.dumps({'id': self.n, 'method': 'Browser.close'}).encode() + b'\0')
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()


def find(names, what):
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    sys.exit('--mp4 needs %s (looked for: %s)' % (what, ', '.join(names)))


def audio_length(path):
    out = subprocess.run(['ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', path],
                         capture_output=True, text=True).stdout.strip()
    try:
        return float(out)
    except ValueError:
        sys.exit('cannot read the length of %s' % path)


def build_mp4(page, ids, a):
    chrome = a.chrome or find(['chromium', 'chromium-browser', 'google-chrome-stable', 'google-chrome', 'chrome'], 'Chromium or Chrome')
    find(['ffmpeg'], 'ffmpeg'); find(['ffprobe'], 'ffprobe (part of ffmpeg)')
    first, last = 0, len(ids) - 1
    if a.scenes:
        m = re.fullmatch(r'(\d+)(?:-(\d+))?', a.scenes)
        if not m or not 1 <= int(m.group(1)) <= int(m.group(2) or m.group(1)) <= len(ids):
            sys.exit('--scenes wants N or N-M with numbers from 1 to %d' % len(ids))
        first, last = int(m.group(1)) - 1, int(m.group(2) or m.group(1)) - 1

    # narration files: <dir>/<scene id>.<wav|mp3|m4a|ogg|flac|opus>
    spoken = {}
    if a.narration:
        for i in ids[first:last + 1]:
            for ext in ('wav', 'mp3', 'm4a', 'ogg', 'flac', 'opus'):
                f = os.path.join(a.narration, i + '.' + ext)
                if os.path.exists(f):
                    spoken[i] = (f, audio_length(f))
                    break
        missing = [i for i in ids[first:last + 1] if i not in spoken]
        print('narration: %d of %d scenes have an audio file%s' % (len(spoken), last - first + 1,
              '' if not missing else ' (none for: %s)' % ', '.join(missing)))

    config = {'__range': [first, last], '__sceneDur': {i: d for i, (f, d) in spoken.items()}}
    if 'journey' in spoken:                      # the sequence diagram steps in about 17 s: stretch it to the narration
        config['__seqSlow'] = max(1.0, (spoken['journey'][1] - 2.5) / 17.0)
    w, h = round(a.height * 16 / 9 / 2) * 2, a.height
    tmp = tempfile.mkdtemp(prefix='video-draft-')
    silent, music = os.path.join(tmp, 'video.mp4'), os.path.join(tmp, 'music.wav')
    br = Browser(chrome, os.path.join(tmp, 'profile'))
    try:
        target = br.call('Target.createTarget', url='about:blank')['targetId']
        br.session = br.call('Target.attachToTarget', targetId=target, flatten=True)['sessionId']
        br.call('Page.enable')
        br.call('Emulation.setDeviceMetricsOverride', width=1280, height=720, deviceScaleFactor=h / 720, mobile=False)
        br.call('Page.addScriptToEvaluateOnNewDocument',
                source=''.join('window.%s = %s;\n' % kv for kv in ((k, json.dumps(v)) for k, v in config.items())) + CLOCK_JS)
        br.call('Page.navigate', url='file://' + os.path.abspath(page) + '?render')
        br.wait_event('Page.loadEventFired')

        enc = subprocess.Popen(['ffmpeg', '-y', '-loglevel', 'error', '-f', 'image2pipe', '-framerate', str(a.fps), '-c:v', 'mjpeg', '-i', '-',
                                '-c:v', 'libx264', '-preset', 'medium', '-crf', '18', '-pix_fmt', 'yuv420p', '-r', str(a.fps), silent],
                               stdin=subprocess.PIPE)
        print('rendering %dx%d at %d fps, scenes %d to %d of %d' % (w, h, a.fps, first + 1, last + 1, len(ids)))
        frames, began, step = 0, time.time(), 1000.0 / a.fps
        while True:
            done = br.js('__tick(%r)' % step)
            shot = br.call('Page.captureScreenshot', format='jpeg', quality=95, optimizeForSpeed=True)
            enc.stdin.write(base64.b64decode(shot['data']))
            frames += 1
            if frames % (a.fps * 10) == 0:
                sc = br.js('window.__timeline.length')
                print('  %4d s of video, scene %d of %d  (%.1f frames/s)' % (frames // a.fps, first + sc, len(ids), frames / (time.time() - began)), flush=True)
            if done:
                break
            if frames > a.fps * 3600:
                sys.exit('the page did not finish within one hour of video')
        enc.stdin.close()
        if enc.wait():
            sys.exit('ffmpeg failed while encoding the frames')
        seconds = frames / a.fps
        timeline = [(i, t / 1000.0) for i, t in br.js('window.__timeline')]

        # sound: music from the page (quieter while a narration file plays) + the narration files
        voice = [(spoken[i][0], t + 0.4, t + 0.4 + spoken[i][1]) for i, t in timeline if i in spoken]
        inputs, filters, mix = [], [], []
        # the page renders its own sound: the music (unless --no-music) and the tap sounds of the animations
        clicks = br.js('window.__clicks || []')
        pcm = base64.b64decode(br.js('renderMusic(%r, %s, %s, %s)' % (seconds, json.dumps([[b, e] for f, b, e in voice]), json.dumps(clicks),
                                     'false' if a.no_music else 'true'), wait=True))
        with wave.open(music, 'wb') as wv:
            wv.setnchannels(1); wv.setsampwidth(2); wv.setframerate(44100); wv.writeframes(pcm)
        inputs += ['-i', music]; mix.append('[1:a]')
        for f, b, e in voice:
            n = len(inputs) // 2 + 1
            inputs += ['-i', f]
            filters.append('[%d:a]aresample=44100,aformat=channel_layouts=mono,adelay=%d:all=1[v%d]' % (n, round(b * 1000), n))
            mix.append('[v%d]' % n)
    finally:
        br.close()

    out = a.mp4
    if mix:
        filters.append('%samix=inputs=%d:normalize=0:dropout_transition=0,alimiter=limit=0.95,aformat=channel_layouts=stereo[a]' % (''.join(mix), len(mix)))
        cmd = ['ffmpeg', '-y', '-loglevel', 'error', '-i', silent] + inputs + ['-filter_complex', ';'.join(filters), '-map', '0:v', '-map', '[a]',
               '-c:v', 'copy', '-c:a', 'aac', '-b:a', '192k', '-t', '%.3f' % seconds, '-movflags', '+faststart', out]
    else:
        cmd = ['ffmpeg', '-y', '-loglevel', 'error', '-i', silent, '-c', 'copy', '-movflags', '+faststart', out]
    if subprocess.run(cmd).returncode:
        sys.exit('ffmpeg failed while adding the sound')
    shutil.rmtree(tmp, ignore_errors=True)
    print('wrote %s (%d:%02d, %.1f MB, %s)' % (os.path.relpath(out), seconds // 60, seconds % 60, os.path.getsize(out) / 1e6,
          ' + '.join((['music'] if not a.no_music else []) + ['%d tap sounds' % len(clicks)] + (['narration'] if voice else []))))


def main():
    ap = argparse.ArgumentParser(description='Build the explainer video draft: an HTML page, and optionally an MP4 file.')
    ap.add_argument('html', nargs='?', default=os.path.join(docs, 'video-draft.html'), help='output page (default: docs/video-draft.html)')
    ap.add_argument('--mp4', nargs='?', const=os.path.join(docs, 'video-draft.mp4'), metavar='FILE',
                    help='also render the page to an MP4 file (default: docs/video-draft.mp4)')
    ap.add_argument('--fps', type=int, default=30, help='frames per second of the MP4 (default: 30)')
    ap.add_argument('--height', type=int, default=1080, help='height of the MP4 in pixels, 16:9 (default: 1080; 720, 1440 and 2160 are also common)')
    ap.add_argument('--narration', metavar='DIR', help='directory with one audio file per scene: <scene id>.wav (or mp3, m4a, ogg, flac, opus)')
    ap.add_argument('--tts', action='store_true', help='make the narration files with ElevenLabs (into --narration, default: voice/ next to this script) and use them for --mp4')
    ap.add_argument('--voice', metavar='NAME', help='ElevenLabs voice for --tts: name or voice id (see --tts-list)')
    ap.add_argument('--tts-model', default='eleven_multilingual_v2', metavar='ID', help='ElevenLabs model (default: eleven_multilingual_v2)')
    ap.add_argument('--tts-scenes', metavar='ID,ID', help='only these scene ids for --tts, for a test of a voice')
    ap.add_argument('--tts-list', action='store_true', help='list the ElevenLabs voices of the account and the characters left, then stop')
    ap.add_argument('--no-music', action='store_true', help='MP4 without the background music')
    ap.add_argument('--scenes', metavar='N[-M]', help='render only these scenes (1 = first), for a quick check')
    ap.add_argument('--chrome', metavar='PATH', help='Chromium or Chrome program to use')
    a = ap.parse_args()
    if a.tts_list:
        return tts_list()
    ids = build_html(a.html)
    if a.tts:
        if not a.voice:
            sys.exit('--tts needs --voice NAME (see --tts-list)')
        a.narration = a.narration or os.path.join(here, 'voice')
        tts_build(ids, a)
    if a.mp4:
        build_mp4(a.html, ids, a)


if __name__ == '__main__':
    main()
