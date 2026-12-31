# REV for VS Code

- Errors while you type, from the compiler itself, also in imported files
- Suggestions for elements, properties, their values, built-in and your own functions
- Hover, go to definition, outline, parameter hints, colour pickers and formatting
- **Debug** (F5): breakpoints, stepping, the call stack and your variables as REV
  shows them. It stops where a mistake such as a bad index happens.
- **Run live** keeps the app open and updates it each time you save
- **Run**, **Test** and **Build an exe** in the editor's play menu. Ctrl+F5 runs.
- **REV: Show a picture of the app** draws your app next to the code and again after
  each save. It runs the program without a window, so what it does to files is real.

It looks for `rev` on PATH, then in `target/release` of the open folder. To use
another one, set `rev.path`. In a folder you have not trusted only colours and
snippets work.

## Debugging

Click left of a line to set a breakpoint, then press F5. Lists, maps, structs and enums
open up, numbers and `bool` can be changed, and hovering or watching takes names such as
`songs[2].name`. Debugging needs `gdb`: most GCC downloads for Windows include it, and
Linux has it as a package. Set `rev.gdb` if it is not on PATH. `input(...)` reads nothing
while debugging unless a `launch.json` names a file: `"input": "typed.txt"`.

## Install

```powershell
python tools/vsix.py
code --install-extension target/rev-vscode.vsix
```

## Test

`node test/debug.js path/to/rev` tests debugging without VS Code.

`test/index.js` runs in a VS Code of its own. Set `REV_TEST_EXE` to rev.exe and
start `Code.exe --extensionDevelopmentPath=<this folder>
--extensionTestsPath=<this folder>/test/index.js --user-data-dir=<empty folder>`.
