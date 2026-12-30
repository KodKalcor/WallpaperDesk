<p align="center">
  <img src="res/logo-header.svg" alt="WallpaperDesk" width="1000"><br><br>
  <a href="#платформы">Платформы</a> •
  <a href="#первый-запуск">Первый запуск</a> •
  <a href="#возможности">Возможности</a> •
  <a href="#плейлисты">Плейлисты</a> •
  <a href="#экраны">Экраны</a> •
  <a href="#настройки">Настройки</a> •
  <a href="#управление">Управление</a> •
  <a href="#сборка-для-windows">Сборка</a><br>
  <b>Русский</b> | <a href="docs/README-EN.md" lang="en">English</a>
</p>

**WallpaperDesk** показывает локальные фото и видео на рабочем столе. Соберите плейлист со звуком из видео, настройте смену по часам или по теме системы. В Windows растяните панораму на несколько мониторов или назначьте каждому свои обои.

<p align="center">
  <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x64.msi"><b>Установить для Windows x64 · 0.5.0</b></a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x64.zip">Windows ZIP</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-android.apk">Android APK</a>
  &nbsp; · &nbsp; <a href="#платформы">Linux, macOS и iOS</a>
  &nbsp; · &nbsp; <a href="https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/SHA256SUMS.txt">SHA-256</a>
</p>

<p align="center"><img src="res/windows-home.png" alt="Библиотека WallpaperDesk с шестью обоями и предпросмотром видео на первом экране" width="900"></p>

## Платформы

| Система | Загрузка | Как запустить |
| --- | --- | --- |
| [Windows](docs/15-windows-builds.md) | x64 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x64.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x64.zip)<br>x86 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x86.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-x86.zip)<br>ARM64 [MSI](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-arm64.msi) · [ZIP](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-windows-arm64.zip) | Установите MSI или распакуйте ZIP и откройте `WallpaperDesk.exe`. Сборки x64 и x86 проверены на Windows 11 x64 |
| [Linux](docs/17-unix.md) | [DEB x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-linux-x64.deb) · [DEB ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-linux-arm64.deb) · [TAR x64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-linux-x64.tar.gz) · [TAR ARM64](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-linux-arm64.tar.gz) | Установите DEB или распакуйте TAR и запустите `./wallpaperdesk --gui`. Поддерживаются X11 и Wayland с wlr-layer-shell. Дополнения для GNOME и KDE приведены ниже |
| [Android и Android TV](docs/18-android.md) | [APK](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-android.apk) | Добавьте файлы и выберите живые обои в системном окне. На ТВ доступен полноэкранный показ. Тестовая подпись, проверено в эмуляторе |
| [macOS 11+](docs/19-macos.md) | [Intel и Apple Silicon](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-macos-universal.zip) | Экспериментальная сборка `WallpaperDesk.app`. Подпись ad hoc, без нотариального заверения. Запуск на Mac ещё требует проверки |
| [iOS и iPadOS 16+](docs/20-ios.md) | [Проект Xcode](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-ios-source.zip) | Соберите и подпишите приложение в Xcode. Плейлист работает в приложении. Сохраните кадр и выберите его в настройках обоев |

**Дополнения для Linux** · [GNOME Shell 49–51](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-gnome-shell.zip) ([установка](docs/27-gnome.md)) · [KDE Plasma 6](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-plasma6.zip) ([установка](docs/26-plasma.md))

