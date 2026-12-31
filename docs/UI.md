# UI: `app` and `view`

For Windows and Linux. The syntax is new and may change.

```rev
view counter(label: str, mut n: int) {
    row(gap: 12) {
        text("{label}: {n}", size: 20, grow: 1)
        button("Add", fill: 0x2f5d50, animate: 200) {
            hover(scale: 1.06)
            press(scale: 0.95)
            on click { n += 1 }
        }
    }
}

fn main() {
    var apples = 0
    app("Shop", width: 500, height: 300, pad: 24) {
        counter("Apples", mut apples)
    }
}
```

## How it works

The body of `app` is ordinary code that describes the window. It runs once at
the start and again after something happens: a click, a key, typing, a tick or
a resize. State is ordinary variables, and handlers change them directly.
There are no callbacks, bindings or lifetimes, and the usual ownership rules
apply.

Between runs the program sleeps. The runtime remembers every element, so it
moves things from their old look to the new one by itself.

- `break` inside `app`, outside any loop of your own, closes it. The program
  then continues after the block.
- `view` is `fn` for code that shows elements. Pass state it changes as `mut`.
- Use `if`, `for`, `match` and variables anywhere in between.
- A list being walked by `for` cannot change. Note what to change in a variable
  and do it after the loop.

## Elements

| Element | What it does |
|---|---|
| `column` | children top to bottom; also how `app` itself lays out |
| `row` | children left to right |
| `stack` | children on top of each other |
| `grid(columns: 3)` | equal columns, filled row by row |
| `scroll` | a column that scrolls when it does not fit; fills free space |
| `text(value)` | any printable value; wraps, or is cut to `lines` |
| `button(label)` | the label is optional; children are laid out as a row |
| `input(mut name)` | edits a `str` variable; `hint` shows while it is empty; `lines: 5` makes it five lines high |
| `slider(mut volume)` | changes an `int` or `float` between `min` (0) and `max` (1), in jumps of `step` |
| `canvas` | free drawing, see below |
| `space()` | takes up free space |
| `image("sky.jpg")` | a bundled file or one on disk; PNG, JPEG and on Windows whatever else it can open; a song shows its cover |
| `icon("M4 12h16")` | an SVG path, so icons from most icon sets can be pasted in |

`column`, `row` and the others may drop empty parentheses: `row { ... }`.

### Long lists

```rev
scroll {
    for i in rows(len(songs), height: 56) {
        text(songs[i].title)
    }
}
```

`rows` makes only the rows that can be seen, so a list of ten thousand is as
quick as one of ten. Every row has the same height, and the `gap` of the `scroll`
goes between them. Other elements can come before and after it. A `scroll` can
have one `rows`, directly inside it. The scroll bar can be dragged.

## Properties

Sizes are in pixels at 100% display scaling. Times are in milliseconds.
Numbers may be `int` or `float`.

