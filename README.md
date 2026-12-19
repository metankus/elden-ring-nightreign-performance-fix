# Elden Ring Nightreign Performance Fix (Experimental)

[![Download](https://img.shields.io/github/v/release/metankus/elden-ring-nightreign-performance-fix?label=download&style=flat-square)](https://github.com/metankus/elden-ring-nightreign-performance-fix/releases/latest) [![Downloads](https://img.shields.io/github/downloads/metankus/elden-ring-nightreign-performance-fix/total?style=flat-square)](https://github.com/metankus/elden-ring-nightreign-performance-fix/releases)

> **EXPERIMENTAL.** The effect on FPS has not been measured yet and the mod was only tested in short sessions on one PC. Please compare with Ctrl+F10 and report what you see.

An experimental **performance / stutter mod for Elden Ring Nightreign** on PC. The game ties 10 of its worker threads to the first 4 logical CPUs, which are only 2 physical cores on most CPUs with SMT / Hyper-Threading. This small me3 plugin lets them use every core. It does not touch the game code, files or saves.

**[Download the latest version](https://github.com/metankus/elden-ring-nightreign-performance-fix/releases/latest)** (the `.zip` under Assets) and add the DLL to your me3 profile. Details below.

## Experimental - read this first

- What is confirmed: the game ties 10 of its 19 "EWP" worker threads to the
  first 4 logical CPUs. On a CPU with SMT / Hyper-Threading these are only 2
  physical cores. The mod removes that limit, also in the running game (its log
  shows every change).
- What is NOT confirmed: how much FPS or smoothness this gives. On the author's
  PC (Ryzen 7 5800X3D, RX 6900 XT) the game ran much better with the mod, but
  no FPS numbers were taken and a new graphics driver had been installed the
  day before, so the driver may be the reason. In a short session the freed
  threads were mostly idle.
- It was only tested in short sessions on that one PC.
- Please compare it yourself: Ctrl+F10 switches the mod off and on while you
  play. Reports with numbers are welcome, also "no difference".
- It does not remove the hitches that happen the first time an effect or area
  is shown (these are probably shaders being compiled).

## What it does

- Finds the game's worker threads by name and lets the confined ones run on
  every core.
- Uses normal Windows thread functions only: it does not read or change the
  game's code, files or saves, so it does not depend on one game version.
- Cost: a short check in its own thread, every 0.5 s in the first 3 minutes and
  then every 5 s (slowest one measured: 0.8 ms).

## Installation

You need the me3 mod loader (https://github.com/garyttierney/me3) and a .me3
profile that you start the game with. me3 starts the game without Easy
Anti-Cheat; never load this mod into a game that runs with Easy Anti-Cheat.

1. Put NightreignCoreSpread.dll and NightreignCoreSpread.ini into one folder,
   for example next to your .me3 profile.
2. Open the .me3 profile in a text editor and add these lines at the end (the
   path is relative to the profile):

```
[[natives]]
path = 'NightreignCoreSpread.dll'
```

3. Start the game with that profile. To check that the mod works, open
   NightreignCoreSpread.log next to the DLL. It should contain lines like:

```
EWP_LOW_Cluster00  tid 9896 prio -1: 0xf -> 0xffff
```

## Configuration (NightreignCoreSpread.ini)

```
[General]
Mode=2             0 = off, 1 = pinned threads get one physical core each,
                   2 = every worker thread may use any core
ToggleKey=121      key that switches the mod off/on (121 = F10, 0 = none)
ToggleNeedsCtrl=1  1 = the key works only together with Ctrl
Log=1              1 = write NightreignCoreSpread.log (last 5 are kept)
LogLoad=0          1 = also log every 10 s how busy the threads are
```

A high beep means on, a low beep means off. Changes in the ini take effect the
next time the game starts.

## Uninstall

Remove the two lines from the .me3 profile and delete the DLL, the ini and the
NightreignCoreSpread.log files. Nothing else is changed.

## Compatibility

- Tested with the Steam version 1.03.3 (build 22818764), me3 0.13.0, Windows 11
  and an 8-core / 16-thread CPU, together with other me3 mods.
- Untested: Intel CPUs, CPUs with performance and efficiency cores, Linux and
  Steam Deck.
- On PCs with more than 64 logical CPUs the mod does nothing.

## How it works

The engine sets a CPU mask for each worker thread when it starts (for example
0x1, 0x2, 0x4, 0x8, 0xF). The mod lists the threads of the game, picks those
named EWP_* and calls SetThreadAffinityMask for the ones limited to 4 logical
CPUs or fewer. Switching it off restores the original masks.

The full source code is in this repository. Run build.bat (Visual Studio 2022
Build Tools, C++ x64).

## Changes

### 0.1.1

- First public version (experimental).

## More mods

Other ultrawide fixes and mods: [metankus/Mods](https://github.com/metankus/Mods).
