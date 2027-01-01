# Moving from PSX3D

How BreadBox copies your PSX3D saves, postcards and settings on its first start.

[Back to the README](../README.md) · [Getting started](getting-started.md) · [FAQ](faq.md)

## What copies over

BreadBox is the successor to PSX3D. Install it next to PSX3D and open it once. It reads `sdmc:/3ds/PSX3D/` and copies:

- Memory cards (including shared cards)
- Save states and Continue with their pictures (called postcards in BreadBox)
- Per-game settings, cheats (the ones you switched on and your own code files), BIOS files and play history
- App settings, if BreadBox does not have any yet

A notice shows how many files came over. The copy is one-way: PSX3D's folder is never changed, both apps can stay installed, and progress you make in BreadBox does not go back to PSX3D.

## Postcard numbers

PSX3D numbered save states from 0; BreadBox numbers postcards from 1, so PSX3D state 0 becomes postcard 1, state 1 becomes postcard 2, and so on.

## If both apps already have a save

BreadBox keeps its own save and puts PSX3D's copy in `sdmc:/3ds/BreadBox/import/psx3d/`. For save states with timestamps, the newer one wins and the older one goes into that game's backups. Nothing is deleted, so you can clean up that folder once you have checked everything.

## Copying new files later

Open Settings → Collection → Import again from PSX3D to copy anything new or changed since the first run (app settings are not overwritten).

## What is not copied

Developer switches and passwords, and anything outside `sdmc:/3ds/PSX3D/`. Your games stay where they are; pick their folder in Settings → Collection → Games folder if BreadBox does not find them by itself.
