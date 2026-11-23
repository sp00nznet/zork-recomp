# zrecomp

`tools/zrecomp/zrecomp.py STORY OUT.c` lifts a version-3 story file to C;
`src/zrt` is the runtime it links against.

## Finding routines

1. Decode the code at the header's initial PC as `z_main` (V3's first routine
   has no header).
2. Follow every constant `call` target; each must decode (locals <= 15, legal
   opcodes, no branch before its start), or the lift fails.
3. Sweep: from the end of each routine, try the next even address as a
   routine (with all of its callees, all or nothing). Infocom's compiler lays
   routines end to end, so this finds the ones only reached through a
   variable: in Zork I, the `ACTION` property routines and the `QUEUE`d
   interrupts. When a candidate does not decode, the sweep jumps to the next
   known routine.

A call through a variable to an address the lift did not find stops the game
with `call through a variable to XXXXX`; for Zork I, every `ACTION` property
value resolves.

## Emitted code

```c
static zw r_06ee0(uint32_t resume)
{
    zw *L = zs + zfr[zfp].base; zw v = 0;
    switch (resume) { case 0x06ef1: v = zresume_child(); goto R_06ef1; ... }
L_06ee3:;
    /* 06ee3 call */
    { zw a0 = L[0]; zw a1 = 0x0012;
    { zw av[] = {a1};
      v = zcall(&RT_0a84c, 0x06ef1, 0, av, 1); }
    R_06ef1: PUSH(v); }
    ...
```

- Operands are evaluated left to right into temporaries, so a stack pop
  happens once and in order.
- Locals (`L[]`), the evaluation stack (`zs`) and frames (`zfr`) are runtime
  arrays; the C stack holds nothing the Z-machine can see.
- Indirect variable references (`inc`, `store`, `pull`, ... with a variable
  operand) go through `zvar_get`/`zvar_set`; variable 0 there means the top of
  the stack, read or written in place.

## Save and restore

`save` writes Quetzal 1.4 (`IFhd`, `CMem`, `Stks`) with the PC of the save's
branch byte. `restore` rebuilds the frames, then `longjmp`s to `main`, which
calls frame 0 with `resume` set to frame 1's return pc; each frame jumps to the
call it was in and calls `zresume_child()`, and the top frame jumps to its
save's "succeeded" label. Which routine a restored frame runs is the one that
holds the next frame's return pc (or the save).

## Gaps

- V3 only. `split_window`/`set_window` are no-ops (Seastalker's sonar would
  need them); sound effects are ignored.
- Upper-window and timed input (V4+) are not there.

## Layout

`tools/zrecomp` + `src/zrt` are the toolkit (part A), `tools/liftcom.py` + `src/dos` part B. zrecomp is meant to move into its own repo (`zrecomp`, like swfrecomp) once a second story uses it.
