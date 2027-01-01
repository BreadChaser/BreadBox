# Themes and customizing

Change BreadBox's room, notebook paper, fonts, icons and button styles, or draw right on any page.

[Back to the README](../README.md) · [Settings](settings-guide.md) · [Getting started](getting-started.md) · [Make your own theme](theme-authoring.md)

<p align="center">
  <img src="images/make-it-yours.png" width="680" alt="The oscilloscope and Customize settings page showing Theme, Paper, Button style, Icons and the drawing pencil">
</p>

## Pick a look

Open Settings → Customize to mix and match any part of BreadBox's look. A theme is just a starting preset. Every piece below can be changed on its own, and pressing X on a row returns it to following the theme.

- Theme: built-in looks are Room (Day), Room (Night), PSX3D and Simple, followed by up to 32 themes from your SD card.
- Paper: pick Notebook, Blue grid, Black sketchbook, Green ledger, or Theme to follow the active theme.
- Font: pick Handwritten (Kalam Bold), Clean (3DS system font), Classic (Michroma), Mono (JetBrains Mono), Pixel (Pixelify Sans), Rounded (Nunito), or a 3DS font file (`.bcfnt`) from your SD card.
- Button style and Icons: mix Hand-drawn or Clean icons with any button style, or load an icon pack from your SD card.

## Draw on pages

Tap the pencil icon in the top-right corner of any notebook page to doodle right on it. To wipe every doodle at once, open Settings → Customize → Clear all drawings.

## Add themes, fonts and icon packs from your SD card

You do not need any build tools to install community looks. Drop files into these folders on your SD card:

- Themes: `sdmc:/3ds/BreadBox/Themes/<theme-id>/`
- Fonts: `sdmc:/3ds/BreadBox/Fonts/<name>.bcfnt`
- Icon packs: `sdmc:/3ds/BreadBox/Icons/<pack>/<icon>.png`

Then pick them under Settings → Customize. To remove one, delete it from your SD card; if it was active, BreadBox cleanly falls back to Room (Day) or the theme default on next start.

## Make your own theme

Want to build a custom room, palette, sound pack, font or icon pack? See the [theme authoring guide](theme-authoring.md) for the 10-line quick start, folder layout, `theme.ini` reference, RAM budgets and PC validator.
