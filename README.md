# Zork I — Static Recompilation

Static recompilation of **Zork I: The Great Underground Empire** (Infocom,
1980), release 88 / serial 840726, to native C, twice over:

- **A — the game.** `zrecomp` lifts every Z-code routine in the story file
  (`ZORK1.DAT`, Z-machine version 3) to a C function at build time. There is no
  Z-machine interpreter at run time: a branch is a `goto`, a call is a C call,
  and a small runtime owns the object table, text, the tokenizer, the status
  line, save/restore (Quetzal) and random numbers.
- **B — Infocom's own interpreter.** The *IBM/MS-DOS 2.0 Interpreter Version
  M2* that shipped with the game (`ZORK1.COM`, 11 KB of 8086 code) lifted to C
  with [pcrecomp](https://github.com/sp00nznet/pcrecomp)'s 16-bit lifter, on a
  small console DOS. It loads the same story file and runs it the way a PC did
  in 1984.

For the same input and seed the two print the same transcript, byte for byte.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain
(part B: its `decode16`/`lift16` 16-bit lifter, on main) and on
zrecomp, this repository's own Z-code lifter (part A), and following
pcrecomp's house style.

```
$ zork_z --game game/zork1
 West of House                                   Score: 0         Moves: 0
ZORK I: The Great Underground Empire
Copyright (c) 1981, 1982, 1983 Infocom, Inc. All rights reserved.
ZORK is a registered trademark of Infocom, Inc.
Revision 88 / Serial number 840726

West of House
You are standing in an open field west of a white house, with a boarded front
door.
There is a small mailbox here.

>open mailbox
Opening the small mailbox reveals a leaflet.

>read leaflet
(Taken)
"WELCOME TO ZORK!

ZORK is a game of adventure, danger, and low cunning. In it you will explore
some of the most amazing territory ever seen by mortals. No computer should be
without one!"

...

>west
Living Room
You are in the living room. There is a doorway to the east, a wooden door with
strange gothic lettering to the west, which appears to be nailed shut, a
trophy case, and a large oriental rug in the center of the room.
Above the trophy case hangs an elvish sword of great antiquity.
A battery-powered brass lantern is on the trophy case.

>take lamp
Taken.

>move rug
With a great effort, the rug is moved to one side of the room, revealing the
dusty cover of a closed trap door.

>open trap door
The door reluctantly opens to reveal a rickety staircase descending into
darkness.

>turn on lamp
The brass lantern is now on.

>down
The trap door crashes shut, and you hear someone barring it.

Cellar
You are in a dark and damp cellar with a narrow passageway leading north, and
a crawlway to the south. On the west is the bottom of a steep metal ramp which
is unclimbable.

>look
Cellar
You are in a dark and damp cellar with a narrow passageway leading north, and
a crawlway to the south. On the west is the bottom of a steep metal ramp which
is unclimbable.

>inventory
You are carrying:
  A brass lantern (providing light)
  A leaflet

>
```

## Getting Started

You need **your own copy** of Zork I: the folder holding `ZORK1.COM` and
`DATA/ZORK1.DAT`. Nothing from the game is in this repository or downloaded
for you; both builds are made on your machine from your copy.

### The installer

Download the installer for your system from the
[latest release](https://github.com/sp00nznet/zork-recomp/releases/latest) and run
it. It finds your copy (or asks for the folder), downloads this repository and
builds it with the setup script below, so the result is the same.

### The setup script

1. Download this repository and unzip it anywhere.
2. Double-click **`Setup.cmd`** (`Setup.cmd -GameDir <your Zork I folder>`
   names the folder; `-Yes` answers yes to everything).
3. Play with **`Zork I (recomp)`** (A) or **`Zork I (DOS interpreter,
   recomp)`** (B) in that folder.

The script asks before installing anything (Python 3.10+, the Visual Studio
2022 C++ tools), fetches pcrecomp beside this folder if it is missing, copies
your Zork I into `game\zork1\`, builds both, plays `tests\opening.txt` on both
and checks that the transcripts are the same, and makes the shortcuts. A rerun
skips finished steps; if it stops, it says why in one sentence, and the
details are in `setup.log`.

### Step by step

1. Put the game in `game/zork1/` (gitignored), so that
   `game/zork1/data/zork1.dat` and `game/zork1/_zork1.com` exist. This is the
   release 88 / serial 840726 story; zrecomp lifts any V3 story, but the
   build checks it was given the one it was lifted from.
2. Build (Visual Studio 2022 and Python 3; part B also needs a
   [pcrecomp](https://github.com/sp00nznet/pcrecomp) checkout, here
   `../pcrecomp`, see [docs/dos.md](docs/dos.md)):

   ```
   cmake -S . -B build -DPCRECOMP_HOME=../pcrecomp
   cmake --build build --config Release
   ```
3. Play: `build/Release/zork_z.exe --game game/zork1` (A) or
   `build/Release/zork_dos.exe --game game/zork1` (B).

Both take `--game DIR`, `--script FILE` (one command per line, else the
keyboard), and `--transcript FILE`. `tests/run.sh` plays
`tests/opening.txt` and `tests/troll.txt` on both and compares the
transcripts. A uses M2's random number generator, seeded from the clock the
way M2 is; scripted runs of both use the clock 12:00:00.00.

## Status

**No release yet; playable.** Both builds play interactively, with save and
restore, and the scripted runs (`tests/opening.txt` and `tests/troll.txt`)
give byte-identical transcripts from A and B.

| | A: story → C (zrecomp) | B: Infocom M2 interpreter → C (pcrecomp) |
|---|---|---|
| Lifted | 431 routines + main, 6,745 instructions | 121 functions of 8086 code |
| Opening to the cellar | plays | plays |
| Transcripts A vs B | — | identical |
| Interactive play | yes, status line on row 1 | yes, full 80x25 screen |
| Save / restore | Quetzal, resumes inside the lifted frames | the interpreter's own format |

zrecomp handles Z-machine version 3, which covers most of Infocom's catalog:
the Zork trilogy, Planetfall, Enchanter, Sorcerer, Starcross, Deadline,
Witness, Suspended, The Hitchhiker's Guide to the Galaxy and the rest of the
1980–85 games, and Inform games compiled for V3; Zork I is the one story
lifted with it so far. Versions 1–2 (the earliest Zork I releases), 4–5 (A
Mind Forever Voyaging, Trinity, Border Zone, Beyond Zork) and 6 (Zork Zero,
Shogun, Journey, Arthur, which need graphics) are not handled; 7–8 are
Inform-only. [ROADMAP.md](ROADMAP.md) has what comes next.

## Documentation

- [docs/zrecomp.md](docs/zrecomp.md): how zrecomp works: finding routines (constant calls, then a forward sweep for the ones reached only through object properties), the emitted C, save and restore, gaps
- [docs/dos.md](docs/dos.md): part B: lifting M2 with pcrecomp, the console DOS it runs on, what A copies from M2 so the transcripts match
- [ROADMAP.md](ROADMAP.md), [CHANGELOG.md](CHANGELOG.md)

## License

MIT for this repository's own code ([LICENSE](LICENSE)). Zork I is ©
Infocom / Activision; none of its files, and nothing generated from them, is
in this repository, beyond the sample transcripts (above and in
`tests/golden/`), which are the game's printed output, like a screenshot.
zrecomp is written from Graham Nelson's *Z-Machine Standards Document 1.1*
and the Quetzal 1.4 specification; no interpreter's code is used.
