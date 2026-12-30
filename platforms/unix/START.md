# WallpaperDesk

Разработчик — [KodKalcor](https://github.com/KodKalcor)

Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Запустите `./wallpaperdesk --gui` в графическом сеансе. Для редактора нужен GTK 3.24. Добавьте фото и видео или откройте `Day.wdlist` из пакета примеров. Выберите порядок, время и способ вывода. Нажмите **Запустить**. Звук по умолчанию выключен. Для показа без окна редактора используйте терминал.

```sh
./wallpaperdesk --help
./wallpaperdesk --check --playlist ./examples/Day.wdlist
./wallpaperdesk --backend x11 --screen 1 --playlist ./examples/Tour.wdlist
./wallpaperdesk --backend wayland --output DP-1 --volume 15 --playlist ./examples/Tour.wdlist
```

Для фото нужен Imlib2. В X11 нужны libX11 и libXext, для видео — mpv или GStreamer. В Wayland нужен композитор с поддержкой wlr-layer-shell, для видео — libmpv. В GNOME, MATE и Plasma доступна установка системной фотографии. В MATE выберите **MATE · фото** для показа под значками. Последнее изображение останется после выхода. Для плейлистов с видео в Plasma 6 установите [модуль обоев](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/26-plasma.md) и выберите **Plasma 6** или `--backend plasma`. При установке `.deb` команда называется `wallpaperdesk` без `./`.

В [OpenIndiana](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/28-illumos.md) откройте `./wallpaperdesk --gui --playlist ./examples/Show.wdlist`. Для этого смешанного списка выберите X11 и GStreamer. В Caja 1.28 слой может закрывать значки. Для показа под значками выберите MATE и оставьте только фотографии.

[Руководство](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/17-unix.md) · [Примеры](https://github.com/KodKalcor/WallpaperDesk/releases) · [Исходный код](https://github.com/KodKalcor/WallpaperDesk)

## Quick start

Run `./wallpaperdesk --gui` inside your desktop session. The editor uses GTK 3.24. Add photos or videos, choose timing and press the blue button to start. Audio is off until you adjust the volume. The editor currently uses Russian labels. Run `./wallpaperdesk --help` for English command-line instructions. Omit `./` if installed system-wide.

Use Imlib2 for photos, mpv for X11 video and libmpv for Wayland video. Wayland requires a compositor that supports wlr-layer-shell. Explicit GNOME and KDE photo modes change the system background persistently. For pictures and video in Plasma, install the [optional wallpaper package](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/26-plasma.md), select WallpaperDesk in Desktop Settings and run `./wallpaperdesk --backend plasma --playlist ./examples/Tour.wdlist`.
