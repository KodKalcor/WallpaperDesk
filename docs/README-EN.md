<p align="center">
  <img src="../res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#platforms">Platforms</a> •
  <a href="#getting-started">Getting started</a> •
  <a href="#features">Features</a> •
  <a href="#playlists">Playlists</a> •
  <a href="#video-upscaling">Upscaling</a> •
  <a href="#displays">Displays</a> •
  <a href="#settings">Settings</a> •
  <a href="#controls">Controls</a> •
  <a href="#build-for-windows">Build</a><br>
  <a href="../README.md" lang="ru">Русский</a> | <b>English</b>
</p>

**WallpaperDesk** plays your photos and videos on the desktop. Build a playlist with crossfades, adjust the sound and schedule changes. Upscale a small clip once on your device and use the saved copy. On Windows, span a panorama across displays or give each screen its own wallpaper.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x64.msi"><b>Install for Windows x64 · 0.6.2</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x64.zip">Windows ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-android.apk">Android APK</a>
  &nbsp; · &nbsp; <a href="#platforms">Linux, macOS and iOS</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/SHA256SUMS.txt">SHA-256</a>
</p>

<p align="center"><img src="../res/windows-home.png" alt="The WallpaperDesk library showing six wallpapers and a video preview" width="900"></p>

## Platforms

| System | Download | Getting started |
| --- | --- | --- |
| [Windows](15-windows-builds.md) | x64 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x64.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x64.zip)<br>x86 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x86.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-x86.zip)<br>ARM64 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-arm64.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-windows-arm64.zip) | Install the MSI or extract the ZIP and open `WallpaperDesk.exe`. The x64 and x86 builds were tested on Windows 11 x64 |
| [Linux](17-unix.md) | [DEB x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-linux-x64.deb) · [DEB ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-linux-arm64.deb) · [TAR x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-linux-x64.tar.gz) · [TAR ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-linux-arm64.tar.gz) | Install the DEB or extract the TAR and run `./wallpaperdesk --gui`. Supports X11 and Wayland with wlr-layer-shell. See the GNOME and KDE add-ons below |
| [Android and Android TV](18-android.md) | [APK](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-android.apk) | Add media and select a live wallpaper in the system picker. Use full-screen playback on TV. Test signature, verified in an emulator |
| [macOS 11+](19-macos.md) | [Intel and Apple Silicon](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-macos-universal.zip) | Experimental `WallpaperDesk.app` with an ad hoc signature and no notarization. Testing on a Mac is still pending |
| [iOS and iPadOS 16+](20-ios.md) | [Xcode project](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-ios-source.zip) | Build and sign in Xcode. Play a list inside the app, save a frame and select it manually in Wallpaper settings |

**Linux add-ons** · [GNOME Shell 49–51](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-gnome-shell.zip) ([setup](27-gnome.md)) · [KDE Plasma 6](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-plasma6.zip) ([setup](26-plasma.md))

