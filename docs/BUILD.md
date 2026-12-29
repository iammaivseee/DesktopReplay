# Сборка DesktopReplay

## Требования

| Компонент | Проверенная версия | Примечание |
| --- | --- | --- |
| Windows | 11 26200 x64 (также целится Windows 10 22H2) | x64 |
| Visual Studio Build Tools 2022 | 17.14 | workload `Microsoft.VisualStudio.Workload.VCTools`, Windows 11 SDK 22621 |
| CMake | 4.4.4 | ≥ 3.25 |
| Ninja | 1.13.2 | |
| Qt | 6.8.3 msvc2022_64 | модули `qtmultimedia`, `qtimageformats`, `qtshadertools` |
| FFmpeg | shared GPL build `N-129746-g840e827cc0-20261209` | `E:\ffmpeg` (BtbN win64-gpl-shared), библиотеки `avcodec`, `avformat`, `avutil`, `swscale`, `swresample` |
| vcpkg | baseline `d8503b31b695e197a6ed7e0a3005f8f8dfa433b5` | manifest-режим, зависимости `spdlog`, `gtest` |
| Git, PowerShell 5.1+ | | |

FFmpeg нужен только для целей кодирования (`dr_encode`, `dr_export_probe`). Если SDK нет, конфигурация
выдаёт предупреждение и собирает остальное без кодирования. Путь переопределяется переменной
`FFMPEG_ROOT` или `-DDR_FFMPEG_ROOT=<path>`.

В версии 1.0.0 нужен модуль Qt Multimedia. Для записи и обрезки используется SDK из `DR_FFMPEG_ROOT`, для просмотра — мультимедийный плагин Qt и поставляемый с ним FFmpeg 7.1. У этих двух наборов DLL разные номера версий. Сохраняйте оба набора при упаковке, включая каталоги `multimedia` и `qml/QtMultimedia`. Скрипт упаковки проверяет наличие компонентов воспроизведения из Qt 6.8.3.

## Расположение зависимостей

Скрипты ожидают:

- Qt: `C:\Qt\6.8.3\msvc2022_64`;
- vcpkg: `E:\vcpkg` (переопределяется переменной окружения `VCPKG_ROOT`).

Пути заданы в `CMakePresets.json`. Если они отличаются, измените `CMAKE_PREFIX_PATH` и
`CMAKE_TOOLCHAIN_FILE` в пресете или создайте `CMakeUserPresets.json`.

## Установка FFmpeg

Используется готовая shared-сборка BtbN (GPL):

```powershell
curl.exe -L -o E:\ffmpeg-shared.zip `
  "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl-shared.zip"
tar -xf E:\ffmpeg-shared.zip -C E:\
Rename-Item E:\ffmpeg-master-latest-win64-gpl-shared E:\ffmpeg
```

Проверка: `E:\ffmpeg\bin\ffmpeg.exe -encoders | Select-String h264_nvenc`. CMake ищет SDK в
`E:\ffmpeg`, затем в `%FFMPEG_ROOT%`; путь можно задать через `-DDR_FFMPEG_ROOT`. DLL FFmpeg
копируются в каталог сборки автоматически.

## Сборка

```powershell
# Debug
.\scripts\build.ps1 -Preset debug

# Release (RelWithDebInfo)
.\scripts\build.ps1 -Preset release
```

Скрипт сам находит Visual Studio через `vswhere`, импортирует окружение MSVC
(`Enter-VsDevShell`) и вызывает:

```powershell
cmake --preset debug
cmake --build --preset debug
```

Ручная сборка из **Developer PowerShell for VS 2022**:

```powershell
cmake --preset debug
cmake --build --preset debug
```

Первая конфигурация скачивает и собирает `spdlog` и `gtest` через vcpkg; это занимает несколько
минут и кэшируется в `E:\vcpkg\installed` и `E:\vcpkg\buildtrees`.

## Тесты

```powershell
.\scripts\test.ps1 -Preset debug
# либо
ctest --preset debug --output-on-failure
```

Тесты конфигурации, кодека монитора, курсора и libx264 не требуют GPU и рабочего стола (libx264 —
программный энкодер). Тесты аппаратных энкодеров и реального захвата выполняются вручную через
пробники на интерактивном сеансе Windows.

## Проверка захвата (`dr_capture_probe`)

Консольный пробник реально захватывает рабочий стол через DXGI Desktop Duplication и сохраняет
последний кадр в PNG. Он не требует Qt-плагинов платформы и запускается напрямую:

```powershell
# Список мониторов и их стабильных id
.\out\build\debug\dr_capture_probe.exe --list

# Захватить 10 кадров основного монитора и сохранить PNG
.\out\build\debug\dr_capture_probe.exe --frames 10 --out out\capture.png

# Захватить конкретный монитор (id берётся из --list)
.\out\build\debug\dr_capture_probe.exe --frames 1 --monitor "00014ad6|00000000|1|\\.\DISPLAY1" --out out\capture2.png

