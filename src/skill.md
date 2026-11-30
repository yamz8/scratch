---
name: scratch
description: |
  Read or change the Scratch note, the one note that stays on the Omarchy
  desktop. Use when asked to remember something, jot a note, show the
  scratchpad, or read what was left there.
---

# Scratch

Scratch keeps one note. The window and these commands share it, and a save
shows up in an open window. The note is plain text. It is not a document the
person already has; `scratch path` prints where it lives.

No command except `scratch open` needs a display. Do not wait on `scratch open`.

## Commands

- `scratch show` prints the note exactly. `scratch show --json` prints
  `{"ok","path","words","text"}`.
- `scratch set` replaces the note with stdin. Pipe the text. Do not run it
  with a terminal, or it refuses rather than wiping the note.
- `scratch append` adds stdin to the end, with a newline before it when the
  note does not already end on one.
- `scratch clear --yes` discards the note. Without `--yes` it refuses when
  the note is not empty.
- `scratch path` prints the file.
- `scratch open` opens the window on the person's desktop.

Every command takes `--json`, exits 0 on success and 1 on failure, and writes
errors to stderr.
