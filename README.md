# Grok Movie Maker

![Grok Movie Maker](screenshot.png)

Grok Movie Maker chains Grok Imagine clips into one movie. Each new piece is a priced choice: extend the last two seconds with grok-imagine-video, start from the last frame with grok-imagine-video-1.5, grok-imagine-video-1.5-lite, or grok-imagine-video, or pin a start still and an end still with grok-imagine-video-1.5. The app shows the estimate before it spends anything, then appends only the new seconds.

The starting still and the ending still are chosen in the fields before generating, and shown there. The starting still is the last frame of the movie once there is one; the ending still is only needed to end on a still. A choice that is waiting for a still is greyed out and says which. Each segment keeps copies of its stills in the project's `stills/` folder, so making it again uses the same ones unless you choose others. Pick how the next piece is made, then press Generate. Any segment can be made again: click it in the list and its prompt, seconds and choice come back into the fields, and the button becomes Regenerate. The new clip takes its place, starting from the movie as it is ahead of that segment; a first segment that started from a clip asks for that clip again. Segments after it stay as they are, so the picture can jump where they meet. The clip it replaces is kept in the project's `replaced/` folder. Add, beside Segments, goes back to a new segment at the end.

The resolution is chosen when the project is created and stays fixed. The first still or clip sets the frame. A clip can drop the audio Grok returns. MP3 and M4A clips can score the whole movie. They are joined in the order you add them, and a silence gap can sit between two clips. The track is trimmed to the picture, and a segment that would run past it asks you first instead of blocking.

Projects are saved under `Movies/Grok Movie Maker/`. The API key stays on this machine, in `~/.config/grok-movie-maker/api-key`, or in `XAI_API_KEY`. It is never written into the project. Calls use prepaid API credits.

| Shortcut | Action |
| --- | --- |
| Ctrl+N | New project |
| Ctrl+O | Open a project |
| Ctrl+1 | Extend the last 2 seconds |
| Ctrl+2 | Image to video, Grok Imagine 1.5 |
| Ctrl+3 | Image to video, Grok Imagine 1.5 lite |
| Ctrl+4 | Image to video, Grok Imagine |
| Ctrl+5 | Start on one still and end on another |
| Ctrl+E | Export |
| Ctrl+M | Add a soundtrack clip |
| Ctrl+G | Add silence |
| Ctrl+K | API key |
| Ctrl+P | Play the movie with its soundtrack, from the start |
| Space | Pause or resume the movie |
| Ctrl+Z | Undo the last segment |
| Ctrl+Shift+Z | Redo |
| F1 | Show or hide the shortcuts |
| Ctrl+? | Show or hide the shortcuts |
| Ctrl+Q | Quit |

`grok-movie-maker estimate --resolution 720p --seconds 6 --json` prints the prices without a window. `grok-movie-maker export PROJECT_DIR MOVIE.mp4` writes the movie. ffmpeg is required.