# Проверить восстановление сессии дублирования
.\out\build\debug\dr_capture_probe.exe --frames 1 --recover --out out\capture-recover.png
```

Параметры: `--frames <n>`, `--out <path>`, `--monitor <id>`, `--timeout <ms>`, `--recover`, `--list`.
Код возврата 0 — кадр получен и записан; 2 — неверные аргументы/монитор не найден; 3 — ошибка
инициализации; 4 — ошибка получения кадра; 5 — кадры не получены.

Замечание: пробник накладывает курсор на PNG и печатает число dirty/move-прямоугольников. В
`dr_capture` метаданные кадра разбираются, но путь кодирования (Этап 3) ещё не использует их для
оптимизации. Чёрный PNG на выходе, который Windows считает подключённым, но физически выключен
(например, закрытая крышка ноутбука), — ожидаемое поведение. Проверяйте захват на активном мониторе.

## Проверка кодирования (`dr_export_probe`)

Пробник захватывает рабочий стол, конвертирует BGRA в NV12/YUV420P и пишет H.264 MP4 с постоянным
FPS. Аппаратные энкодеры получают системную память и загружают кадры на GPU внутри FFmpeg.

```powershell
# 5 секунд через NVENC (по умолчанию), 1920x1080, 30 fps
.\out\build\debug\dr_export_probe.exe --seconds 5 --out out\export.mp4

# Принудительно программный x264 (проверка fallback)
.\out\build\debug\dr_export_probe.exe --seconds 2 --encoder libx264 --out out\export-x264.mp4