| | |
|---|---|
| Size | `width`, `height`, `max_width`, `grow` (share of free space) |
| Spacing | `gap`, `pad`, `pad_x`, `pad_y` |
| Position | `align` (across): `start center end stretch`; `justify` (along): `start center end between` |
| Text | `font`, `size`, `weight` (1 to 999), `color`, `lines`, `spacing` (between letters), `leading` (line height, as a multiple of `size`), `italic`, `underline` |
| Slider | `track` (thickness), `knob` (size, 0 for none), `fill` (the track), `color` (the filled part and knob) |
| Image | `fade` (time to blend into another picture); `fit`: `cover contain stretch`; `art`: `none pixel ascii`; `cell`, `chars` |
| Icon | `size`, `box` (size of the drawing, 24 if left out), `stroke` (line width, 0 to fill the shape) |
| Look | `fill`, `to` (gradient end), `angle` (0 is left to right, 90 is top to bottom), `radius`, `border`, `border_color`, `shadow`, `shadow_color`, `opacity` |
| Transform | `x`, `y` (shift without moving neighbours), `scale`, `rotate` (degrees) |
| Motion | `animate`, `delay`, `ease`: `linear smooth out spring bounce` |
| Screen readers | `label`, `checked` (see [below](#screen-readers)) |
| Other | `style`, `float`, `drag`, `key`, `disabled` (button, input, slider), `live` (app, canvas) |

Colors are `0xRRGGBB` or `0xAARRGGBB`. `none`, or -1 in a variable, means no
color. `0x00RRGGBB` is the same number as `0xRRGGBB`, so it is solid.

In a `stack`, `align` is across and `justify` is down. On `text`, `align`
places the lines within its own width.

`font` and `color` pass down to everything inside an element that does not set
its own.

`float: true` takes an element out of the layout and draws it on top of
everything, starting at its parent's top left corner. Move it with `x` and `y`.
Menus, tooltips and dialogs are floats.

## Your own look

Nothing about the look is fixed. An app that sets nothing gets flat greys and
the font of the system. `font: "monospace"`, `"serif"` and `"sans-serif"` work on
every system. Name a set of properties once and use it anywhere:

```rev
style pill(height: 42, pad_x: 22, radius: 21, fill: 0x202020, animate: 180) {
    hover(fill: 0x000000)
    press(scale: 0.94)
}
style main_pill(style: pill, fill: 0xf3efe6, color: 0x111111)
```

Then `button("Play", style: main_pill, width: 120)`. A style can build on
another one, and an element's own properties always win. Styles are not tied to
one kind of element, and properties that mean nothing to an element are ignored.
Put them in a file and `import` it to share a look between apps.

### Files inside the program

```rev
bundle "fonts/newsreader.woff2"
bundle "wallpapers"
```

`bundle` goes outside functions, like `import`. It copies a file, or a whole
folder, into the exe. The path is relative to the source file, and the program
uses the same path: `image("wallpapers/1.jpg")`. Bundled TTF, OTF, WOFF and WOFF2
fonts can be used by family name, as in `font: "Newsreader"`. `.woff` and `.woff2`
files are unpacked while building. Check the licence of a font before you ship it.

### Pictures as text

`image("sky.jpg", art: ascii, cell: 8)` draws the picture with letters 8 pixels
high. `chars: " .:#"` picks the letters from dark to bright, `color` makes them
all one color, and `fill` replaces the dim picture behind them. `art: pixel` gives
dithered blocks instead. Both are worked out once, so they cost nothing while
the window is still.

### A window without a frame

`app("Name", frame: none, radius: 20, border: 2)` leaves out the Windows title
bar and draws the corners you ask for. Add `drag: true` to the part that should
move the window, and call `app_minimize()`, `app_maximize()` and `app_close()`
from your own buttons. The edges still resize, and a maximized window drops its
corners and border. `app_maximized()` and `app_focused()` tell you the state.

## Motion

`animate: 300` makes every later change of an element's look, size and position
take 300 ms. Changing direction half way continues from where it is.

These go inside an element's block and set look and transform properties:

- `hover(...)`, `press(...)`, `focus(...)`: while that is the case. They move
  over 140 ms unless `animate` says otherwise.
  Inside a button, or anything with `on click`, the parts react together with it.
- `enter(...)`: where a new element starts from, as in `enter(opacity: 0, y: 20)`.
- `leave(...)`: where an element goes once it is no longer shown, as in
  `leave(opacity: 0, x: 40)`. It takes `animate`, or 260 ms. It gives up its place
  at once, so the others can glide together, and it can no longer be clicked. If
  what it is in goes too, that one's `leave` counts.
- `loop(..., time: 900)`: goes there and back for ever. `back: false` starts over
  each time instead, and `ease` sets the pace.

Elements are matched between runs by where they are in the code, then by order.
In a list that can be filtered or sorted, give each item a `key` so it glides
with its content.

`image(cover, fade: 400)` blends from the old picture to the new one when `cover`
changes.

If the user has turned animations off in Windows, changes are immediate.

## Events

| | |
|---|---|
| `on click { }` | in any element except `input` and `app` |
| `on double_click { }`, `on right_click { }` | the same |
| `on drag { }` | the pointer moved while held down on an element |
| `on drop { }` | it was let go after a drag, or a `slider` was |
| `on change { }` | in an `input` or `slider` |
| `on submit { }` | in an `input`; Enter, or Ctrl+Enter with several lines |
| `on key("ctrl+s") { }` | anywhere; while typing in an `input` only F keys and Ctrl shortcuts that typing does not use |
| `on tick(1000) { }` | repeats while it is part of the window |

Keys are a letter, digit, `space enter escape left right up down home end
pageup pagedown delete backspace f1`…`f12`, after any of `ctrl+`, `alt+`,
`shift+` in that order. The keyboard's `media_play media_next media_previous
media_stop` work while the window is focused. Tab moves between buttons and inputs, and Space or
Enter presses the focused button.

A slider reached with Tab moves with the arrow keys, Home and End.

`drag_x()` and `drag_y()` are how far the pointer moved since the last `on drag`.
`pointer_x()` and `pointer_y()` are where it is inside the element they are written
in, and `app_pointer_x()` and `app_pointer_y()` where it is in the window. Moving
the pointer alone does not run the body again.

```rev
column(x: left, y: top, width: 80, height: 80, fill: 0x446688) {
    on drag {
        left += drag_x()
        top += drag_y()
    }
    on right_click {
        menu = true
        menu_x = app_pointer_x()
        menu_y = app_pointer_y()
    }
}
if menu {
    # Clicking anywhere else closes it.
    stack(float: true, width: app_width(), height: app_height()) { on click { menu = false } }
    column(float: true, x: menu_x, y: menu_y, fill: 0x303030) {
        leave(opacity: 0)
        button("Copy") { on click { menu = false } }
    }
}
```

## Canvas

```rev
canvas(height: 200, live: true) {
    circle(100 + 50.0 * sin(app_time()), 100, 20, color: 0xe8a15a)
    line(0, 0, 200, 200, color: 0x80ffffff, width: 2)
    triangle(0, 0, 50, 0, 25, 40, color: 0xff7a9c)
}
```

`live: true` runs the whole `app` body again for every frame, up to 60 times a
second. Use it only for drawing that needs it. `app_time()` is in seconds.
`app_width()` and `app_height()` are the window's size.

## Screen readers

On Windows, Narrator, NVDA and other assistive programs can read and use an app. Text,
buttons, inputs, sliders, scrolls and anything with `on click` are there without any
work. A control is called what it says: the text in it, the `hint` of an `input`, or
the text right before an `input` or `slider`. What only has a picture needs a `label`:

```rev
button("", label: "Close") { icon("M6 6 18 18M18 6 6 18") }
image("cat.jpg", label: "A sleeping cat")
row(checked: done) { on click { done = not done } text("Buy milk") }
```

`checked` makes something you click a check box. A `label` on a `row` or `column` names
the group. `rev inspect --click` also takes a label. None of this runs until an
assistive program asks about the window.

Not covered: a long list made with `rows` only offers the rows near those in view, text
that changes is not read out by itself, and on Linux there is no support yet.

## Changing an app while it is open

`rev run --live main.rev` updates the open window each time you save. The app keeps
its variables, its place on the screen and how far it was scrolled. It covers every
`var` and `mut` that the `app` block uses.

- A variable starts fresh if you change its type or its first value, or if it holds a
  running `Task`.
- If the code has a mistake, or the new version stops before it shows a window, the
  old one stays open. After a crash while starting it takes up to five seconds
  before the old one reacts again.
- It is a new program that takes over from the old one. Code before `app` runs again,
  code after it does not run for the old one, and music and tasks stop.
- `rev build` puts none of this in your exe.

## Checking an app without looking at it

`rev inspect main.rev` runs the app without showing a window, prints each
element with its position and state, and exits. Time is simulated, so the same
steps give the same result. This is meant for tests and AI agents.

```powershell
rev inspect main.rev --click Add --click Add --wait 300 --shot after.png
```

`--right-click`, `--double-click` and `--drag volume=80,0` work the same way.
`--scroll songs=400` scrolls the list that something is in. `--pick <folder>` answers
`pick_folder`. Sound is silent and follows the simulated time.
`--click` and `--hover` also accept an element's `key`, which helps with icons.
`OVERFLOWS` marks an element that sticks out of its parent, and `UNNAMED` a control
that a screen reader has no name for.

`--state <file>` starts with the variables in that file and saves them there at the
end, so that you can go on from where the last `rev inspect` stopped, also after an edit.

## Cost

REV does its own drawing: shapes, fonts, text and pictures, without Direct2D or
DirectWrite. Only the parts that change are redrawn, in strips that go straight
to the screen, so there is no copy of the window in memory.
Measured with `bench/view_window.ps1` on one Windows x64 machine, 31 December 2026:

| | Peak working set | Peak private | CPU, of one core |
|---|---:|---:|---:|
| One button | 8.5 MB | 2.0 MB | 0% |
| `examples/motion.rev`, 1080 by 720 | 13.7 MB | 2.6 MB | about 1% with small loops, 8% with live 3D |
| Six pages, a full-window picture, ten thumbnails and two fonts, 1120 by 700 | 16.0 MB | 4.5 MB | 0% when still |

Private memory is what the app itself uses. The rest of the working set is
Windows' own code, mostly shared with other programs: an empty window already
takes about 7 MB. An app that has an `input` loads Windows' typing support, about
5 MB more.

An opaque picture costs 1.5 bytes for every pixel it covers on screen, whatever
the size of the file, and a see-through one 4. ASCII and pixel art only store
their cells. Progressive JPEGs need several MB more while they load, so save them
as baseline. Windows is only asked to read what is neither PNG nor ordinary JPEG.

## Languages

Text needs no settings. REV finds a font for each script and handles right to
left, joined and stacked letters, accents and colour emoji. `tests/languages.rev`
shows them all: Latin, Greek, Cyrillic, Arabic, Hebrew, the Indian scripts,
Sinhala, Thai, Lao, Khmer, Burmese, Tibetan, Chinese, Japanese, Korean, Ethiopic,
Mongolian and many smaller ones. They were compared by eye with DirectWrite.
A language needs a font on the PC or in a `bundle`. Mongolian runs sideways, not
down. The smaller scripts of South and Southeast Asia may get rare letter
combinations wrong, and Nastaliq fonts are not tested.

## Not there yet

Multiple windows, blur, perspective transforms, vertical sliders, dropping files
onto a window, right to left layout, and screen readers on Linux.
