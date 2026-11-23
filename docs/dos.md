# Part B: Infocom's M2 interpreter on pcrecomp

`_zork1.com` (11,402 bytes) is Infocom's *IBM/MS-DOS 2.0 Interpreter Version
M2*. `tools/liftcom.py` lifts it with pcrecomp's `decode16`/`lift16` (from
`PCRECOMP_HOME`, default `../pcrecomp-zork`, branch `zork`) into 121 C
functions in `work/dos/gen/` (never committed). The original is never run,
natively or in DOSBox.

## Finding functions

A .COM is one segment (CS=DS=ES=SS=PSP, image at PSP:0100). The walk starts
at 0100 and follows calls, jumps and branches, and adds the code pointers in
the interpreter's tables: the opcode handlers at 0604 (0OP), 0624 (1OP),
0644 (2OP), 0684 (VAR) and the status-line field printers. The only indirect
calls are `call si` (267F) and `call [di+2]` (160B).

## The DOS it runs on (`src/dos/dos.c`)

- INT 21h: console output, buffered line input (0Ah), key input, file
  open/read/write/seek/delete inside `--game DIR`, time, version, drive.
- INT 10h scroll and mode query (80x25 colour), INT 17h printer (always
  ready; SCRIPT output goes to `zork1.prn`).
- An 80x25 screen that interprets the ANSI escapes M2 expects from NNANSI.
- The marker "COPR. IBM" at F000:E00E: M2 checks for it (or "COMPAQ Co") and
  falls back to plain teletype output without it.

`--script` runs on a fixed clock (12:00:00.00), dismisses `**MORE**`, and
exits at the end of the file. `--transcript` records each row as it scrolls
out of the main window, without the status line or `**MORE**`.
`ZDOS_TRACE=1` traces DOS calls, escapes and scrolls to stderr.

## What A copies from M2 so the transcripts match

- **Random**: seeded from the time call, s0 = CX (hh:mm), s1 = DX (ss:cc);
  `r = n & 0xFF; t = s0; s0 ^= (s1 >> 1) | ((s0 & 1) << 15); s1 = t;
  return (s0 & 0xEFFF) % r + 1`.
- **Wrapping**: break at the last space within 78 columns; a blank line before
  each `>`.
- **Status line**: ` room`, `Score:` at column 50, `Moves:` at column 67.

Saves use M2's own format (the shipped `SAVE\ZORK1.DAT` is one), not Quetzal;
the prompt is "Insert save disk then enter file name. (Default is
C:SAVE\ZORK1.DAT):".

## Gaps

No POSIX raw-key editor (non-Windows terminals use cooked input); M2's
command-line switches are not passed through.
