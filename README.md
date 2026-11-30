# Scratch

![Scratch, with a note that is still there](docs/screenshot.png)

One note. It saves itself as you type, and it is still there the next time you open Scratch. The window and the `scratch` command share that note. It never touches a file you already have.

The note lives at `~/.local/share/scratch/note.txt`.

## Shortcuts

| Key | Action |
| --- | --- |
| `F1`, `Ctrl+?` | Show or hide the shortcuts |
| `Ctrl+W` | Close |
| `Ctrl+Q` | Quit |

Quit asks first when the note could not be saved. Escape stays, which loses nothing.

## From the command line

These need no display. Each takes `--json`, exits 0 on success and 1 on failure, and writes errors to stderr.

| Command | Action |
| --- | --- |
| `scratch show` | Print the note |
| `scratch path` | Print the note's path |
| `scratch set` | Replace the note with stdin |
| `scratch append` | Add stdin to the end of the note |
| `scratch clear --yes` | Discard the note |
| `scratch open` | Open the window |
| `scratch skill install` | Install the agent skill |

`set` and `append` refuse a terminal, so a bare `scratch set` cannot wipe the note. An open window picks up a command's save.

## Build

```sh
bin/build
bin/test
cmake --install build --prefix ~/.local
```

Needs Qt 6 (base, declarative, svg, wayland) and CMake.

## License

MIT. Starter files from the Omarchy app templates, Copyright (c) David Heinemeier Hansson, under the same license.
