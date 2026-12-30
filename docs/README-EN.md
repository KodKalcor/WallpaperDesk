<p align="center">
  <img src="../res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#platforms">Platforms</a> •
  <a href="#getting-started">Getting started</a> •
  <a href="#features">Features</a> •
  <a href="#playlists">Playlists</a> •
  <a href="#displays">Displays</a> •
  <a href="#settings">Settings</a> •
  <a href="#controls">Controls</a> •
  <a href="#command-line">Command line</a> •
  <a href="#build-for-windows">Build</a><br>
  <a href="../README.md" lang="ru">Русский</a> | <b>English</b>
</p>

**WallpaperDesk** plays local photos and videos on your desktop. Set up a playlist with sound, schedule changes by time or switch with the system theme. In Windows, span a panorama across displays or give each screen its own wallpaper.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.msi"><b>Download for Windows x64 · 0.4.0</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.zip">ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/SHA256SUMS.txt">SHA-256</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases">All releases</a><br>
  Windows x86 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.zip">ZIP</a>
  &nbsp; | &nbsp; Windows ARM64 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.zip">ZIP</a><br>
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.deb">Linux x64</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-android.apk">Android</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-macos-universal.zip">macOS</a> · <a href="#platforms"><b>All platforms</b></a>
</p>

<p align="center"><img src="../res/windows-home.png" alt="The WallpaperDesk library showing six wallpapers and a video preview" width="900"></p>

## Platforms

| System | Download | Getting started |
| --- | --- | --- |
| [Windows](15-windows-builds.md) | [x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.msi) · [x86](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.msi) · [ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.msi) | Install the MSI or extract the ZIP and open `WallpaperDesk.exe`. The x64 and x86 builds were tested on Windows 11 x64 |
| [Linux](17-unix.md) | [DEB x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.deb) · [DEB ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-arm64.deb) · [glibc](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.tar.gz) · [musl](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64-musl.tar.gz) | Run `wallpaperdesk --gui`. Video works on X11 and Wayland with wlr-layer-shell. For GNOME or Plasma install the matching add-on below |
| [GNOME Shell 49–51](27-gnome.md) | [Extension](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-gnome-shell.zip) | Enable the extension in a Wayland session and select GNOME Shell in the player |
| [KDE Plasma 6](26-plasma.md) | [Wallpaper plugin](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-plasma6.zip) | Choose WallpaperDesk as the wallpaper type and Plasma 6 in the player. Requires Qt Multimedia |
| [Android and Android TV](18-android.md) | [APK](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-android.apk) | Add media and select a live wallpaper in the system picker. Use full-screen playback on TV. Test signature, verified in an emulator |
| [macOS 11+](19-macos.md) | [Intel and Apple Silicon](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-macos-universal.zip) | Experimental `WallpaperDesk.app` with an ad hoc signature and no notarization. Testing on a Mac is still pending |
| [iOS and iPadOS 16+](20-ios.md) | [Xcode project](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-ios-source.zip) | Build and sign in Xcode. Play a list inside the app, save a frame and select it manually in Wallpaper settings |
| [BSD](17-unix.md#freebsd) | [FreeBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-freebsd-x64.tar.gz) · [NetBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-netbsd-x64.tar.gz) · [OpenBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-openbsd-x64.tar.gz) · [DragonFly](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-dragonfly-x64.tar.gz) | Extract and run `./wallpaperdesk --help`. Commands and playlist checks ran on x64. Graphics require the libraries for your desktop |
| [ChromeOS](21-web.md) | [Extension](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-chromeos.zip) | Choose a photo or a video frame as a static wallpaper. The system API was tested with a mock |
| [Other systems with a browser](21-web.md) | [Offline player](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-web.zip) | Extract the ZIP and open `WallpaperDesk.html`. Playlists run locally in a window or full screen, without a server |

[All packages and architectures](https://github.com/KodKalcor/WallpaperDesk/releases/tag/v0.4.0) · [Six samples and two playlists](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-examples.zip) · [Test coverage and limitations](25-release.md)

<details>
<summary>Preview the Linux, Android and browser interfaces</summary>

<p align="center"><b>Linux · GTK</b><br><br><img src="../res/linux-playlists.png" alt="GTK playlist editor on Linux" width="900"></p>
<p align="center"><b>GNOME Shell</b><br><br><img src="../res/linux-gnome.png" alt="Video wallpaper on GNOME Shell" width="900"></p>
<p align="center"><b>KDE Plasma</b><br><br><img src="../res/linux-plasma.png" alt="Video wallpaper on KDE Plasma" width="900"></p>
<p align="center"><b>Android</b><br><br><img src="../res/android-playlists.png" alt="Playlist controls on an Android tablet" width="900"></p>
<p align="center"><b>Browser</b><br><br><img src="../res/web-playlists.png" alt="A playlist in the offline player" width="900"></p>

</details>

## Features

The following guide covers Windows. See [Platforms](#platforms) for instructions for other systems.

| Feature | Behavior |
| --- | --- |
| Photos | JPEG and PNG, EXIF orientation and a configurable background. A static image needs no frame timer |
| Video | Local H.264 MP4 playback using Media Foundation and Direct3D 11 |
| Playlists | Loop, shuffle, run once, schedule by time, follow the system theme or advance at sign-in |
| Audio | One AAC soundtrack at a time, independent volume and a tray mute command |
| Graphics | Choose the monitor adapter, prefer low power or favor performance. [Check GPU capabilities](12-gpu.md) |
| Library | Search by name, mark favorites, sort and filter by type and availability. Thumbnails load in the background |
| Displays | Independent wallpapers, duplicates or a panorama. One decoder serves a group of displays playing the same video |
| App rules | Mute, pause, unload or switch display layouts when a game or another application comes to the foreground |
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

In **По теме** mode, place the light wallpaper first and the dark wallpaper second. **При входе** advances the playlist at the next Windows sign-in. Restarting the app in the same session keeps the current step.

Import and export [`.wdlist`](16-wdlist.md) files from the playlist editor. Try [Tour.wdlist](../examples/Tour.wdlist) for a change roughly every ten seconds or [Day.wdlist](../examples/Day.wdlist) for a local-time schedule. Keep the six media files with the playlist.

## Displays

Open **Экраны** with `Ctrl+M`. Select the displays, choose a mode and click **Применить**. Use **Панорама** to span one video across two displays. Save the [display layout](23-layouts.md) to restore it later.

<p align="center"><img src="../res/windows-layouts.png" alt="One panorama across two monitors" width="900"></p>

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

Set [app rules and global shortcuts](24-controls.md) in Settings. For example, mute wallpaper audio while a video call is in the foreground. Switching away restores your normal settings. Global shortcuts are opt-in.

| Library shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+F` | Import / search |
| Arrows, `Home`, `End` | Select a tile |
| `Space` / `Enter` | Preview / apply |
| `F` / `Delete` | Toggle favorite / remove the library entry |
| `Ctrl+L` | Open playlists |
| `Ctrl+M` | Arrange displays and save a layout |
| `Ctrl+R` / `Ctrl+K` | Open app rules / global shortcuts |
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
