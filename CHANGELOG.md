# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[SemVer](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-04

### Added
- `Setup.cmd` (`tools/setup.ps1`): from a download to both builds in one
  double-click. It checks the tools and asks before installing any, copies
  your Zork I into `game\zork1\`, builds A and B, plays `tests\opening.txt` on
  both and compares the transcripts, and leaves a shortcut to each.
- `launcher/launcher.json` and a hand-run installer workflow for
  recomp-launcher (it builds on pushes and `v*` tags, and a tag's release carries the installers).
- Part A: zrecomp lifts Zork I's Z-code (release 88 / serial 840726, V3) to
  C, with a V3 runtime (`src/zrt`): objects, text, the tokenizer, the status
  line, Quetzal save and restore.
- Part B: Infocom's IBM PC interpreter (M2, `ZORK1.COM`) lifted with
  pcrecomp's `lift16` (`tools/liftcom.py`), on a small console DOS
  (`src/dos`).
- The A-against-B test: `tests/run.sh` plays `tests/opening.txt` and
  `tests/troll.txt` on both builds and compares the transcripts (kept LF by
  `.gitattributes`); README, [docs/zrecomp.md](docs/zrecomp.md) and
  [docs/dos.md](docs/dos.md).

### Changed
- zrt follows M2: lines break at 78 columns, the status line stays pinned,
  the random generator and status layout are M2's, and a scripted run quits
  at the end of its script.
- README in the house order (Getting Started, Status, Documentation,
  License); this CHANGELOG and ROADMAP added.
