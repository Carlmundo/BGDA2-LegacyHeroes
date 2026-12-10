# Legacy Heroes for Baldur's Gate Dark Alliance II

## Install
Download [version.dll](https://github.com/Carlmundo/BGDA2-LegacyHeroes/raw/refs/heads/main/version.dll) and put it in your game folder beside `Baldur's Gate - Dark Alliance II.exe`.

## Features
Adds Vahn (Human Archer), Adrianna (Elven Sorceress) & Kromlech (Dwarven Fighter) as playable characters to Baldurs Gate Dark Alliance II. They were originally in the first game.

## What it does
- Makes a copy of res\man.lmp to res\human.lmp (fixes Vahn)
- Modifies res\dwarf.lmp to add missing references (fixes Kromlech)
  - Keeps a backup of the original at res\dwarf.lmp.bak
- All legacy characters:
  - added to the character selection (off screen)
  - testored skill trees and starting skills used in BGDA1 via code stored in this game
  - added Hand Weapon Focus, Long Weapon Focus, Sprint as learnable skills (to match the other BGDA2 characters)
  - added Armor Proficiency set to maximum rank
  - start with a Shoddy Dagger (nearest match to Rusty Dagger) as their starting weapon