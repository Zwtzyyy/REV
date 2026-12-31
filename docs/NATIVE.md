# Native application development

For new apps, use the [`app` and `view` syntax](UI.md). The functions below are
the older, lower-level way.

## Windows desktop

Use `rev build --windowed main.rev -o main.exe` to build a Win32 desktop
program without a console. Omit --windowed to see diagnostics.

- Create a window with `ui_window(title, width, height)`. Add controls with
  `ui_label` and `ui_button` using (window, text, x, y, width, height).
- Use `ui_style(id, foreground, background, font_pixels, weight)` for a
  label or button. Colors use 0xRRGGBB. Use 6–256 pixels and weights 1–1000.
- Call `ui_layout(window, design_width, design_height)` after creating
  controls. Resizing scales their rectangles and styled fonts proportionally
  to the corresponding client dimensions. This is a fixed design canvas,
  with images fitted to their rectangles using the original aspect ratio.
- `ui_pixels(label, bytes, width, height)` copies a top-down BGRX image.
  Each pixel has blue, green, red and one unused byte. Maximum 4096 per side.
- `ui_poll()` waits for a message. Handle a positive control ID, ignore
  zero and stop on -1. Keep all UI operations on the window thread.
  The runtime shares one queue and supports 255 IDs per process.
  Only one top-level window per app is recommended.

## Sound

Windows only. One song plays at a time, on a thread of its own, through the
decoders Windows has: MP3, FLAC, M4A, AAC, WMA and WAV.

| Call | |
|---|---|
| `audio_play(path)` | `bool`: false if it cannot be played; replaces the song that plays |
| `audio_pause()`, `audio_resume()`, `audio_stop()` | |
| `audio_seek(seconds)`, `audio_position()`, `audio_length()` | `float` seconds |
| `audio_volume(percent)` | 0 to 100, in steps that sound even |
| `audio_level()` | `float`: how loud it is now, 0 to 1 |
| `audio_playing()`, `audio_ended()` | `bool` |
| `audio_info(path, what)` | `str`, empty if the file does not say: `title artist album track seconds cover` |

`audio_info` reads the file itself and does not play it. For `cover` it gives `yes`
if there is one, and `image(path)` shows it. Songs follow the user to another
speaker or headphones. There is no gapless playback yet, and Ogg tags are not read.

`pick_folder(title)` opens the system's window for choosing a folder and gives an
`Option[str]`. On Linux it needs `zenity` or `kdialog`, which most desktops have.

## Compute

`gpu_device()` initializes OpenCL on demand and returns the selected GPU
name, or an empty string. `render_julia(w, h, a, b, palette, gpu)` returns
a Result[str] containing BGRX bytes. Width and height must be 1–4096.
The constant is (a + bi) / 4096 with each integer between -8192 and 8192.
Choose 0 for coral, 1 for mint or 2 for iris. Passing false chooses CPU.
Passing true requests OpenCL and returns an error on failure. The app can
choose to retry on CPU. The current backend provides this one fixed-point
kernel. Arbitrary user-defined GPU kernels are future work.

## Binary data and synchronization

`pack_u32_le(n)` returns four little-endian bytes and panics outside
0 through 4294967295. `read_u32_le(bytes, offset)` returns Option[int],
including none for negative or truncated reads. Treat these strings as
binary buffers. Text operations may require UTF-8.

Atomic and channel IDs are opaque and share a synchronized slot table.
Release each once, after joining workers. Invalid, stale and wrong-kind IDs
panic. Atomic addition checks signed overflow. Sending to a closed channel
panics. A closed channel drains queued messages before yielding none.
The table lock serializes independent operations and receivers still poll
when empty. This implementation favors lifetime checks over lock-free access.
See [OS components](SYSTEMS.md) for freestanding targets.

### Native gradients on Windows

After ui_style, call `ui_surface(id, 0x5e38bd, 0x156c84, 16)` to draw a horizontal
gradient with a corner radius in pixels. Call ui_style again to reset it.
Only programs using this API link Windows GradientFill.

[Optional HTML and CSS via WebView2](WEBVIEW.md)
