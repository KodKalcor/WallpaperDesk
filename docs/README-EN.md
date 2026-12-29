<p align="center">
  <img src="../res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#getting-started">Getting started</a> •
  <a href="#features">Features</a> •
  <a href="#settings">Settings</a> •
  <a href="#controls">Controls</a> •
  <a href="#command-line">Command line</a> •
  <a href="#build-for-windows">Build</a><br>
  <a href="../README.md" lang="ru">Русский</a> | <b>English</b>
</p>

**WallpaperDesk** displays local photos and looping videos on the Windows desktop. Choose a different wallpaper for each monitor. When an application covers one screen, video on that screen pauses while the other screens keep playing.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.1.0/WallpaperDesk-0.1.0-win64.msi"><b>Install for Windows x64 · 0.1.0</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.1.0/WallpaperDesk-0.1.0-win64.zip">Windows ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.1.0/SHA256SUMS.txt">SHA-256</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases">All releases</a>
</p>

<p align="center"><img src="../res/windows-home.png" alt="The WallpaperDesk library showing six wallpapers and a video preview" width="900"></p>

## Features

| Feature | Behavior |
| --- | --- |
| Photos | JPEG and PNG, EXIF orientation and a configurable background. A static image needs no frame timer |
| Video | Silent local H.264 MP4 playback using Media Foundation and Direct3D 11 |
| Library | Search by name, mark favorites, sort and filter by type and availability. Thumbnails load in the background |
| Displays | Independent assignments and playback decisions. Display layout is checked again after resolution changes |
| Fit | Cover, contain, stretch or center the image and choose a matte color |
| Recovery | A failed replacement leaves the previous assignment intact. Relink a file after moving it |

Use **Windows 11 x64** with the standard Windows desktop. Video requires Media Foundation and hardware H.264 decoding to NV12. Start with 1080p SDR at up to 30 fps. Photos remain available without a compatible video decoder.

## Getting started

1. Install for your account or extract the entire ZIP and open `WallpaperDesk.exe`.
2. Drag files into the window or select **Добавить** (Add). **Добавить примеры** imports the included samples.
3. Select a monitor in the top right. **Определить экраны** briefly displays each monitor number.
4. Choose a wallpaper, check the framing and select **Применить к экрану** (Apply). Double-clicking a tile applies it immediately.

Close the library when you are done. The library process exits and releases the thumbnail cache. Reopen it from the notification area. The current Windows interface is in Russian.

## Settings

Select **Настройки** at the top. Changes take effect immediately. The default profile is Balanced, capped at 30 fps. Video pauses on battery power and when covered. Starting at sign-in is optional.

<p align="center"><img src="../res/windows-settings.png" alt="Performance profiles, frame rate, battery and appearance settings" width="900"></p>

| Profile | Behavior |
| --- | --- |
| Balanced | Pauses covered video. After 30 seconds of continuous automatic pause the player exits |
| Economy | Caps output at 15 fps. Unloads covered video immediately and all wallpapers on battery |
| Game | Releases wallpapers on every screen while a foreground application fills a monitor |
| Custom | Choose 15, 24, 30 or 60 fps and configure coverage and battery behavior |

The output cap does not change the playback speed. A decoder may need intermediate frames to reconstruct the next displayed image. Pausing stops new frame requests.

To keep a photo with no background processes, open the photo’s `…` menu and choose **Оставить картинку Windows и выйти**. After confirmation this replaces the Windows background on all screens, disables WallpaperDesk startup and exits the application.

## Controls

Right-click the tray icon. **Пауза** freezes the last frame. **Выгрузить из памяти** closes the players. **Автоматически** resumes automatic rules. **Выйти из WallpaperDesk** exits and reveals your normal Windows background.

| Library shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+F` | Import / search |
| Arrows, `Home`, `End` | Select a tile |
| `Space` / `Enter` | Preview / apply |
| `F` / `Delete` | Toggle favorite / remove the library entry |
| `Ctrl+P` / `F5` | Toggle global pause / refresh the list |
| `Esc` | Close the preview or return to the library |

Settings and the catalog live in `%LOCALAPPDATA%\WallpaperDesk`. The library references original files. Removing a tile leaves its file on disk. Quit from the tray before updating or uninstalling. Disable startup first if you use the portable ZIP.

Run `WallpaperDesk.exe --safe` to remove a problematic assignment without starting playback. **Сохранить отчёт** exports a local diagnostic report without wallpaper file names or paths.

## About WallpaperDesk

Developed by [KodKalcor](https://github.com/KodKalcor)<br>
Published by [VARNETH INTERACTIVE](https://varneth.ru/)

## Command line

`wdctl.exe` ships alongside the application. Screen numbers start at 1. Use the ID returned by `add` or `list` in place of the second 1 in the example.

```powershell
.\wdctl.exe start
.\wdctl.exe add ".\examples\Северное сияние.mp4"
.\wdctl.exe list
.\wdctl.exe apply 1 1 cover
.\wdctl.exe status
.\wdctl.exe pause
.\wdctl.exe auto
```

Run `.\wdctl.exe help` for the full command list. Use `WallpaperDesk.exe --tray` to start without opening the library.

## Build for Windows

WallpaperDesk uses **C23**, GCC 15 or newer with C23 support, MinGW-w64, CMake, Ninja and SQLite. Run the following in **MSYS2 MINGW64** at the repository root.

```bash
pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,sqlite3}
cmake -S . -B out/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/release
ctest --test-dir out/release --output-on-failure
cmake --install out/release --prefix out/portable
```

Open `out/portable/WallpaperDesk.exe`. Three photos and three silent loops are included. FFmpeg is only used to regenerate the sample loops.

[Developer documentation in Russian](README.md) · [Examples](../examples) · [MIT License](../LICENSE) © 2026 KodKalcor
