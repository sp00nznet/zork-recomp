# Roadmap

From the gaps in [docs/zrecomp.md](docs/zrecomp.md) and
[docs/dos.md](docs/dos.md), and the README's notes on other games.

## Next

- `split_window` and `set_window` for the V3 stories that use the upper
  window (Seastalker's sonar); today they are no-ops.
- A second story through zrecomp; then zrecomp moves into its own
  repository (`zrecomp`, like swfrecomp).
- Part B: a raw-key line editor for non-Windows terminals (today they use
  cooked input), and M2's command-line switches passed through.

## Later

- Z-machine versions 1–2 (the earliest Zork I releases) and 4–5 (A Mind
  Forever Voyaging, Trinity, Border Zone, Beyond Zork): additions to the
  decoder and runtime, with the upper window and timed input V4+ needs.
- Version 6 (Zork Zero, Shogun, Journey, Arthur), which needs graphics.
- Sound effects, ignored today.

## Out of scope

- Shipping Zork I's files (the story file, `ZORK1.COM`) or anything
  generated from them (lifted C, disassembly): you build from your own copy.
- Running the original interpreter, natively or in DOSBox.