[Описание выпуска](https://github.com/KodKalcor/WallpaperDesk/releases/tag/v0.5.0) · [Шесть примеров и два плейлиста](https://github.com/KodKalcor/WallpaperDesk/releases/download/v0.5.0/WallpaperDesk-0.5.0-examples.zip) · [Результаты проверок и ограничения](docs/30-release.md)

<details>
<summary>Посмотреть интерфейс Linux и Android</summary>

<p align="center"><b>Linux · GTK</b><br><br><img src="res/linux-playlists.png" alt="Редактор плейлиста в Linux" width="900"></p>
<p align="center"><b>GNOME Shell</b><br><br><img src="res/linux-gnome.png" alt="Видео под окнами в GNOME Shell" width="900"></p>
<p align="center"><b>KDE Plasma</b><br><br><img src="res/linux-plasma.png" alt="Видео на рабочем столе KDE Plasma" width="900"></p>
<p align="center"><b>Android</b><br><br><img src="res/android-playlists.png" alt="Управление показом на планшете Android" width="900"></p>

</details>

## Возможности

Ниже описана версия для Windows. Инструкции для других систем собраны в разделе [Платформы](#платформы).

| Задача | Как это работает |
| --- | --- |
| Фото | [JPEG, PNG, BMP, TIFF, WebP, HEIC, HEIF и AVIF](docs/28-media.md#фотографии). Поворот по EXIF, цвет под прозрачными областями. У неподвижного фона нет таймера кадров |
| Видео | [MP4, M4V, MOV, MKV и WebM](docs/28-media.md#видео). Аппаратное декодирование H.264, HEVC, VP9 и AV1 через Media Foundation и Direct3D 11 |
| Плейлисты | По кругу, в случайном порядке, один проход, по часам, по теме или при входе в систему |
| Звук | Дорожка AAC, Opus или Vorbis с одного выбранного экрана, отдельная громкость и быстрое отключение из трея |
| Видеокарты | Автовыбор по монитору, приоритет экономии или скорости. Проверка [Intel, AMD, NVIDIA и других адаптеров](docs/12-gpu.md) |
| Библиотека | Поиск по имени, избранное, сортировка, фильтры по типу и доступности. Миниатюры загружаются в фоне |
| Мониторы | Независимые обои, копии или общая панорама. На группу экранов с одним видео нужен один декодер |
| Автоматизация | При запуске игры или переходе в другую программу можно убрать звук, поставить обои на паузу, выгрузить их или переключить раскладку |
| Масштаб | Заполнить, вписать, растянуть или расположить по центру. Цвет полей можно изменить |
| Восстановление | Если новый файл не открылся, прежнее назначение сохраняется. Перемещённый файл можно указать заново |

Сборки Windows x64 и x86 проверены в Windows 11 x64 с Explorer. Для ARM64 проверены структура EXE и пакеты, запуск на устройстве ещё предстоит. Для некоторых форматов нужны дополнительные кодеки Windows. Для видео требуются Media Foundation и аппаратное декодирование выбранного формата с выводом NV12. Для начала рекомендуем MP4 с H.264, SDR, 1080p и частотой до 30 кадров/с. При отсутствии подходящего декодера остаются доступны фотографии.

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
| Баланс | Видео приостанавливается на перекрытом экране. По умолчанию через 30 секунд автоматической паузы проигрыватель закрывается |
| Экономия | Предел 15 кадров/с. При перекрытии видео сразу выгружается, на батарее выгружаются все обои |
| Игра | Полноэкранное приложение на переднем плане освобождает ресурсы обоев на всех экранах |
| Свой | Выберите 15, 24, 30 или 60 кадров/с и настройте реакцию на перекрытие и питание |

В настройках можно изменить задержку выгрузки или выбрать **Не выгружать**. При возвращении на рабочий стол проигрыватель [продолжит с сохранённой позиции](docs/28-media.md#возврат-после-выгрузки), если файл поддерживает перемотку. При ручной паузе последний кадр остаётся в памяти.

Предел FPS регулирует вывод кадров. Декодер может читать больше кадров, если они нужны для восстановления следующего изображения. На паузе программа прекращает запросы новых кадров.

**Чтобы оставить фотографию без фоновых процессов**, откройте меню `…` рядом с названием JPEG или PNG и выберите **Оставить картинку Windows и выйти**. После подтверждения программа изменит системный фон всех экранов, отключит собственный автозапуск и закроется.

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

Библиотека и настройки хранятся в `%LOCALAPPDATA%\WallpaperDesk`. Программа запоминает путь к оригиналу. Удаление карточки оставляет файл на диске. Перед обновлением или удалением завершите программу через трей. Перед обновлением схемы программа автоматически сохраняет [резервную копию базы](docs/29-upgrade.md). Она содержит настройки и каталог. Оригиналы фото и видео в неё не входят. Для ZIP-версии сначала выключите автозапуск.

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
