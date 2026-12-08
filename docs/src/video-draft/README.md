# Source of the explainer video draft

`video-draft.html` is a self-playing page (20 scenes, optional narration and music) that
is screen-recorded to make the explainer video. It is generated and is not kept in git.
Build it, then open it in a browser:

    python3 docs/src/video-draft/build.py        # writes docs/video-draft.html

- `template.html`: the page (HTML, CSS, JS). Each scene is one `<section class="scene">`.
- `narration.md`: the spoken text, one `## <scene id>` block per scene.
- `build.py`: fills in the narration and embeds the photos, so the output is one file.
- Photos come from `../auto-clicker/*.jpg`; the template refers to them as `{{IMG:name.jpg}}`.
  A picture with that name in this directory wins (`part_*.jpg`: cut-outs of those photos for the parts list).
- The histogram shows the measured taps of `../auto-clicker/data.json` (`{{DATA:down}}`).

## Editing a scene

    <section class="scene" data-id="intro" data-t="9" data-cap="..." data-say="{{SAY:intro}}">

- `data-id`: name of the scene, and of its block in `narration.md`.
- `data-t`: minimum time on screen in seconds. With the voice on, the scene also waits
  until the narrator has finished.
- `data-cap`: the caption at the bottom of the frame (empty: no caption).
- `data-fn`: optional name of a JS function in `fns` that starts when the scene appears.
- `data-click`: optional tap sounds, `"0.9:1.8"` = at 0.9 s, repeated every 1.8 s; `"3,4,5,6:8"` = four taps
  in each 8 s cycle. Set it to the moments when a tap lands in the animation of the scene.

Scenes play in document order: move a `<section>` to reorder, delete it to cut.
To add a scene, copy a similar one, give it a new `data-id` and add a `## <id>` block to
`narration.md`. The stage is 1280 × 720 and scales to the window.

The fire-and-forget, closed-loop, wiring and sequence figures are copies from
`../auto-clicker/template.html`. A change there does not arrive here automatically.

## MP4 file for upload

    python3 docs/src/video-draft/build.py --mp4                    # writes docs/video-draft.mp4 (1080p, 30 fps)
    python3 docs/src/video-draft/build.py --mp4 --scenes 4-5       # only scenes 4 and 5, for a quick check
    python3 docs/src/video-draft/build.py --mp4 --narration voice/ # with a spoken track

This needs Chromium (or Chrome) and ffmpeg. A headless browser plays the page on a
simulated clock and every frame goes to ffmpeg, so the result does not depend on the
speed of the computer. A full render takes several minutes. The MP4 is not kept in git.

- The music and the tap sounds are the same as in the page. `--no-music` leaves the music out.
- The browser voice cannot be recorded this way. For a spoken track, record (or generate)
  one audio file per scene and name it after the scene id: `intro.wav`, `hack.mp3`, ...
  (the ids are the headings of `narration.md`). Give the directory to `--narration`.
  A scene stays on screen until its file has ended, and the music gets quieter under it.
  Scenes without a file keep their normal length.
- `--height 720`, `--height 1440` or `--height 2160` change the size; `--fps` the frame rate.
- `build.py --help` lists all options.

### Narration with ElevenLabs

    python3 docs/src/video-draft/build.py --tts-list                 # voices of the account, characters left
    python3 docs/src/video-draft/build.py --tts --voice Chris        # voice/<scene id>.mp3 for every scene
    python3 docs/src/video-draft/build.py --tts --voice Chris --mp4  # ... and the MP4 with that voice

`--tts` sends the text of `narration.md` to the ElevenLabs text-to-speech service. The API key
comes from the environment variable `ELEVENLABS_API_KEY` or from the file `~/.elevenlabs_key`
(permissions of the key: Text to Speech, Voices: read, User: read). A scene is only sent again
when its text, the voice or the model changes. The files in `voice/` are not kept in git.
`--tts-scenes hook,intro` makes only these scenes, for a test of a voice.

## Playing and recording

- Start screen: voice + music, voice only, music only or silent.
- Keys: `←` `→` scene, `Space` pause, `N` voice, `M` music, `S` narration script, `H` hide the key hint.
- `video-draft.html#5` starts at the sixth scene (the count starts at 0).
- `video-draft.html?end#5` skips the start screen and shows the scene with its animations finished (layout check).
- The voice is the speech synthesis of the browser, so it depends on the browser and the OS.
  The music is generated in the page; there is no audio file.
- To record: full screen at 1080p or more, with a screen recorder that also takes the system audio.
