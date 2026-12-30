[WallpaperDesk](../README.md) · [Документация](README.md) · [Плейлисты](16-wdlist.md)

# macOS

Разработчик — [KodKalcor](https://github.com/KodKalcor)

Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Экспериментальная сборка для macOS 11 и новее объединяет Intel x86‑64 и Apple Silicon arm64. В архиве находится `WallpaperDesk.app` с редактором AppKit, примерами, плейлистами и лицензией. Обе архитектуры собраны кросс-компилятором. В этой версии проверены структура пакета, обе части Mach-O, права запуска и целостность кода и ресурсов. Запуск приложения и поведение окон на Mac ещё требуют проверки.

Архив содержит локальную подпись ad hoc. Сертификат Developer ID и [нотариальное заверение Apple](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) отсутствуют. macOS может заблокировать загруженное приложение. Для разработки на Mac предусмотрена сборка из исходников.

## Редактор

1. Откройте **Примеры** или добавьте локальные файлы. **Открыть** загружает список `.wdlist`. Для видео подходят MP4 и MOV с поддерживаемыми системой кодеками. Для фотографий предусмотрены JPEG, PNG, HEIC и другие форматы Image I/O.
2. Выберите шаг, измените длительность, местное время и масштаб. В режиме «По теме» первый шаг предназначен для светлой темы macOS, второй для тёмной. Для каждого окна используется его [фактическое оформление](https://developer.apple.com/documentation/appkit/nsappearance/bestmatch%28from%3A%29) и [уведомление о его смене](https://developer.apple.com/documentation/appkit/nsview/viewdidchangeeffectiveappearance%28%29). Остальные шаги можно выбрать вручную. Режим «Вход в Windows» работает как цикл и сохраняет настройку при экспорте. В режиме «По часам» задайте разное время начала каждому шагу. Ноль секунд означает 60 секунд для фотографии или естественную длину ролика.
3. Выберите экран и при необходимости громкость. **Просмотр** открывает отдельное окно. **Применить обои** запускает показ на выбранном экране. Можно повторить назначение для другого монитора. Одновременно воспроизводится звук одного экрана.
4. После закрытия редактора управление доступно из строки меню. Можно переключать шаги, поставить показ на паузу, отключить звук и остановить все экраны. Выход из программы убирает окна показа.
5. Если нужна обычная статическая фотография, используйте **Установить фото в macOS**. Это отдельное действие вызывает [NSWorkspace](https://developer.apple.com/documentation/appkit/nsworkspace/setdesktopimageurl(_:for:options:)) и сохраняет системный фон после выхода. Для возврата выберите другую фотографию в настройках macOS.

Последний применённый список сохраняется в `~/Library/Application Support/WallpaperDesk/current.wdlist`, громкость, автоматическая пауза и задержка выгрузки — в настройках приложения. Автозапуск по входу в сеанс не включается. Для независимого хранения сценариев используйте **Сохранить**.

## Пауза и память

Нажмите **Пауза / Пуск**, чтобы остановить показ и оставить текущий кадр на экране. Настройка **Выгружать видео при автопаузе** действует на все экраны. При перекрытии фона или отключении экрана AVPlayer останавливается. По умолчанию через 30 секунд приложение освобождает проигрыватель. Вариант **Никогда** сохраняет его в памяти до смены шага или остановки показа.

При выгрузке приложение запоминает [позицию ролика](https://developer.apple.com/documentation/avfoundation/avplayer/currenttime%28%29). После возврата оно запрашивает [переход к сохранённому времени](https://developer.apple.com/documentation/avfoundation/avplayer/seek%28to%3Atolerancebefore%3Atoleranceafter%3A%29). Переход может потребовать дополнительного декодирования. До появления кадра звук выключен. Для обычного плейлиста оставшееся время шага отсчитывается с появления изображения. Расписание и тема проверяются при возврате.

## Терминал

```sh
app="./WallpaperDesk.app/Contents/MacOS/WallpaperDesk"
"$app" --version
"$app" --check --playlist "./WallpaperDesk.app/Contents/Resources/examples/Day.wdlist"
"$app" --gui --playlist "$HOME/Pictures/Day.wdlist"
"$app" --backend preview --unload-after 15 --volume 0 -- "$HOME/Movies/Sea.mp4"
"$app" --screen 1 --playlist "$HOME/Pictures/Day.wdlist"
```

Список экранов начинается с единицы. В режиме `--backend mac` приложение создаёт окно без рамки над системным фоном. Мышь и клавиатура остаются у рабочего стола и других приложений. `--no-auto-pause` отключает паузу от перекрытия окна. Параметр `--unload-after` принимает число секунд от 1 до 3600 или `never`. При сне и смене активного сеанса пауза сохраняется. Сигналы `USR1` и `USR2` переключают шаги, `HUP` ставит на паузу или продолжает, `TERM` завершает работу.

## Архитектура и сборка

- Реализация написана на C23. Для AppKit используются типизированные вызовы [Objective-C Runtime](https://developer.apple.com/documentation/objectivec/objc_msgsend) из C. При возврате больших структур Intel и ARM64 используют разные соглашения вызова.
- Image I/O декодирует фотографию вне главной очереди. После установки изображения постоянная перерисовка отсутствует. Видео передаётся [AVPlayerLayer](https://developer.apple.com/documentation/avfoundation/avplayerlayer). Декодер выбирает AVFoundation.
- Для окон используется [уровень рабочего стола](https://developer.apple.com/documentation/coregraphics/cgwindowlevelforkey%28_%3A%29) и [состояние видимости](https://developer.apple.com/documentation/appkit/nswindow/occlusionstate-swift.property).
- Пакет предполагает современный компилятор с поддержкой финального C23. Для локальной проверки в macOS с установленными инструментами разработчика и CMake выполните следующие команды.

```sh
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build-mac --parallel
ctest --test-dir build-mac --output-on-failure
codesign --force --sign - build-mac/WallpaperDesk.app
codesign --verify --strict build-mac/WallpaperDesk.app
open build-mac/WallpaperDesk.app
```

Сценарий `python3 tools/package-macos.py build-mac/WallpaperDesk.app/Contents/MacOS/WallpaperDesk` формирует ZIP. Для кросс-сборки можно передать путь к [rcodesign](https://gregoryszorc.com/docs/apple-codesign/main/) через `--rcodesign`. Пакет проверяется по контрольным суммам каждой страницы кода, `Info.plist`, таблице `CodeResources` и её записям. Такая проверка не заменяет тест на устройстве.

Для проверки на Mac запустите оба примера, перекройте рабочий стол, проверьте сон и возврат, переход между Spaces, отсоединение экрана и работу с разными коэффициентами Retina. На каждом мониторе отдельно проверьте клики по значкам, смену разрешения и звук. Для измерения нагрузки используйте Activity Monitor и Instruments при одинаковых разрешении, файле и частоте кадров.
