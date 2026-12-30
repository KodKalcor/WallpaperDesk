# GNOME Shell и Wayland

В WallpaperDesk 0.4.0 можно выводить фото и видео под окнами в GNOME Shell 49, 50 и 51. Записи в системных настройках фона остаются прежними. Для установки обычной фотографии в настройках GNOME по-прежнему есть отдельная команда `--backend gnome`.

![Видео «Закат в пустыне» на рабочем столе GNOME Shell](https://raw.githubusercontent.com/KodKalcor/WallpaperDesk/main/res/linux-gnome.png)

## Установка

1. Установите [проигрыватель для Linux или BSD](17-unix.md). Для режима GNOME Shell нужны Wayland, сеансовая шина D-Bus и libdbus-1. Для фотографий нужна Imlib2, для видео — libmpv. Для вывода через графический процессор нужны также EGL и libwayland-egl.
2. Скачайте архив `WallpaperDesk-0.4.0-gnome-shell.zip`. Расширение работает с правами оболочки. Проверьте происхождение архива и его SHA-256 перед установкой.
3. В терминале текущего пользователя выполните первую команду. Если это обновление, вместо неё используйте `gnome-extensions install --force` с тем же архивом. Выйдите из сеанса и войдите снова. Выполните две оставшиеся команды.

```sh
gnome-extensions install ./WallpaperDesk-0.4.0-gnome-shell.zip
gnome-extensions enable wallpaperdesk@kodkalcor.github.io
gnome-extensions info wallpaperdesk@kodkalcor.github.io
```

В приложении выберите «GNOME Shell», добавьте файлы и нажмите «Запустить». В сеансе GNOME Wayland подходит и «Автоматически». По умолчанию звук выключен. Для вывода на один монитор укажите имя выхода, например `DP-1`. Его можно найти в выводе `wayland-info`.

```sh
wallpaperdesk --backend shell --playlist ./examples/Tour.wdlist
wallpaperdesk --backend shell --output DP-1 --volume 15 --playlist ./examples/Day.wdlist
wallpaperdesk --backend shell --verbose --software --hwdec no -- "./examples/Закат в пустыне.mp4"
```

Команды выполняются по отдельности. В терминале показ завершается по `Ctrl+C`. Параметр `--software` переводит вывод видео в общую память. Параметр `--hwdec no` отдельно отключает аппаратный декодер. Оба пригодятся при диагностике. Обычный режим использует `auto-safe`. Список настроек и сигналы для дистанционного управления приведены в [руководстве по Unix](17-unix.md).

## Как устроен показ

- Проигрыватель на C23 создаёт по одной поверхности [xdg-shell](https://wayland.app/protocols/xdg-shell) на каждый выбранный выход. Ввод мыши проходит сквозь эти поверхности. Одна копия проигрывателя использует один поток декодирования и один источник звука для нескольких экранов.
- Расширение связывает идентификатор отправителя D-Bus с PID клиента Wayland, проверяет идентификатор приложения, одноразовую метку поверхности, имя выхода и подтверждает тип [окна рабочего стола](https://gnome.pages.gitlab.gnome.org/mutter/meta/method.Window.set_type.html). Проигрыватель ждёт подтверждения до передачи первого буфера. В расширение не передаются имена файлов или кадры. Команды запуска сторонних программ в интерфейсе D-Bus отсутствуют.
- При закрытии всех выбранных выходов полноэкранными окнами приостанавливаются видео, звук и отсчёт длительности шага. Если хотя бы один выход открыт, показ продолжается. Параметр `--no-auto-pause` отключает эту реакцию на перекрытие. Для [режима блокировки](https://gjs.guide/extensions/topics/session-modes.html) расширение сохраняет связь с плеером, ставит показ на паузу независимо от параметра и отклоняет новые подключения. После разблокировки остаётся в силе ручная пауза, если она была включена.
- Отключение расширения завершает показ. Если расширение отсутствует или выход недоступен при запуске, терминал возвращает код 3. Для предпросмотра в обычном окне используйте `--backend preview`.

## Удаление

```sh
gnome-extensions disable wallpaperdesk@kodkalcor.github.io
gnome-extensions uninstall wallpaperdesk@kodkalcor.github.io
```

## Проверка

Для упаковки из корня репозитория запустите `python3 tools/package-gnome.py`. Команда ниже создаёт отдельную домашнюю папку, временную шину D-Bus и вложенный GNOME Shell с двумя виртуальными выходами. Нужны `gnome-shell`, `gnome-extensions`, `dbus-run-session`, `gdbus`, `gsettings` и Mesa с llvmpipe.

```sh
sh tools/test-gnome.sh ./build/wallpaperdesk
```

Можно передать ещё три аргумента — путь к PNG, немому MP4 и архиву расширения. Тест проверяет отказ при отсутствии расширения и неверном выходе, переходы фото → видео → фото, ручную паузу, возобновление и закрытие проигрывателя при отключении расширения.

В виртуальных машинах x86-64 с GNOME Shell 49.4, 50.3 и 51.2 проверены смена фото на видео и разные кадры видеозаписи. В Shell 51.2 проверены также выходы 1024×640 и 800×600, фокус обычного окна, полноэкранная пауза и смена режима сеанса `user → unlock-dialog → user`. Последнюю проверку выполнили через тестовый режим оболочки без входа через GDM. Проверка физической видеокарты, горячего подключения мониторов и дробного масштаба остаётся отдельной задачей.

[Разработка расширений GNOME](https://gjs.guide/extensions/development/creating.html) · [Расположение окна](https://gnome.pages.gitlab.gnome.org/mutter/meta/method.Window.move_resize_frame.html) · [События полноэкранного режима](https://gnome.pages.gitlab.gnome.org/mutter/meta/signal.Display.in-fullscreen-changed.html)

Разработчик — [KodKalcor](https://github.com/KodKalcor)<br>
Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)
