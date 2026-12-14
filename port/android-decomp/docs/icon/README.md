# App icon and TV banner of CubeEvil4

## Since 1.3.4 (14.12.2026)

The project owner's own pictures (made with another AI), after Google Play's impersonation warning of 14.12.2026
about the red icon with the black crest below: a dark-brown cube on aged parchment with a puddle of blood, edge to
edge (`andere-ki-entwurf.webp`, 1254 x 1254), and a 16:9 banner with the parchment tile, an outline cube, the
lettering "CubeEvil4" (the "4" in red) and "native port" (`banner-andere-ki.webp`, 1672 x 941). Both are kept outside
the repository, in the owner's `CubeEvil4\builds\play-icon-drafts`.

`make_launcher_files.py SRC_DIR OUT_DIR` (numpy, Pillow; Lanczos in linear light) makes from them:

- `icon_cubeevil4.png` 512 x 512, the picture as it is: the in-game menu's title on the main page (30 dp) and the
  launcher icon of Android 7 (`drawable/ic_launcher.xml`, square).
- `icon_cubeevil4_layer.png` 512 x 512: the adaptive icon's 108 dp background layer (`drawable-v26/ic_launcher.xml`,
  empty foreground). The picture at 84 %, cube and puddle centred, so their farthest point stays inside the 66 dp safe
  circle and round, squircle, rounded-square and teardrop masks keep them whole; beyond the picture's edge its dark rim
  continues, smoothed (seen only when a launcher shows the whole 108 dp).
- `tv_banner.png` 640 x 360: the Android TV banner (`android:banner`, 160 x 90 dp: 320 x 180 px on a 1080p TV, up
  to 640 x 360 at density 4).
- `play-hi-res-icon-512.png` (32-bit, opaque) and `play-tv-banner-1280x720.png` (24-bit, values in steps of 4 to
  stay under 1 MB) for Google Play, uploaded by hand.

The three app files go to `app/src/main/res/drawable-nodpi/`; every flavour (core, sideload, car, classic) uses them.

## Until 1.3.3 (18.10.2026 - 13.12.2026)

Own drawing (18.10.2026), not Capcom artwork: a wire-frame cube with wings, side hooks, a
point and a long blade in the style of a cult emblem, on a red, slightly grainy ground. It
replaced the Los Illuminados emblem of the game (`icon_illuminati.jpg`), together with the
app's new name (decision of the project owner, 18.10.2026). Its sources stay here for the record; the app no longer
uses them (the Texture Packer app in `packer/` still has the crest, red on dark, `packer/tools/make_icon.py`).

- `make_icon.py OUT.svg` writes the icon as SVG (with `common.inc`: background, grain,
  rough edges); `cubeevil4.svg` is its output.
- `render.sh IN.svg OUT.png 512` renders it with the headless Chromium of the cloud
  container; the app used the 512 x 512 PNG, inset on a red ground (#9A1B1C) by `ic_launcher.xml`.
- `tv_banner.html`, rendered at 640 x 360 and scaled to 320 x 180, was the Android TV banner.