# Проверка результата
E:\ffmpeg\bin\ffprobe.exe -v error -show_entries stream=codec_name,width,height,r_frame_rate -of default=nw=1 out\export.mp4
```

Параметры: `--seconds`, `--out`, `--monitor`, `--fps`, `--bitrate` (кбит/с), `--encoder`
(`h264_nvenc`, `h264_qsv`, `libx264`, `auto`). Код возврата 0 — файл записан; 4 — ни один энкодер не
открылся; 5 — ошибка захвата/кодирования. DLL FFmpeg копируются рядом с `.exe` post-build.

Ограничения текущего этапа: конвертация BGRA → NV12 выполняется на CPU через libswscale (GPU-конвертер
— следующий шаг оптимизации); нет кольцевого буфера и фоновой записи, поэтому приложение пока не
создаёт видео само. Сборка FFmpeg — GPL (`--enable-gpl`), это влияет на лицензию распространяемых
бинарников.

## Запуск

Qt-библиотеки не копируются рядом с `.exe`. Запускайте через скрипт, который добавляет `bin` Qt в
`PATH`:

```powershell
.\scripts\run.ps1 -Preset debug
```

Либо вручную:

```powershell
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
.\out\build\debug\DesktopReplay.exe
```

Данные приложения:

- настройки: `%LOCALAPPDATA%\DesktopReplay\DesktopReplay\settings.json`
  (точный путь печатается в лог и виден на странице Overview);
- логи: `%LOCALAPPDATA%\DesktopReplay\DesktopReplay\logs\desktopreplay.log`;
- ролики (позже): `%USERPROFILE%\Videos\DesktopReplay`.

Каталог настроек создаёт `QStandardPaths::AppConfigLocation` с учётом организации и имени
приложения, поэтому вложенность может отличаться; приложение использует фактический путь, а не
жёстко заданный.

## Проверка обновлений через GitHub

Программа читает последний стабильный релиз репозитория `iammaivseee/DesktopReplay`.
Обычная отправка коммитов и запуск Windows build не публикуют обновление.
Для нового выпуска согласуйте номер версии в `CMakeLists.txt`, `src/app/version.rc`
и `installer/DesktopReplay.iss`. После сборки Release используйте `./scripts/package.ps1`.
Скрипт сверяет версии, собирает файлы в новую папку и передаёт её Inno Setup через
`StageDir`. Старая папка `out/installer-stage` может содержать предыдущую версию.
Тег релиза имеет вид `vX.Y.Z`. Приложите к релизу
`DesktopReplay-Setup-X.Y.Z.exe` размером до 512 МиБ. Программа сверяет адрес файла,
размер и поле `digest` вида `sha256:…` из GitHub API. При отсутствии этих данных
уведомление о новой версии доступно, автоматическое скачивание отключено.

Локальные тесты используют имитацию ответов. Чтобы отдельно проверить реальную загрузку,
запустите следующий тест из корня проекта. Он имитирует старую версию, скачивает файл
во временный каталог, проверяет SHA-256 и удаляет файл без запуска установщика.

```powershell
.\out\build\release\dr_tests.exe --gtest_also_run_disabled_tests --gtest_filter=UpdateLive.DISABLED_GitHubDownload
```

## Дополнительные проверки 1.0.0

Обычный тест `dr_video_ui_test` использует временные настройки и синтетический MP4. Он проверяет просмотр, обрезку, переименование и освобождение плеера при выходе со страницы. Тест не включает запись рабочего стола и не меняет настройки установленной копии.

Для проверки автоподбора на реальном адаптере выполните в PowerShell

```powershell
$env:DR_TEST_GPU_CHECK = '1'
try { .\out\build\release\dr_video_ui_test.exe }
finally { Remove-Item Env:DR_TEST_GPU_CHECK }
```

Тест временно нагружает адаптер. Параметры переносятся в поля интерфейса и сбрасываются без применения к рабочему буферу. Отдельная аппаратная проверка окна и фильтра звука описана в [методике тестирования](PERFORMANCE.md).

## Диагностика

| Симптом | Причина и решение |
| --- | --- |
| `Qt6 not found` | Неверный `CMAKE_PREFIX_PATH`; проверьте каталог `C:\Qt\6.8.3\msvc2022_64\lib\cmake\Qt6`. |
| `vcpkg.json ... manifest` | Задан неверный `CMAKE_TOOLCHAIN_FILE` или `VCPKG_ROOT`. |
| `cl.exe not found` | Сборка запущена не из Developer PowerShell. Используйте `scripts/build.ps1`. |
| Окно не появляется, процесс жив | Проверьте лог; приложение запущено без Qt в `PATH` обычно падает с сообщением об отсутствующей платформе. |
| `QML module not found` | Модуль `DesktopReplay` встроен в executable; пересоберите цель `DesktopReplay`, не запускайте `main.cpp` вручную. |

## Локальная сборка и проверка обновления 1.8.0

Соберите проект с тестами и кодированием в `out/build/edit`. Запустите из корня проекта в Developer PowerShell следующие команды.

```powershell
.\scripts\package.ps1 -BuildDir out/build/edit
$env:DR_LOCAL_INSTALLER = (Resolve-Path out/installer/DesktopReplay-Setup-1.8.0.exe).Path
ctest --test-dir out/build/edit --output-on-failure
$env:DR_LOCAL_INSTALLER = $null
```

Перед упаковкой `scripts/verify-package.ps1` проверяет наличие двух комплектов FFmpeg и модулей Qt, импорты EXE и DLL с помощью MSVC dumpbin, наличие файлов лицензий и запуск ffmpeg и ffprobe. Проверка не заменяет тест на чистой Windows и проверку юридических условий распространения.

Тест `UpdateTest.PackagedInstallerFromLocalFixture` передаёт содержимое локального файла блоками по 256 КиБ через имитацию сети и проверяет размер и SHA-256. Используется актуальный код обновлятора с номерами прежних версий 1.0.0, 1.5.0, 1.5.1, 1.5.2, 1.6.0 и 1.7.0. Без переменной окружения тест пропускается. Сетевой тест GitHub отключён отдельно. Установщик в этих тестах не запускается.

### Регрессии 1.6–1.8

- `dr_video_ui_test --sync` проверяет 20 перемоток на 1, 2 и 8 дорожках, паузу, склейку, уровни экспорта и освобождение плееров. Запускайте с `QT_QPA_PLATFORM=offscreen`. Для проверки масштаба установите `QT_SCALE_FACTOR=1.5`.
- Основной тест интерфейса использует синтетический вход. Проверяет усиление, Push-to-Talk, отмену, потерю входа, блокировку, уход со страницы и формат отчёта. В системный буфер обмена обычного сеанса тест не пишет.
- `dr_gpu_replay_probe --auto --hour --pointer-only` выполняет 61 минуту синтетической записи с движением указателя. Создайте пустой каталог с подкаталогом `out` и запускайте из него. Проверьте поминутные показатели памяти после заполнения и декодирование `out/bench-replay.mp4`. Первую минуту считать прогревом. Для QSV добавьте `--hybrid`.

### Проверка перед распространением

1. В отдельной Windows с контрольной точкой установить 1.0.0. Повторить на отдельном снимке для последней установленной версии, если она отличается. Сохранить контрольный ролик, выбрать язык, папку, пресеты, аудиоустройства и горячие клавиши. Проверить запись до обновления.
2. Проверить локальный установщик 1.8.0 поверх старой версии. После отдельного разрешения на публикацию повторить с исходного снимка через штатное обновление GitHub. Проверить уведомление, скрытие окна, отмену, повторную загрузку и запуск установки. Нельзя считать локальный запуск установщика проверкой старого клиента GitHub.
3. Проверить номер версии, единственный экземпляр и одну реакцию на каждую горячую клавишу. Сверить настройки и исходный ролик, сохранить новый с микрофоном и системным звуком, открыть в галерее. Повторить после перезапуска Windows.
4. На отдельном ограниченном тестовом томе проверить реальную ошибку заполнения при экспорте и обрезке. Сверить контрольные суммы оригинала и уже существующих копий, отсутствие временных файлов и повтор после освобождения места. Не заполнять системный диск.

## Воспроизводимость

- Версии Qt и vcpkg-baseline зафиксированы; CMake-пресеты — источник истины.
- Обновление зависимостей сопровождается изменением `vcpkg.json`/пресетов и записью в
  `THIRD_PARTY_NOTICES.md`.
