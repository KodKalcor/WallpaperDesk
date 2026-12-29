<p align="center">
  <img src="../res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#getting-started">Getting started</a> •
  <a href="#features">Features</a> •
  <a href="#playlists">Playlists</a> •
  <a href="#settings">Settings</a> •
  <a href="#controls">Controls</a> •
  <a href="#command-line">Command line</a> •
  <a href="#build-for-windows">Build</a><br>
  <a href="../README.md" lang="ru">Русский</a> | <b>English</b>
</p>

**WallpaperDesk** displays local photos and looping videos on the Windows desktop. Choose a different wallpaper for each monitor. When an application covers one screen, video on that screen pauses while the other screens keep playing.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-x64.msi"><b>Download for Windows x64 · 0.2.0</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-x64.zip">ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/SHA256SUMS.txt">SHA-256</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases">All releases</a><br>
  Windows x86 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-x86.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-x86.zip">ZIP</a>
  &nbsp; | &nbsp; Windows ARM64 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-arm64.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.2.0/WallpaperDesk-0.2.0-windows-arm64.zip">ZIP</a>
</p>

<p align="center"><img src="../res/windows-home.png" alt="The WallpaperDesk library showing six wallpapers and a video preview" width="900"></p>

## Features

| Feature | Behavior |
| --- | --- |
| Photos | JPEG and PNG, EXIF orientation and a configurable background. A static image needs no frame timer |
| Video | Local H.264 MP4 playback using Media Foundation and Direct3D 11 |
| Playlists | Loop, shuffle without repeats, run once or switch at local times |
| Audio | One AAC soundtrack at a time, independent volume and a tray mute command |
| Graphics | Choose the monitor adapter, prefer low power or favor performance. [Check GPU capabilities](12-gpu.md) |
| Library | Search by name, mark favorites, sort and filter by type and availability. Thumbnails load in the background |
| Displays | Independent assignments and playback decisions. Display layout is checked again after resolution changes |
| Fit | Cover, contain, stretch or center the image and choose a matte color |
| Recovery | A failed replacement leaves the previous assignment intact. Relink a file after moving it |

Windows x64 and x86 have been tested on Windows 11 x64 with Explorer. The ARM64 build has passed package and PE checks. It still needs a device test. Video requires Media Foundation and hardware H.264 decoding to NV12. Start with 1080p SDR at up to 30 fps. Photos remain available without a compatible video decoder.

## Getting started

1. Install for your account or extract the entire ZIP and open `WallpaperDesk.exe`.
2. Drag files into the window or select **Добавить** (Add). **Добавить примеры** imports the included samples.
3. Select a monitor in the top right. **Определить экраны** briefly displays each monitor number.
4. Choose a wallpaper, check the framing and select **Применить к экрану** (Apply). Double-clicking a tile applies it immediately.

Close the library when you are done. The library process exits and releases the thumbnail cache. Reopen it from the notification area. The current Windows interface is in Russian.

## Playlists

Open **Плейлисты** with `Ctrl+L`, create a playlist and use **Добавить шаг** to add media. Each step has its own scaling, duration and local start time. A duration of zero plays a video through once or holds a photo for one minute. Select a monitor and click **Запустить показ**. Stopping a playlist keeps the current wallpaper.

<p align="center"><img src="../res/windows-playlists.png" alt="A five-step local-time schedule with photo and video previews" width="900"></p>

See the [playlist guide](13-playlists.md) for a sample schedule and commands.

## Settings

Select **Настройки** at the top. Changes take effect immediately. The default profile is Balanced, capped at 30 fps. Video pauses on battery power and when covered. Starting at sign-in is optional.

Audio is muted on first launch. Enable it under **Звук**, select a single screen and adjust the app volume. See [audio controls](14-audio.md).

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
| `Ctrl+L` | Open playlists |
| `Ctrl+P` / `F5` | Toggle global pause / refresh the list |
| `Esc` | Close the preview or return to the library |

Settings and the catalog live in `%LOCALAPPDATA%\WallpaperDesk`. The library references original files. Removing a tile leaves its file on disk. Quit from the tray before updating or uninstalling. Back up your library if you may need to return to 0.1.0. The database is upgraded on first launch. Disable startup first if you use the portable ZIP.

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
.\wdctl.exe gpu 1920 1080
.\wdctl.exe apply 1 1 cover
.\wdctl.exe status
.\wdctl.exe pause
.\wdctl.exe auto
```

Run `.\wdctl.exe help` for the full command list. Use `WallpaperDesk.exe --tray` to start without opening the library.

## Build for Windows

See the [LLVM-MinGW guide](15-windows-builds.md) to build x86, x64 and ARM64 packages in PowerShell 7.

For a local **C23** build, use GCC 15 or newer with C23 support, MinGW-w64, CMake, Ninja and SQLite. Run the following in **MSYS2 MINGW64** at the repository root.

```bash
pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,sqlite3}
cmake -S . -B out/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/release
ctest --test-dir out/release --output-on-failure
cmake --install out/release --prefix out/portable
```

Open `out/portable/WallpaperDesk.exe`. Three photos and three silent loops are included. FFmpeg is only used to regenerate the sample loops.

[Developer documentation in Russian](README.md) · [Examples](../examples) · [MIT License](../LICENSE) © 2026 KodKalcor
