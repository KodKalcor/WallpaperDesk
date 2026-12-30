[Документация](README.md) · [Команды Unix](17-unix.md)

# 28. OpenIndiana и illumos

Разработчик — [KodKalcor](https://github.com/KodKalcor)<br>
Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Порт для x86-64 использует библиотеку C illumos, X11, GTK 3 и GStreamer 1.0. Для проверки использован [образ OpenIndiana Hipster](https://www.openindiana.org/downloads/) 2026.10 с MATE. На других системах illumos совместимость графических библиотек и редактора пока не проверялась.

## Установка и первый запуск

Распакуйте `WallpaperDesk-0.5.0-illumos-x64.tar.gz` в каталог своей учётной записи. Права администратора приложению не нужны.

```sh
gzip -dc WallpaperDesk-0.5.0-illumos-x64.tar.gz | tar xf -
cd WallpaperDesk
./wallpaperdesk --version
./wallpaperdesk --check --playlist ./examples/Show.wdlist
./wallpaperdesk --gui
```

**Чтобы сохранить значки на рабочем столе MATE**, выберите **MATE · фото**, добавьте изображения и нажмите **Запустить**. При одном изображении команда завершится после установки. Для нескольких фотографий выберите порядок показа и интервал в секундах. Последняя фотография останется в настройках MATE после закрытия редактора. Команда терминала меняет фон, поэтому запускайте её только для желаемого изображения.

```sh
./wallpaperdesk --backend mate --fit cover -- ./examples/Lake.png
```

![Редактор в OpenIndiana и фото за значками MATE](../res/illumos-mate.png)

Для **видео и смешанных списков** откройте `examples/Show.wdlist`, выберите **X11** и **GStreamer**. На проверенной версии Caja 1.28 слой X11 виден поверх значков рабочего стола. Кнопка **Стоп** уберёт этот слой и вернёт исходный рабочий стол. Менять настройки Caja или завершать файловый менеджер не требуется.

```sh
./wallpaperdesk --backend x11 --player gstreamer --verbose --playlist ./examples/Show.wdlist
```

В терминале нажмите `Ctrl+C` для выхода. Для другого файла с поддерживаемой звуковой дорожкой можно добавить `--volume 15`. Значение по умолчанию — 0. Пример в комплекте бесшумный.

## Форматы и зависимости

В архиве есть локальные `Lake.png`, `Aurora.ogv` и `Show.wdlist`. Видео перекодировано из собственного примера программы в Ogg Theora, 960×540, 24 кадра/с. В проверенном образе OpenIndiana есть Theora и отсутствует mpv. Для оригинальных MP4 потребуется установленный декодер H.264. Команда `--check` проверяет содержимое списка и наличие файлов. Поддержка кодека проверяется при реальном воспроизведении.

| Задача | Команда проверки |
| --- | --- |
| Найти загрузчик и системные зависимости | `ldd ./wallpaperdesk` |
| Посмотреть настройки фото MATE | `gsettings list-recursively org.mate.background` |
| Проверить проигрыватель и вывод | `gst-inspect-1.0 playbin` и `gst-inspect-1.0 ximagesink` |
| Проверить пример | `gst-inspect-1.0 oggdemux` и `gst-inspect-1.0 theoradec` |
| Проверить звуковой выход | `gst-inspect-1.0 autoaudiosink` |

На базовом образе GStreamer 1.28.7 не нашёл `autoaudiosink`. При запросе звука проигрыватель продолжил видео и сообщил об отсутствии выхода в режиме `--verbose`. В [репозитории OpenIndiana](https://pkg.openindiana.org/hipster/) модуль автоопределения есть в комплекте дополнительных плагинов. Реальное воспроизведение звука через аудиоустройство illumos не проверялось.

## Сборка

Нужны компилятор C23 с поддержкой `#embed`, CMake, pkg-config, заголовки X11, Xext, Xinerama, Imlib2, GTK 3.24 и `gstreamer-video-1.0`. Для illumos предусмотрена сборка без libmpv, Wayland и EGL. Перед упаковкой проверьте наличие `WD_GTK=1` и `WD_GSTREAMER=1` в `build/compile_commands.json`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DWD_WAYLAND=OFF
cmake --build build
ctest --test-dir build --output-on-failure
python3 tools/package-linux.py build/wallpaperdesk x64
```

Скрипт упаковки вызывает FFmpeg с libtheora. Архив содержит программу, примеры, описание, значок, файл меню и лицензию. Динамические библиотеки ОС остаются системными.

Выпуск собран кросс-компилятором Clang 22 в режиме C23 с системными заголовками, стартовыми файлами и библиотеками illumos. У загрузчика путь `/lib/amd64/ld.so.1`. В виртуальной машине без сети на OpenIndiana 2026.10 проверены четыре теста ядра, редактор GTK, два изображения с переходом по таймеру в MATE и видео в X11. На паузе снимки области видео совпали, до паузы и после возобновления содержимое менялось. При запуске из распакованного архива список `Show.wdlist` показал фотографию, десятисекундный ролик и снова фотографию.
