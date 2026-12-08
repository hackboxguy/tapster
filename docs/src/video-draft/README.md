# Source of the explainer video draft

`video-draft.html` is a self-playing page (20 scenes, optional narration and music) that
is screen-recorded to make the explainer video. It is generated and is not kept in git.
Build it, then open it in a browser:

    python3 docs/src/video-draft/build.py        # writes docs/video-draft.html

- `template.html`: the page (HTML, CSS, JS). Each scene is one `<section class="scene">`.
- `narration.md`: the spoken text, one `## <scene id>` block per scene.
- `build.py`: fills in the narration and embeds the photos, so the output is one file.
- Photos come from `../auto-clicker/*.jpg`; the template refers to them as `{{IMG:name.jpg}}`.

## Editing a scene

    <section class="scene" data-id="intro" data-t="9" data-cap="..." data-say="{{SAY:intro}}">

- `data-id`: name of the scene, and of its block in `narration.md`.
- `data-t`: minimum time on screen in seconds. With the voice on, the scene also waits
  until the narrator has finished.
- `data-cap`: the caption at the bottom of the frame (empty: no caption).
- `data-fn`: optional name of a JS function in `fns` that starts when the scene appears.

Scenes play in document order: move a `<section>` to reorder, delete it to cut.
To add a scene, copy a similar one, give it a new `data-id` and add a `## <id>` block to
`narration.md`. The stage is 1280 × 720 and scales to the window.

The fire-and-forget, closed-loop, wiring and sequence figures are copies from
`../auto-clicker/template.html`. A change there does not arrive here automatically.

## Playing and recording

- Start screen: voice + music, voice only, music only or silent.
- Keys: `←` `→` scene, `Space` pause, `N` voice, `M` music, `S` narration script, `H` hide the key hint.
- `video-draft.html#5` starts at the sixth scene (the count starts at 0).
- `video-draft.html?end#5` skips the start screen and shows the scene with its animations finished (layout check).
- The voice is the speech synthesis of the browser, so it depends on the browser and the OS.
  The music is generated in the page; there is no audio file.
- To record: full screen at 1080p or more, with a screen recorder that also takes the system audio.
