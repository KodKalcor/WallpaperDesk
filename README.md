<p align="center">
  <img src="res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#платформы">Платформы</a> •
  <a href="#первый-запуск">Первый запуск</a> •
  <a href="#возможности">Возможности</a> •
  <a href="#плейлисты">Плейлисты</a> •
  <a href="#экраны">Экраны</a> •
  <a href="#настройки">Настройки</a> •
  <a href="#управление">Управление</a> •
  <a href="#командная-строка">Командная строка</a> •
  <a href="#сборка-для-windows">Сборка</a><br>
  <b>Русский</b> | <a href="docs/README-EN.md" lang="en">English</a>
</p>

**WallpaperDesk** показывает локальные фото и видео на рабочем столе. Соберите плейлист со звуком из видео, настройте смену по часам или по теме системы. В Windows растяните панораму на несколько мониторов или назначьте каждому свои обои.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.msi"><b>Скачать для Windows x64 · 0.4.0</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.zip">ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/SHA256SUMS.txt">SHA-256</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases">Все версии</a><br>
  Windows x86 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.zip">ZIP</a>
  &nbsp; | &nbsp; Windows ARM64 &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.msi">MSI</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.zip">ZIP</a><br>
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.deb">Linux x64</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-android.apk">Android</a> · <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-macos-universal.zip">macOS</a> · <a href="#платформы"><b>Все платформы</b></a>
</p>

<p align="center"><img src="res/windows-home.png" alt="Библиотека WallpaperDesk с шестью обоями и предпросмотром видео на первом экране" width="900"></p>

## Платформы

