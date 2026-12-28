<div align="center">

<img src="src/logo.png" width="120" alt="GDClip logo">

# GDClip

**Beat the level. The clip is already saved.**

![Geometry Dash 2.2091](https://img.shields.io/badge/Geometry%20Dash-2.2091-ff7a24)
![Geode 6.2.0](https://img.shields.io/badge/Geode-6.2.0-ff7a24)
![Windows](https://img.shields.io/badge/Windows-only-1c1719)

A Geode mod that clips your new bests and completions<br>
with your mic, webcam and heart rate on top.

<img src="images/overlays.png" width="760" alt="The overlay editor in GDClip">

</div>

## What it does

**Clips the good runs**
- Clips new bests, completions, or any death past a % you pick
- Startpos runs count too, like 40-87%
- Press <kbd>F8</kbd> to save the last few seconds yourself
- Keeps going up to 60 seconds after you win, so your reaction is in there
- Can skip noclip attempts, or only keep the ones with few deaths
- Every level can have its own settings

**Sounds right**
- Mutes the TV and other people, keeps your voice and your clicks
- Can make your clicks louder
- Separate audio tracks for the game, your mic and Discord

**Looks how you want**
- Webcam, web pages, images, GIFs, text, CPS, attempts and more. Drag them wherever
- Level card with the name, difficulty and your attempts
- Heart rate from Bluetooth, Pulsoid, OSC, a link or a file
- Vertical clips for TikTok and Shorts, with their own layout

**Extra videos**
- Raw footage: a second video with no overlays, for verifications
- Progress videos: all your new bests on a level in one video

## Screenshots

| When to clip | Video |
| :---: | :---: |
| ![When to clip](images/when.png) | ![Video settings](images/video.png) |

## Install

1. Get [Geode](https://geode-sdk.org) 6.2.0 for Geometry Dash 2.2091
2. Put `blaze.gdclip.geode` in `Geometry Dash\geode\mods`
3. Start the game, open a level and pause

The menu is the flame button in the bottom right:

<img src="images/pause.png" width="480" alt="The GDClip button in the pause menu">

Clips go to `Videos\GDClip`. You can change the folder in the Video tab.

## Heart rate

<img src="images/heart.png" width="600" alt="Heart rate sources">

Pick a source in the Heart rate tab. Straps and watches that broadcast over Bluetooth work directly. For an Apple Watch, use Pulsoid.

## Building

You need Visual Studio 2022 with C++, CMake, Ninja, Python, Git and the game with Geode installed.

Get the SDK and bindings:

```bat
git clone --depth 1 -b v6.2.0 https://github.com/geode-sdk/geode src/.deps/geode
git clone https://github.com/geode-sdk/bindings src/.deps/bindings
git -C src/.deps/bindings checkout 761093ae54525edd1ffb291e393fd7e91cacea79
```

Then open `eclipse.eclipse-menu.geode` as a zip and copy `config.hpp` and `events.hpp` from it into `src/.deps/eclipse/Eclipse`.

Point `GD` at your game folder and build:

```bat
set "GD=C:\Program Files (x86)\Steam\steamapps\common\Geometry Dash"
build.bat release
```

The mod ends up in `builds\release\blaze.gdclip.geode`. Use `build.bat dev` for a dev build.

## License

[GPL v3](LICENSE). You can use and change the code, but if you share your version it has to be open source under the GPL too.

---

<div align="center">made by <b>blaze</b></div>
