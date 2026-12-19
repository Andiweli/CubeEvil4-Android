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

## The app icon choice (since 1.3.5, 15.12.2026)

The in-game menu (MANAGEMENT -> "App icon") offers four icons; the launcher shows the one chosen (four launcher
entries `AppIcon1` .. `AppIcon4` of the manifest, exactly one on; `AppIcon.java`). All four are the project owner's own
pictures of 15.12.2026, only scaled, each icon the whole picture (kept outside the repository, in the owner's
`CubeEvil4\builds\app-icon-choice`, folders `owner-icons-2026-12-15` and `owner-icons-2026-12-15-favorit`); the 1.3.4
cube above left the choice (the owner, 15.12.2026). Their order (the owner, 16.12.2026), slot 1 being the default in
every flavour and the app's own icon, is the table `app/src/iconChoice/res/values/app_icons.xml`:

1. a dark silhouette aiming a pistol, red light, red cubes and sparks (`silhouette`),
2. a man in a fur-collared jacket in sepia with a pistol before the moon, figures in the mist (`sepiaman`),
3. the app's own icon until 1.3.3, the dark crest on a grainy red ground (`crest`, the section "Until 1.3.3" below;
   since 1.3.7, the owner's wish of 19.12.2026, in every flavour: Google Play's warning was about the uploaded main
   icon only. 1.3.5 had the man before a red moon here, 1.3.5 from 16.12.2026 and 1.3.6 a bloody chainsaw blade before a
   windmill; who chose icon 3 gets the crest),
4. a dark thorny symbol around a cube on parchment (`emblem`).

The in-game menu keeps the same colours for every icon (the 1.3.4 sepia; the owner, 16.12.2026).

`make_choice_icons.py SRC_DIR OUT_DIR` (numpy, Pillow with WebP) makes per picture `icon_choice_<name>_layer.webp`
(432 x 432, the adaptive icon's background layer: the whole picture in the middle 72 dp, so round masks cut its
corners; in the outer 18 dp its rim continued outwards as for the cube, empty foreground) and `icon_choice_<name>.webp`
(256 x 256, the layer's middle 72 dp, so the whole picture: the launcher icon of Android 7 and the menu's preview).
WebP with loss: about 110 KB for all four (as PNG over 1 MB). The crest's source is `icon_cubeevil4.png` of
61a21a18^ (512 x 512, the PNG the app used until 1.3.3), kept as `CubeEvil4\builds\update-1.3.7\symbol-nr3\
icon-cubeevil4-bis-1.3.3.png`; the script still makes the other three byte for byte as they are.

They live in `app/src/iconChoice/res` (with `ic_launcher_<name>.xml` and `values/app_icons.xml`), a folder only the
flavours in `ICON_CHOICE_FLAVOURS` (`app/build.gradle`) get. A flavour left out keeps the four entries, but each shows
the cube and the menu hides the row (`app/src/main/res/values/app_icons.xml`); the pictures are
not in its APK. Since 1.3.5 every flavour has the choice.

## Until 1.3.3 (18.10.2026 - 13.12.2026)

Own drawing (18.10.2026), not Capcom artwork: a wire-frame cube with wings, side hooks, a
point and a long blade in the style of a cult emblem, on a red, slightly grainy ground. It
replaced the Los Illuminados emblem of the game (`icon_illuminati.jpg`), together with the
app's new name (decision of the project owner, 18.10.2026). Its sources stay here for the record; since 1.3.7 its
512 px PNG is icon 3 of the choice (above); the Texture Packer app in `packer/` still has the crest, red on dark,
`packer/tools/make_icon.py`.

- `make_icon.py OUT.svg` writes the icon as SVG (with `common.inc`: background, grain,
  rough edges); `cubeevil4.svg` is its output.
- `render.sh IN.svg OUT.png 512` renders it with the headless Chromium of the cloud
  container; the app used the 512 x 512 PNG, inset on a red ground (#9A1B1C) by `ic_launcher.xml`.
- `tv_banner.html`, rendered at 640 x 360 and scaled to 320 x 180, was the Android TV banner.