| Система | Загрузка | Как запустить |
| --- | --- | --- |
| [Windows](docs/15-windows-builds.md) | [x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x64.msi) · [x86](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-x86.msi) · [ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-windows-arm64.msi) | Установите MSI или распакуйте ZIP и откройте `WallpaperDesk.exe`. Сборки x64 и x86 проверены на Windows 11 x64 |
| [Linux](docs/17-unix.md) | [DEB x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.deb) · [DEB ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-arm64.deb) · [glibc](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64.tar.gz) · [musl](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-linux-x64-musl.tar.gz) | Запустите `wallpaperdesk --gui`. Для видео подходят X11 и Wayland с wlr-layer-shell. Для GNOME и Plasma установите дополнение ниже |
| [GNOME Shell 49–51](docs/27-gnome.md) | [Расширение](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-gnome-shell.zip) | Включите расширение в сеансе Wayland и выберите GNOME Shell в проигрывателе |
| [KDE Plasma 6](docs/26-plasma.md) | [Модуль обоев](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-plasma6.zip) | Выберите тип обоев WallpaperDesk в Plasma и режим Plasma 6 в проигрывателе. Нужен Qt Multimedia |
| [Android и Android TV](docs/18-android.md) | [APK](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-android.apk) | Добавьте файлы и выберите живые обои в системном окне. На ТВ доступен полноэкранный показ. Тестовая подпись, проверено в эмуляторе |
| [macOS 11+](docs/19-macos.md) | [Intel и Apple Silicon](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-macos-universal.zip) | Экспериментальная сборка `WallpaperDesk.app`. Подпись ad hoc, без нотариального заверения. Запуск на Mac ещё требует проверки |
| [iOS и iPadOS 16+](docs/20-ios.md) | [Проект Xcode](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-ios-source.zip) | Соберите и подпишите приложение в Xcode. Плейлист работает в приложении. Сохраните кадр и выберите его в настройках обоев |
| [BSD](docs/17-unix.md#freebsd) | [FreeBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-freebsd-x64.tar.gz) · [NetBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-netbsd-x64.tar.gz) · [OpenBSD](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-openbsd-x64.tar.gz) · [DragonFly](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-dragonfly-x64.tar.gz) | Распакуйте архив и выполните `./wallpaperdesk --help`. На x64 проверены команды и плейлисты. Для графики нужны библиотеки выбранного рабочего стола |
| [ChromeOS](docs/21-web.md) | [Расширение](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-chromeos.zip) | Выберите фото или кадр видео для статичного фона. Системный вызов проверен с тестовой заменой API |
| [Другие системы с браузером](docs/21-web.md) | [Автономный проигрыватель](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-web.zip) | Распакуйте ZIP и откройте `WallpaperDesk.html`. Плейлисты работают без сервера в окне или во весь экран |

[Все архитектуры и пакеты](https://github.com/KodKalcor/WallpaperDesk/releases/tag/v0.4.0) · [Шесть примеров и два плейлиста](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.4.0/WallpaperDesk-0.4.0-examples.zip) · [Результаты проверок и ограничения](docs/25-release.md)

<details>
<summary>Посмотреть интерфейс Linux, Android и браузера</summary>

<p align="center"><b>Linux · GTK</b><br><br><img src="res/linux-playlists.png" alt="Редактор плейлиста в Linux" width="900"></p>
<p align="center"><b>GNOME Shell</b><br><br><img src="res/linux-gnome.png" alt="Видео под окнами в GNOME Shell" width="900"></p>
<p align="center"><b>KDE Plasma</b><br><br><img src="res/linux-plasma.png" alt="Видео на рабочем столе KDE Plasma" width="900"></p>
<p align="center"><b>Android</b><br><br><img src="res/android-playlists.png" alt="Управление показом на планшете Android" width="900"></p>
<p align="center"><b>Браузер</b><br><br><img src="res/web-playlists.png" alt="Автономный проигрыватель с плейлистом" width="900"></p>

</details>

## Возможности

Ниже описана версия для Windows. Инструкции для других систем собраны в разделе [Платформы](#платформы).

| Задача | Как это работает |
| --- | --- |
| Фото | JPEG и PNG, поворот по EXIF, цвет под прозрачными областями. После вывода кадра нет таймера перерисовки |
| Видео | Локальные MP4 с H.264. Media Foundation и Direct3D 11 обрабатывают кадры на видеокарте |
| Плейлисты | По кругу, в случайном порядке, один проход, по часам, по теме или при входе в систему |
| Звук | Дорожка AAC с одного выбранного экрана, отдельная громкость и быстрое отключение из трея |
| Видеокарты | Автовыбор по монитору, приоритет экономии или скорости. Проверка [Intel, AMD, NVIDIA и других адаптеров](docs/12-gpu.md) |
| Библиотека | Поиск по имени, избранное, сортировка, фильтры по типу и доступности. Миниатюры загружаются в фоне |
| Мониторы | Независимые обои, копии или общая панорама. На группу экранов с одним видео нужен один декодер |
| Автоматизация | При запуске игры или переходе в другую программу можно убрать звук, поставить обои на паузу, выгрузить их или переключить раскладку |
| Масштаб | Заполнить, вписать, растянуть или расположить по центру. Цвет полей можно изменить |
| Восстановление | Если новый файл не открылся, прежнее назначение сохраняется. Перемещённый файл можно указать заново |

Сборки Windows x64 и x86 проверены в Windows 11 x64 с Explorer. Для ARM64 проверены структура EXE и пакеты, запуск на устройстве ещё предстоит. Видео требует Media Foundation и аппаратного декодирования H.264 с выводом NV12. Для начала рекомендуем SDR-видео 1080p с частотой до 30 кадров/с. При отсутствии подходящего декодера остаются доступны фотографии.

## Первый запуск

1. Установите программу для своей учётной записи или распакуйте ZIP целиком и запустите `WallpaperDesk.exe`.
2. Перетащите файлы в окно или нажмите **Добавить**. Для знакомства с программой выберите **Добавить примеры**.
3. Выберите монитор справа вверху. Команда **Определить экраны** покажет их номера.
4. Выберите обои, проверьте масштаб и нажмите **Применить к экрану**. Двойной щелчок по карточке сразу применяет обои.

Закройте библиотеку, когда закончите настройку. Окно и кэш миниатюр выгрузятся. Вернуться в библиотеку можно через значок в области уведомлений.

## Плейлисты

Откройте **Плейлисты** через `Ctrl+L`, создайте список и нажмите **Добавить шаг**. Для каждого файла можно выбрать масштаб, время показа и длительность. Укажите 0 секунд, чтобы дождаться конца видео или показывать фото одну минуту. Выберите монитор и нажмите **Запустить показ**.

<p align="center"><img src="res/windows-playlists.png" alt="Плейлист Времена дня на пять шагов с расписанием для первого экрана" width="900"></p>

Кнопка **Остановить показ** оставит текущую фотографию или видео на экране. В [руководстве по плейлистам](docs/13-playlists.md) есть пример расписания и команды для его редактирования.

В режиме **По теме** поставьте светлые обои первым шагом, тёмные вторым. Режим **При входе** переключает обои при новом входе в Windows. При перезапуске программы в том же сеансе текущий шаг сохраняется.

В меню плейлистов можно открыть или сохранить файл [`.wdlist`](docs/16-wdlist.md). Для первого запуска попробуйте [Tour.wdlist](examples/Tour.wdlist) со сменой обоев примерно каждые десять секунд или [Day.wdlist](examples/Day.wdlist) с расписанием по местному времени. Скопируйте вместе со списком все шесть медиафайлов.

## Экраны

Откройте **Экраны** через `Ctrl+M`. Отметьте мониторы, выберите режим и нажмите **Применить**. Для общего видео на двух экранах выберите **Панорама**. Сохраните [раскладку экранов](docs/23-layouts.md), чтобы вернуться к ней одной командой.

<p align="center"><img src="res/windows-layouts.png" alt="Общая панорама на двух мониторах" width="900"></p>

## Настройки

Откройте **Настройки** в верхней части окна. Изменения применяются сразу. По умолчанию выбран профиль **Баланс**, предел 30 кадров/с, пауза при перекрытии и работе от батареи. Автозапуск включается по желанию.

**Звук** при первом запуске выключен. Для атмосферного видео включите звуковую дорожку, выберите один экран и отрегулируйте громкость. [Подробнее о звуке](docs/14-audio.md).

<p align="center"><img src="res/windows-settings.png" alt="Профили нагрузки, ограничение частоты кадров, питание и тема WallpaperDesk" width="900"></p>

| Профиль | Поведение |
| --- | --- |
| Баланс | Видео приостанавливается на перекрытом экране. Через 30 секунд непрерывной автоматической паузы проигрыватель закрывается |
| Экономия | Предел 15 кадров/с. При перекрытии видео сразу выгружается, на батарее выгружаются все обои |
| Игра | Полноэкранное приложение на переднем плане освобождает ресурсы обоев на всех экранах |
| Свой | Выберите 15, 24, 30 или 60 кадров/с и настройте реакцию на перекрытие и питание |

Предел FPS регулирует вывод кадров. Декодер может читать больше кадров, если они нужны для восстановления следующего изображения. На паузе программа прекращает запросы новых кадров.

**Чтобы оставить фотографию без фоновых процессов**, откройте меню `…` рядом с названием фотографии и выберите **Оставить картинку Windows и выйти**. После подтверждения программа изменит системный фон всех экранов, отключит собственный автозапуск и закроется.

## Управление

Щёлкните правой кнопкой по значку в трее. **Пауза** сохраняет последний кадр, **Выгрузить из памяти** закрывает проигрыватели, **Автоматически** возвращает выбранные правила. **Выйти из WallpaperDesk** закрывает программу и открывает обычный фон Windows.

[Правила приложений и горячие клавиши](docs/24-controls.md) доступны в настройках. Например, укажите для видеозвонков действие **Без звука**. При переходе в другое приложение снова подействуют обычные настройки. Глобальные клавиши назначаются вручную.

| Клавиши в библиотеке | Действие |
| --- | --- |
| `Ctrl+O` / `Ctrl+F` | Добавить файлы / перейти к поиску |
| Стрелки, `Home`, `End` | Выбрать карточку |
| `Пробел` / `Enter` | Открыть предпросмотр / применить |
| `F` / `Delete` | Переключить избранное / убрать запись из библиотеки |
| `Ctrl+L` | Открыть плейлисты |
| `Ctrl+M` | Настроить экраны и сохранить раскладку |
| `Ctrl+R` / `Ctrl+K` | Открыть правила приложений / горячие клавиши |
| `Ctrl+P` / `F5` | Переключить общую паузу / обновить список |
| `Esc` | Закрыть предпросмотр или вернуться в библиотеку |

Библиотека и настройки хранятся в `%LOCALAPPDATA%\WallpaperDesk`. Программа запоминает путь к оригиналу. Удаление карточки оставляет файл на диске. Перед обновлением или удалением завершите программу через трей. Сохраните копию библиотеки, если может понадобиться возврат на 0.1.0. Схема базы обновляется при первом запуске. Для ZIP-версии сначала выключите автозапуск.

Если обои не дают запустить библиотеку, выполните `WallpaperDesk.exe --safe`. В этом режиме можно снять проблемное назначение. Кнопка **Сохранить отчёт** в настройках создаёт локальный текстовый файл без имён и путей к обоям.

## О программе

Разработчик — [KodKalcor](https://github.com/KodKalcor)<br>
Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

## Командная строка

`wdctl.exe` находится рядом с программой. Номера экранов начинаются с 1. Команда `add` возвращает идентификатор файла. В примере первый добавленный файл получил номер 1.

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

Список команд доступен через `.\wdctl.exe help`. Для запуска в трее используйте `WallpaperDesk.exe --tray`.

## Сборка для Windows

Ядро и версия для Windows написаны на **C23**. Для сборки x86, x64 и ARM64 в PowerShell 7 используйте [инструкцию по LLVM-MinGW](docs/15-windows-builds.md). Скрипт проверяет контрольные суммы инструментов и готовые пакеты.

Для локальной сборки через GCC нужны компилятор версии 15 или новее с поддержкой C23, MinGW-w64, CMake, Ninja и SQLite. В терминале **MSYS2 MINGW64** выполните следующие команды из корня проекта.

```bash
pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,sqlite3}
cmake -S . -B out/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/release
ctest --test-dir out/release --output-on-failure
cmake --install out/release --prefix out/portable
```

Запустите `out/portable/WallpaperDesk.exe`. Сборка включает три изображения и три бесшумных ролика. FFmpeg нужен только для повторной генерации роликов.

[Документация разработчика](docs/README.md) · [Примеры](examples) · [Лицензия MIT](LICENSE) © 2026 KodKalcor