[Release notes](https://github.com/KodKalcor/WallpaperDesk/releases/tag/v0.6.2) · [Six samples and two playlists](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk-0.6.2-examples.zip) · [Test coverage and limitations](37-release.md)

<details>
<summary>Preview the Linux and Android interfaces</summary>

<p align="center"><b>Linux · GTK</b><br><br><img src="../res/linux-playlists.png" alt="GTK playlist editor on Linux" width="900"></p>
<p align="center"><b>GNOME Shell</b><br><br><img src="../res/linux-gnome.png" alt="Video wallpaper on GNOME Shell" width="900"></p>
<p align="center"><b>KDE Plasma</b><br><br><img src="../res/linux-plasma.png" alt="Video wallpaper on KDE Plasma" width="900"></p>
<p align="center"><b>Android</b><br><br><img src="../res/android-playlists.png" alt="Playlist controls on an Android tablet" width="900"></p>

</details>

## Features

The following guide covers Windows. See [Platforms](#platforms) for instructions for other systems.

| Feature | Behavior |
| --- | --- |
| Photos | [JPEG, PNG, BMP, TIFF, WebP, HEIC, HEIF and AVIF](28-media.md#фотографии). EXIF orientation, a configurable background and no frame timer for still images |
| Video | [MP4, M4V, MOV, MKV and WebM](28-media.md#видео). Hardware H.264, HEVC, VP9 and AV1 decoding through Media Foundation and Direct3D 11 |
| Playlists | Loop, shuffle, run once, schedule by time, follow the system theme or advance at sign-in |
| Transitions | [Video and audio crossfades](32-transitions.md) with a five-second default overlap |
| Upscaling | [Local video export](33-upscale.md) up to 4K with three sharpness levels and a split preview |
| Audio | AAC, Opus and Vorbis tracks on one selected display, independent volume and a tray mute command |
| Graphics | Choose the monitor adapter, prefer low power or favor performance. [Check GPU capabilities](12-gpu.md) |
| Library | Search by name, mark favorites, sort and filter by type and availability. Thumbnails load in the background |
| Displays | Independent wallpapers, duplicates or a panorama. One decoder serves a group of displays playing the same video |
| App rules | Mute, pause, unload or switch display layouts when a game or another application comes to the foreground |
| Fit | Cover, contain, stretch or center the image and choose a matte color |
| Recovery | A failed replacement leaves the previous assignment intact. Relink a file after moving it |

Windows x64 and x86 have been tested on Windows 11 x64 with Explorer. The ARM64 build has passed package and PE checks. It still needs a device test. Some formats need additional Windows codecs. Video requires Media Foundation and hardware decoding of the selected format to NV12. Start with a 1080p H.264 SDR MP4 at up to 30 fps. Photos remain available without a compatible video decoder.

## Getting started

1. Install for your account or extract the entire ZIP and open `WallpaperDesk.exe`.
2. Drag files into the window or select **Добавить** (Add). **Добавить примеры** imports the included samples.
3. Select a monitor in the top right. **Определить экраны** briefly displays each monitor number.
4. Choose a wallpaper, check the framing and select **Применить к экрану** (Apply). Double-clicking a tile applies it immediately.

Close the library when you are done. The library process exits and releases the thumbnail cache. Reopen it from the notification area. The current Windows interface is in Russian.

## Playlists

Open **Плейлисты** with `Ctrl+L`, create a playlist and use **Добавить шаг** to add media. Each step has its own scaling, duration and local start time. A duration of zero plays a video through once or holds a photo for one minute. Select a monitor and click **Запустить показ**. Stopping a playlist keeps the current wallpaper.

<p align="center"><img src="../res/windows-playlists.png" alt="A five-step local-time schedule with photo and video previews" width="900"></p>

Use **Переход** to choose how long adjacent scenes overlap. By default the next clip starts five seconds before the current one ends. The picture and sound fade together. Short clips use a shorter overlap. You can also turn it off. [See the timeline](32-transitions.md#как-это-выглядит).

See the [playlist guide](13-playlists.md) for a sample schedule and commands.

In **По теме** mode, place the light wallpaper first and the dark wallpaper second. **При входе** advances the playlist at the next Windows sign-in. Restarting the app in the same session keeps the current step.

Import and export [`.wdlist`](16-wdlist.md) files from the playlist editor. Try [Tour.wdlist](../examples/Tour.wdlist) for ten-second scenes or [Day.wdlist](../examples/Day.wdlist) for a local-time schedule. Keep the six media files with the playlist.

## Video upscaling

Select a video in the library or playlist. Click **Апскейл видео** or press `Ctrl+U`. Choose a resolution and sharpness level. For a Full HD display, start with **1080p** and **Баланс**.

<p align="center"><img src="../res/windows-upscale.png" alt="Upscaling controls and estimated file size" width="900"></p>

Click **Сравнить кадр** and drag the divider to compare standard scaling with the filter. Press `1`, `2` or `3` to check the frame at 15%, 50% or 85% of the clip. This preview shows the image before compression and creates no video file.

<p align="center"><img src="../res/windows-compare.png" alt="Standard scaling on the left and filtered scaling on the right" width="900"></p>

Click **Готово → Создать копию** to process the clip locally and save a separate MP4. You can cancel the job at any time. Open the result in the library or choose **Использовать в шаге** to replace only the selected step. The schedule, fit and original file are preserved. Wallpaper playback uses the finished video without running the filter again. [Supported formats and measurements](33-upscale.md).

To choose a folder and file name, click **Сохранить как…** or press `Ctrl+Shift+S`. If you already have a copy, click **Новая копия…**. WallpaperDesk processes the source again and saves the MP4 under a new name. Existing files are preserved.

## Displays

Open **Экраны** with `Ctrl+M`. Select the displays, choose a mode and click **Применить**. Use **Панорама** to span one video across two displays. Save the [display layout](23-layouts.md) to restore it later.

<p align="center"><img src="../res/windows-layouts.png" alt="One panorama across two monitors" width="900"></p>

## Settings

Select **Настройки** at the top. Playback preferences take effect immediately. The default profile is Balanced, capped at 30 fps. Video pauses on battery power and when covered. Starting at sign-in is optional.

Audio is muted on first launch. Enable it under **Звук**, select a single screen and adjust the app volume. See [audio controls](14-audio.md).

<p align="center"><img src="../res/windows-settings.png" alt="Performance profiles, frame rate, battery and appearance settings" width="900"></p>

| Profile | Behavior |
| --- | --- |
| Balanced | Pauses covered video. By default the player exits after 30 seconds of automatic pause |
| Economy | Caps output at 15 fps. Unloads covered video immediately and all wallpapers on battery |
| Game | Releases wallpapers on every screen while a foreground application fills a monitor |
| Custom | Choose 15, 24, 30 or 60 fps and configure coverage and battery behavior |

**Учитывать время, пока обои скрыты** is enabled by default. When one or more windows fully cover the desktop, playback and audio stop while the timeline keeps advancing. Returning to the desktop restores the current frame, a later scene or a crossfade in progress. A manual pause freezes both the picture and the timeline.

You can adjust the unload delay or choose **Не выгружать** to keep the player in memory. Turn off elapsed time tracking to [resume at the saved frame](28-media.md#возврат-после-выгрузки).

The frame rate limit controls output. A decoder may need intermediate frames to reconstruct the next displayed image. Pausing stops new frame requests.

To keep a JPEG or PNG with no background processes, open the photo’s `…` menu and choose **Оставить картинку Windows и выйти**. After confirmation this replaces the Windows background on all screens, disables WallpaperDesk startup and exits the application.

## Controls

Right-click the tray icon. **Пауза** freezes the last frame. **Выгрузить из памяти** closes the players. **Автоматически** resumes automatic rules. **Выйти из WallpaperDesk** exits and reveals your normal Windows background.

Set [app rules and global shortcuts](24-controls.md) in Settings. For example, mute wallpaper audio while a video call is in the foreground. Switching away restores your normal settings. Global shortcuts are opt-in.

| Library shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+F` | Import / search |
| Arrows, `Home`, `End` | Select a tile |
| `Space` / `Enter` | Preview / apply |
| `F` / `Delete` | Toggle favorite / remove the library entry |
| `Ctrl+L` | Open playlists |
| `Ctrl+U` | Upscale the selected video |
| `Ctrl+Shift+S` | Choose a folder and file name in the upscaling panel |
| `F1` | Open About |
| `Ctrl+M` | Arrange displays and save a layout |
| `Ctrl+R` / `Ctrl+K` | Open app rules / global shortcuts |
| `Ctrl+P` / `F5` | Toggle global pause / refresh the list |
| `Esc` | Close the preview or return to the library |

Settings and the catalog live in `%LOCALAPPDATA%\WallpaperDesk`. The library references original files. Removing a tile leaves its file on disk. Quit from the tray before a manual update or uninstall. Before a database upgrade, WallpaperDesk [backs up your settings and catalog](29-upgrade.md). Keep your original photos and videos separately. Disable startup first if you use the portable ZIP.

Run `WallpaperDesk.exe --safe` to remove a problematic assignment without starting playback. **Сохранить отчёт** exports a local diagnostic report without wallpaper file names or paths.

## About and updates

Open **Настройки → О программе** or press `F1`. Select **Обновления → Проверить сейчас** to check for an update. By default WallpaperDesk shows the version and package size, asks before downloading, then requests separate confirmation before installing. Select **Применить** to save an update mode change.

<p align="center"><img src="../res/windows-updates.png" alt="Update check and installation preferences" width="850"></p>

<details>
<summary>About WallpaperDesk</summary>

<p align="center"><img src="../res/windows-about.png" alt="Version, developer and publisher" width="850"></p>

</details>

[Update options and package verification](34-updates.md) · [Signed release catalog](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.6.2/WallpaperDesk.files)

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
.\wdctl.exe config fade_ms 5000
.\wdctl.exe config sync_hidden on
.\wdctl.exe check-updates
.\wdctl.exe pause
.\wdctl.exe auto
```

Run `.\wdctl.exe help` for the full command list. Use `WallpaperDesk.exe --tray` to start without opening the library.

## Build for Windows

See the [LLVM-MinGW guide](15-windows-builds.md) to build x86, x64 and ARM64 packages in PowerShell 7.

For a local build of the **C23** Windows application, use GCC 15 or newer with C23 support, MinGW-w64, CMake, Ninja and SQLite. Run the following in **MSYS2 MINGW64** at the repository root.

```bash
pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,sqlite3}
cmake -S . -B out/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/release
ctest --test-dir out/release --output-on-failure
cmake --install out/release --prefix out/portable
```

Open `out/portable/WallpaperDesk.exe`. Three photos and three silent loops are included. FFmpeg is only used to regenerate the sample loops.

[Developer documentation in Russian](README.md) · [Examples](../examples) · [MIT License](../LICENSE) © 2026 KodKalcor
