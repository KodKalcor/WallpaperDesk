# WallpaperDesk

Разработчик — [KodKalcor](https://github.com/KodKalcor)

Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Запустите `./wallpaperdesk --gui` в графическом сеансе. Для редактора нужен GTK 3.24. Добавьте фото и видео или откройте `Day.wdlist` из пакета примеров. Выберите порядок, время и способ вывода. Нажмите **Запустить**. Звук по умолчанию выключен. Для показа без окна редактора используйте терминал.

```sh
./wallpaperdesk --help
./wallpaperdesk --check --playlist ./examples/Day.wdlist
./wallpaperdesk --backend x11 --screen 1 --playlist ./examples/Tour.wdlist
./wallpaperdesk --backend wayland --output DP-1 --volume 15 --playlist ./examples/Tour.wdlist
./wallpaperdesk --fade-ms 5000 --sync-hidden on --playlist ./examples/Tour.wdlist
./wallpaperdesk --upscale 1080 balanced "./examples/Закат в пустыне.mp4"
./wallpaperdesk --check-updates
```

Меню **Воспроизведение** задаёт время наложения изображения и звука (по умолчанию 5 секунд) и поведение после скрытия. При возврате программа выбирает актуальный шаг и момент ролика. Ручная пауза сохраняет кадр. Для плавной смены на X11 нужны XComposite и XRender, на Wayland с wlr-layer-shell — `wp_alpha_modifier_v1`. Для GNOME Shell 49–51 установите [расширение](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/27-gnome.md) из того же выпуска.

Чтобы увеличить выбранное видео один раз, нажмите **Апскейл → Создать копию**. Для этого нужны FFmpeg 5.1+ с libx264 и ffprobe. Готовый MP4 можно использовать в выбранном шаге. Исходник останется на диске.

Внизу редактора есть **О программе** и **Обновления**. По умолчанию программа проверяет версию через GitHub и отдельно запрашивает разрешение на загрузку и открытие пакета. Для проверки нужны корневые сертификаты, libcurl и libcrypto. Проверки можно переключить в ручной режим.

Для фото нужен Imlib2. В X11 нужны libX11 и libXext, для видео — mpv или GStreamer. В Wayland нужен композитор с поддержкой wlr-layer-shell, для видео — libmpv. В GNOME, MATE и Plasma доступна установка системной фотографии. В MATE выберите **MATE · фото** для показа под значками. Последнее изображение останется после выхода. Для плейлистов с видео в Plasma 6 установите [модуль обоев](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/26-plasma.md) и выберите **Plasma 6** или `--backend plasma`. При установке `.deb` команда называется `wallpaperdesk` без `./`.


[Руководство](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/17-unix.md) · [Примеры](https://github.com/KodKalcor/WallpaperDesk/releases) · [Исходный код](https://github.com/KodKalcor/WallpaperDesk)

## Quick start

Run `./wallpaperdesk --gui` inside your desktop session. The editor uses GTK 3.24. Add photos or videos, choose timing and press the blue button to start. Audio is off until you adjust the volume. The editor currently uses Russian labels. Run `./wallpaperdesk --help` for English command-line instructions. Omit `./` if installed system-wide.

Pictures and sound overlap for up to five seconds. Returning to the desktop advances the playlist by the time it was hidden. A manual pause holds the current frame. Select a video and use **Апскейл** to render an enlarged MP4 once using FFmpeg 5.1+ with libx264 and ffprobe. **Обновления** checks GitHub for updates and asks before downloading and again before opening a package.

Use Imlib2 for photos, mpv for X11 video and libmpv for Wayland video. Wayland requires a compositor that supports wlr-layer-shell. Explicit GNOME and KDE photo modes change the system background persistently. For pictures and video in Plasma, install the [optional wallpaper package](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/26-plasma.md), select WallpaperDesk in Desktop Settings and run `./wallpaperdesk --backend plasma --playlist ./examples/Tour.wdlist`.
