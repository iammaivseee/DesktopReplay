# DesktopReplay — дополнение к техническому заданию (передача проекта)

## Состояние на 28 декабря 2026 г.

- Опубликованная база — 1.0.0 (`56ad5e3`). Локальная 1.4.0 находится в `out/build/edit`. Публикации 1.4.0 и установки поверх рабочей программы не было.
- Выполнены этапы [плана](docs/ROADMAP.md) до 1.4.0. См. [инструкции по монтажу](docs/USER_GUIDE.md) и [замеры](docs/PERFORMANCE.md). Ползунок микрофона действует сразу и сохраняет настройку при отпускании. Усиление проверено через декодирование контрольных сигналов.
- Локальный установщик `out/installer/DesktopReplay-Setup-1.4.0.exe` собран командой `./scripts/package.ps1 -BuildDir out/build/edit`. SHA-256 — `4CB4C28E738E3A716ADC2A3D953A962659301CD299FD9F7079029AF86F2C312D`. После пересборки контрольную сумму нужно получить заново. Проверены зависимости 104 EXE и DLL. Тесты редактора прошли на копии комплекта с добавлением тестового EXE и служебного модуля Qt `qoffscreen.dll`.
- Следующий этап перед выпуском — проверка реальной игры на ПК с одной видеокартой, AMD, аппаратного микрофона и Push-to-Talk. Для проверки обновления с 1.0.0 нужна отдельная Windows и доступная сборка обновления. Публикация требует отдельного решения владельца. Старые вспомогательные скрипты `tools/patch_gpu_*.py` в сборку не входят.

## История до 1.0.0

- Стабильный релиз [0.8.0](https://github.com/iammaivseee/DesktopReplay/releases/tag/v0.8.0) опубликован в GitHub, коммит `5210b9b`. Обновлятор 0.7.0 обнаружил релиз, показал прогресс, скачал установщик, проверил SHA-256 и перешёл в состояние готовности к установке. Установщик на рабочем компьютере не запускался.
- Локальная 0.9.0 сохранена коммитом `ebbda00`. Реализованы захват окна, фильтр звука процесса, Push-to-Talk и игровые профили. Сборка находится в `out/build/v090`.
- Версия 1.0.0 добавляет галерею, копирование фрагментов без перекодирования, автоподбор видео, выбор папки и резерв места на диске. Исправлена обработка тишины при отпускании клавиши микрофона. Основная сборка находится в `out/build/v100`, установщик — в `out/installer/DesktopReplay-Setup-1.0.0.exe`. Для повторной упаковки используйте `./scripts/package.ps1 -BuildDir out/build/v100`.
- В 1.0.0 прошли 108 автоматических проверок, в конфигурации без кодирования — 44. Сетевой тест запускается отдельно. Пройдены совместные проверки профиля игры, окна, звука, экспорта и автоподбора. Интерфейс с синтетическим MP4 протестирован также на отдельной копии комплекта DLL установщика. Проверка зависимостей 100 бинарных файлов не выявила пропусков. Подробности и методика — в [PERFORMANCE.md](docs/PERFORMANCE.md).
- Перед распространением требуется решение владельца о лицензии исходного кода, проверка комплектации и установка в изолированной Windows с предыдущей версией. Для следующих аппаратных прогонов нужны AMD, компьютер с одной физической видеокартой, реальная игра и проверка физического микрофона с Push-to-Talk. Автоматическая очистка сохранённых роликов не включена.

## Исторический срез от 10 декабря 2026 г.

Автор среза: агент OpenCode, сессия разработки DesktopReplay.
Причина создания: файл фиксирует фактическое состояние и подтверждённые проверки, чтобы следующий
разработчик продолжил с той же точки без повторного исследования.

Этот документ **дополняет** [SPECIFICATION.md](SPECIFICATION.md), не заменяя его. При расхождении
приоритет у ТЗ; здесь описано только то, что уже сделано, чем это проверено и что осталось.

---

## 1. Краткий статус

| Этап | Статус | Критерий ТЗ | Фактическое подтверждение |
| --- | --- | --- | --- |
| 1. Project Foundation | **Завершён** | Приложение собирается и запускается | Debug-сборка, 12 исходных тестов, окно с Dark/Light, сохранение настроек |
| 2. Screen Capture | **Завершён** | Фактический захват содержимого монитора | Приложение захватывает рабочий стол и показывает статус/FPS; `dr_capture_probe` сохранил PNG с курсором; 25/25 тестов проекта |
| 3. Video Encoding | **Завершён (тестовый экспорт)** | Воспроизводимый файл из реального захвата | `dr_export_probe` записал реальный рабочий стол через NVENC/QSV/libx264; ffprobe: H.264 High, 1920×1080, 30 fps, 5 с / 150 кадров; 25/25 тестов |
| 4. Replay Buffer | **Завершён, живой UI проверен** | Буфер RAM с GOP-эвикцией, постоянным FPS и MP4 snapshot | `dr_buffer_probe`: 8 с захвата, snapshot 4 с / 120 кадров; живое приложение: Alt+F10 → MP4 10.3 с (618 пакетов, ffprobe H.264 High 1920×1080 60 fps), Alt+F11 → диалог → сохранение, штатный выход с кодом 0 |
| 5–12 | Не начаты | — | — |

Захват подключён к Qt-приложению: `Application::initialize()` запускает `CaptureManager` на мониторе
из `video.monitorId` (пустой id = основной), QML показывает состояние, монитор, разрешение, FPS и
число кадров. Остановка происходит до завершения логирования, поэтому в логе остаётся
`Capture stopped on ...`.

---

## 2. Окружение и сборка (проверено на этой машине)

| Компонент | Путь / версия |
| --- | --- |
| ОС | Windows 11 26200 x64, i7-12650H, RTX 4060 Laptop + Intel UHD, 32 ГБ RAM |
| MSVC Build Tools | VS 2022 Build Tools 17.14, MSVC 14.44.35207, Windows SDK 10.0.26100 |
| CMake | 4.4.4 (`C:\Program Files\CMake\bin`) |
| Ninja | 1.13.2 |
| Qt | 6.8.3 msvc2022_64, `C:\Qt\6.8.3\msvc2022_64` (aqt, не vcpkg) |
| vcpkg | `E:\vcpkg`, manifest baseline `d8503b31b695e197a6ed7e0a3005f8f8dfa433b5`; пакеты `spdlog 1.17.0`, `gtest 1.18.0` |
| FFmpeg | **установлен**: `E:\ffmpeg`, BtbN `win64-gpl-shared` `N-129746-g840e827cc0-20261209`; GPL-сборка |

Команды (обычный PowerShell, не Developer PowerShell):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File E:\DesktopReplay\scripts\build.ps1 -Preset debug
powershell -NoProfile -ExecutionPolicy Bypass -File E:\DesktopReplay\scripts\test.ps1 -Preset debug
powershell -NoProfile -ExecutionPolicy Bypass -File E:\DesktopReplay\scripts\run.ps1 -Preset debug
```

`build.ps1` сам импортирует DevShell, настраивает и собирает пресет. `windeployqt` вызывается
post-build для `DesktopReplay` и `dr_tests`; `dr_capture_probe.exe` лежит в том же каталоге
`out\build\debug` и находит Qt DLL оттуда. Для пробника **не нужен** `-platform offscreen` — плагин
`offscreen` не разворачивается, и Qt зависает на диалоге об отсутствующей платформе.

Каталог `E:\DesktopReplay` **не является git-репозиторием**, ничего не закоммичено. CI-workflow
`.github/workflows/windows-build.yml` ни разу не запускался.

---

## 3. Что добавлено на Этапах 2–3

### 3.1. Файлы

| Файл | Назначение |
| --- | --- |
| `src/capture/MonitorId.hpp/.cpp` | Кодек стабильного id монитора (чистый Qt, покрыт тестами) |
| `src/capture/MonitorManager.hpp/.cpp` | Перечисление outputs всех DXGI-адаптеров, primary, разрешение, частота, `resolve()` |
| `src/graphics/D3D11Context.hpp/.cpp` | D3D11-устройство на адаптере выбранного монитора |
| `src/capture/DxgiCapture.hpp/.cpp` | Desktop Duplication: `acquire()`, `releaseFrame()`, `recover()`, dirty/move rects, кэш курсора |
| `src/capture/CaptureManager.hpp/.cpp` | Фоновый поток захвата, восстановление, повторное перечисление, статистика |
| `src/graphics/CursorRenderer.hpp/.cpp` | Монохромная/цветная маска DXGI → ARGB32 и композиция |
| `src/graphics/TextureSaver.hpp/.cpp` | Копирование BGRA-текстуры в `QImage` и сохранение PNG |
| `src/diagnostics/Win32Error.hpp` | Текст HRESULT/Win32 для логов |
| `tools/CaptureProbe.cpp` | Консольный пробник `dr_capture_probe` |
| `src/encode/VideoEncoder.hpp/.cpp` | FFmpeg H.264-энкодер: BGRA → NV12/YUV420P, MP4, fallback NVENC → QSV → libx264 |
| `tools/ExportProbe.cpp` | Консольный `dr_export_probe`: захват → постоянный FPS → MP4 |
| `src/app/GlobalHotkey.hpp/.cpp` | Глобальные сочетания: `RegisterHotKey`, резервный `WH_KEYBOARD_LL`-хук, защита от автоповтора |
| `tests/unit/encoder_tests.cpp` | Integration-тест libx264 (15 синтетических кадров в MP4) |
| `tests/unit/monitor_id_tests.cpp` | 7 тестов кодека id и разрешения монитора |
| `tests/unit/cursor_renderer_tests.cpp` | 4 теста монохромного/цветного курсора и композиции |
| `CMakeLists.txt` | Цели `dr_capture`, `dr_capture_probe`; линковка `dr_tests` и `DesktopReplay` с `dr_capture` |

### 3.2. API захвата

```cpp
// MonitorManager.hpp
struct MonitorInfo {
    QString id, deviceName, friendlyName, adapterName;
    QSize resolution;
    int refreshRateHz;
    QRect desktopRect;
    bool primary;
    LUID adapterLuid;
    UINT outputIndex;
};
static QList<MonitorInfo> MonitorManager::enumerate();
static MonitorInfo MonitorManager::primary(const QList<MonitorInfo>&);
static bool MonitorManager::resolve(const QString& id,
                                    const QList<MonitorInfo>&,
                                    MonitorInfo* result);  // пустой id = primary

// DxgiCapture.hpp
enum class CaptureStatus { Frame, Timeout, AccessLost, DeviceLost, Error };
struct CaptureFrame {
    ComPtr<ID3D11Texture2D> texture;  // валидна до следующего acquire()/releaseFrame()
    int64_t captureTimeNs;
    uint32_t accumulatedFrames;
    bool hasNewImage;                 // false = только метаданные/курсор
    QList<RECT> dirtyRects;
    QList<MoveRect> moveRects;        // POINT source + RECT destination
    bool cursorVisible;
    POINT cursorPosition;
    QImage cursorImage;               // ARGB32, кэшируется между кадрами
    QPoint cursorHotspot;
};
static std::unique_ptr<DxgiCapture> DxgiCapture::create(const MonitorInfo&, QString* error);
CaptureStatus acquire(int timeoutMs, CaptureFrame&, QString* error);
bool recover(QString* error);
void releaseFrame();

// CaptureManager.hpp — QObject, живёт в UI-потоке, захват идёт в std::thread
using FrameCallback = std::function<void(const CaptureFrame&)>;  // вызывается в потоке захвата
void setFrameCallback(FrameCallback);
bool start(const QString& monitorId, QString* error);
void stop();
bool isRunning() const;
CaptureState state() const;  // Stopped / Starting / Running / Recovering / Error
CaptureStats stats() const;  // frames, metadataOnlyFrames, timeouts, recoveries, fps, frameSize
```

`MonitorId` имеет формат `<luidLow:8hex>|<luidHigh:8hex>|<outputIndex>|<GDI name>`, например
`00014ad6|00000000|0|\\.\DISPLAY2`. При несовпадении LUID `resolve()` откатывается на GDI-имя, потому
что имена `\\.\DISPLAYn` стабильнее LUID при обновлении драйвера.

### 3.3. Обработка ошибок

- `DXGI_ERROR_WAIT_TIMEOUT` → `CaptureStatus::Timeout`, внешний цикл продолжает ждать.
- `DXGI_ERROR_ACCESS_LOST` → `AccessLost`; `recover()` пересоздаёт `IDXGIOutputDuplication`.
- `DXGI_ERROR_DEVICE_REMOVED`/`RESET` → `DeviceLost`; `recover()` пересоздаёт дублирование, а при
  неудаче — весь `D3D11Context`.
- Прочие HRESULT → `Error` с текстом через `win32ErrorText()`.
- `D3D11CreateDevice` с feature level 11.1 повторяется без 11.1 при `E_INVALIDARG`.

### 3.4. Кодирование

```cpp
// VideoEncoder.hpp
struct VideoEncoderConfig {
    QString outputPath;
    QSize size;
    int fps = 30;
    int bitrateKbps = 12000;
    QString preferredEncoder = "h264_nvenc";  // пусто/auto → NVENC → QSV → libx264
};
static std::unique_ptr<VideoEncoder> VideoEncoder::create(const VideoEncoderConfig&, QString* error);
bool encodeFrame(const uint8_t* bgra, int stride, int64_t pts, QString* error);
bool finish(QString* error);
QString encoderName() const;
```

- `avcodec_get_supported_config(..., AV_CODEC_CONFIG_PIX_FORMAT, ...)` выбирает NV12, затем YUV420P
  (в FFmpeg 8 поле `AVCodec::pix_fmts` удалено).
- BT.709 limited range задаётся через `sws_setColorspaceDetails` и метаданные кодека.
- Closed GOP `2 × fps`, `max_b_frames = 0`; one-frame-in/one-out интерфейс без очереди — очередь
  появится в `ReplayBuffer` (Этап 4).
- FFmpeg DLL разворачиваются рядом с `dr_export_probe.exe` и `dr_tests.exe` post-build.

---

## 4. Чем это проверено (фактические результаты)

1. Debug-сборка: `Build succeeded`, цели `DesktopReplay.exe` и `dr_capture_probe.exe`.
2. Исторический результат Этапа 3: `100% tests passed out of 25` (12 конфигурационных + 7 `MonitorId` + 4 `CursorRenderer`
   + 2 `VideoEncoder`, включая реальное кодирование 15 кадров libx264 в MP4). Текущий результат после Этапа 4 — 37/37 тестов; см. раздел 6.
3. Перечисление мониторов на этой машине:

   ```
   Monitors: 2
     00014ad6|00000000|0|\\.\DISPLAY2
       adapter: Intel(R) UHD Graphics
       resolution: 1920x1080 @ 120 Hz at (0,0) [primary]
     00014ad6|00000000|1|\\.\DISPLAY1
       adapter: Intel(R) UHD Graphics
       resolution: 1920x1080 @ 144 Hz at (1920,0)
   ```

   Оба выхода подключены к Intel UHD (Optimus: дискретный RTX 4060 не управляет дисплеями).
4. Захват с метаданными и курсором:

   ```powershell
   .\out\build\debug\dr_capture_probe.exe --frames 5 --out E:\DesktopReplay\out\capture-cursor.png
   ```

   Фактический вывод: первый кадр `newImage=no` (только указатель), затем кадры с `dirty=1..2`,
   `cursor=visible at (241,649)`, `shape=ready`; PNG 1920×1080 содержит рабочий стол **и стрелку
   курсора**. Это доказательство критерия Этапа 2.
5. Повторное создание сессии:

   ```powershell
   .\out\build\debug\dr_capture_probe.exe --frames 1 --recover --out E:\DesktopReplay\out\capture-recover.png
   ```

   Результат: `Recovering capture session...`, кадр получен, PNG записан.
6. Приложение: запуск `DesktopReplay.exe`, страница Overview показывает `Status Running`, монитор
   `\\.\DISPLAY2 — 1920×1080 @ 120 Hz`, разрешение `1920 × 1080`, FPS и число кадров. Скриншот:
   `out\app-stage2.png`. В логе: `Screen capture requested...`, `Capture started on ...`, а после
   закрытия окна — `Capture stopped on \\.\DISPLAY2` и `exiting with code 0`.
7. Второй выход (`DISPLAY1`, внутренняя панель LG 144 Гц, координаты 1920,0) дублируется без ошибок,
   но PNG полностью чёрный (`out\capture-secondary.png`). Наиболее вероятная причина: крышка ноутбука
   закрыта, панель физически выключена, хотя Windows считает output подключённым. Это **не
   подтверждённый баг захвата**, но и не доказательство корректного второго выхода. Для окончательной
   проверки нужен активный второй монитор или открытая крышка.
8. Кодирование:

   ```powershell
   .\out\build\debug\dr_export_probe.exe --seconds 5 --out E:\DesktopReplay\out\export-nvenc.mp4
   .\out\build\debug\dr_export_probe.exe --seconds 2 --encoder libx264 --out E:\DesktopReplay\out\export-x264.mp4
   .\out\build\debug\dr_export_probe.exe --seconds 2 --encoder h264_qsv --out E:\DesktopReplay\out\export-qsv.mp4
   ```

   Фактические результаты: NVENC — 150 кадров, 956 319 байт, 5.049 с; QSV — 60 кадров, 239 527
   байт; x264 — 60 кадров, 387 069 байт. `ffprobe` для всех трёх: `h264`, profile `High`, 1920×1080,
   `yuv420p`, `30/1`, длительность 5.0/2.0 с. Кадр из MP4 (`out\export-frame.png`) визуально совпадает
   с рабочим столом — цвета и ориентация корректны.

Артефакты проверки лежат в `E:\DesktopReplay\out\`:
`capture-primary.png`, `capture-cursor.png`, `capture-recover.png`, `capture-secondary.png`,
`app-stage2.png`, `export-nvenc.mp4`, `export-qsv.mp4`, `export-x264.mp4`, `export-frame.png`,
`screenshot-dark.png`, `screenshot-light.png`.

---

## 5. Известные ограничения и незавершённые места

1. **Только BGRA8.** HDR (R16G16B16A16_FLOAT), 10-битные форматы и преобразование цветового
   пространства не поддерживаются. `TextureSaver` возвращает ошибку для не-BGRA формата.
2. **Валидность кадра.** Текстура действительна только до следующего `acquire()`/`releaseFrame()`.
   `CaptureManager` вызывает callback до `releaseFrame()`, поэтому энкодер обязан скопировать
   текстуру в свою поверхность внутри callback. `CaptureFrame` намеренно не владеет копией.
3. **Один дубликат на output.** Нельзя запускать `dr_capture_probe` и приложение одновременно на
   одном мониторе: второй `DuplicateOutput` обычно получает `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE` или
   вызывает `ACCESS_LOST` у первого. При отладке закрывайте другой потребитель.
4. **Ошибки пробника пишутся в stderr, не в `desktopreplay.log`.** Пробник не инициализирует
   `Logger`; приложение — инициализирует.
5. **`friendlyName` — «Generic PnP Monitor»** на этой машине, потому что `EnumDisplayDevicesW` с
   `EDD_GET_DEVICE_INTERFACE_NAME` не используется. Для красивого списка мониторов в UI нужно
   сопоставление GDI-имени с device interface path (SetupAPI/DisplayConfig) либо EDID.
6. **Смена топологии частично обработана.** `CaptureManager` при неудачном `recover()` повторно
   перечисляет мониторы и создаёт захват заново. Но UI ещё не умеет менять монитор на лету: настройки
   читаются один раз при старте, страницы выбора монитора нет.
7. **Захват отдаёт кадры только при изменении экрана.** На статичном рабочем столе частота callback
   низкая; `ReplayEngine` формирует постоянную временную шкалу, повторяя последний кадр на фиксированном
   FPS. CPU-копирование и BGRA→NV12 остаются затратными операциями.
8. **Курсор: `MASKED_COLOR` упрощён.** Цветная маска обрабатывается как обычная BGRA; инвертированные
   пиксели монохромного курсора рисуются белым, а не инвертируют фон. Для типичных курсоров Windows это
   визуально корректно, но не является полной реализацией маски.
9. **Композиция курсора только на CPU** (в пробнике). Для энкодера нужна GPU-композиция, иначе
   появится лишняя копия кадра в RAM на каждом кадре.
10. **Нет паузы при блокировке экрана.** DXGI не захватывает secure desktop; после блокировки/разблокировки
    сессия может потеряться и восстанавливается через `recover()`. Отдельного состояния «paused» нет.
11. **Второй выход не подтверждён визуально.** Чёрный PNG на `DISPLAY1` может быть выключенной панелью;
    нужен активный второй монитор для окончательной проверки.
12. **Конвертация BGRA → NV12 на CPU.** `libswscale` копирует каждый кадр в RAM и конвертирует на
    процессоре; для 1920×1080/30 fps это работает, но является главным кандидатом на GPU-оптимизацию
    (D3D11 VideoProcessor или compute shader).
13. **Rate control не подключён к настройкам.** Битрейт задаётся параметром пробника; энкодер
    использует режим по умолчанию (VBR), поэтому фактический битрейт статичной сцены ~1.5 Мбит/с вместо
    запрошенных 12. CBR/VBR/CQP из `AppSettings` — задача следующих этапов.
14. **Живой путь приложения проверен.** `Alt+F10`/`Alt+F11`, сохранение, toast и штатное закрытие
    подтверждены запусками 10.12.2026; см. раздел 6.
15. **Конфликт глобальных сочетаний.** `Alt+F10` уже зарегистрирован оверлеем NVIDIA (Windows
    возвращает ошибку 1409), поэтому `RegisterHotKey` для него не срабатывает и включается
    низкоуровневый хук. Оба обработчика (наш и NVIDIA) могут реагировать на одно нажатие; при
    необходимости выберите в настройках NVIDIA другое сочетание. `Alt+F11` регистрируется штатно.
16. **Сохранение выполняется синхронно в UI-потоке.** Remux 600-секундного клипа может занять заметное
    время и на мгновение подвесить интерфейс; вынос экспорта в отдельную очередь — задача этапа 5.
17. **FFmpeg — GPL-сборка.** `--enable-gpl` означает GPL-3.0 для распространяемых бинарников; до
    выбора лицензии проекта распространять сборки нельзя. Альтернатива — LGPL-сборка без GPL.
18. **Аппаратные энкодеры зависят от машины.** NVENC/QSV проверены на RTX 4060 + Intel UHD; на другой
    конфигурации возможен fallback на libx264. CI не может проверять GPU-энкодеры.

---

## 6. Что делать дальше (рекомендованный порядок)

### Реализовано в текущей итерации

- `CaptureManager`: фоновый поток, цикл `acquire(100 мс)`, callback до `releaseFrame()`,
  восстановление (3 попытки `recover()`, затем повторное перечисление и пересоздание), статистика,
  корректная остановка с join.
- Метаданные: `CaptureFrame` содержит `hasNewImage`, `QList<RECT> dirtyRects`, `QList<MoveRect>`
  (`POINT source` + `RECT destination`); разбираются `GetFrameMoveRects`/`GetFrameDirtyRects`.
- Курсор: кэш позиции/видимости (DXGI присылает их только в кадрах с обновлением указателя),
  `GetFramePointerShape`, рендеринг монохромной и цветной маски, композиция в пробнике.
- Интеграция: `Application` запускает захват на `video.monitorId`, QML показывает статус/монитор/
  разрешение/FPS/кадры; `Application::shutdown()` останавливает захват до `logging::shutdown()`. При автоматическом запуске
  подтверждены старт NVENC 1920×1080 @ 60 fps и DXGI на DISPLAY2; GUI оставался активен до внешней остановки процесса.
- Кодирование: FFmpeg SDK установлен, `VideoEncoder` (NVENC → QSV → libx264, NV12/YUV420P, MP4),
  `dr_export_probe`, integration-тест. Реальный MP4 проверен `ffprobe` и извлечённым кадром.
- Горячие клавиши: `Alt+F10` — мгновенное сохранение 60 с, `Alt+F11` — диалог выбора длительности.
  На Windows сочетания регистрируются через `RegisterHotKey`; если сочетание уже занято другим
  процессом (на этой машине `Alt+F10` занят оверлеем NVIDIA, ошибка 1409), включается резервный
  низкоуровневый `WH_KEYBOARD_LL`-хук. Привязки в QML остаются запасным путём для окна в фокусе.
- Сохранение: диалог выбора длительности темизирован (фон, заголовок, ComboBox и его popup, кнопки),
  центрируется поверх окна, список содержит 15/30/60/120/180/300/600/605 с и выбирает максимальный
  пресет, помещающийся в буфер. После сохранения показывается toast с путём или текстом ошибки;
  имя файла содержит миллисекунды, поэтому быстрые повторные сохранения не перезаписывают друг друга.
- Настройки: схема поднята до версии 2. Миграция переводит старые дефолты `Alt+F9`/`Alt+F10` в
  `Alt+F10`/`Alt+F11` и `replayBuffer.maxDurationSeconds` 600 → 605, не трогая явно изменённые
  пользователем значения. Буфер 605 с выбран потому, что эвикция идёт целыми GOP и ровно 600 с
  практически не набирались.
- Оформление: палитра Qt Quick Controls заполняется из `ThemeManager` (Basic-стиль больше не
  навязывает светлые цвета), тёмная тема дополнительно перекрашивает нативный заголовок окна через
  `DwmSetWindowAttribute`. Проверены скриншотами светлая и тёмная темы.
- Навигация: левая панель сгруппирована по папкам Overview / Replay / Capture / Audio / Settings;
  пункты переключают страницы-заглушки, активный пункт подсвечен. Это скелет для наполнения
  настройками на следующих этапах.

### Подтверждённые проверки этапа 4

- `Application` соединяет `CaptureManager::FrameCallback` с `ReplayEngine`: Текстура читается в `QImage` внутри callback до `releaseFrame()`; worker повторяет последний кадр
  для постоянного FPS.
- `ReplayBuffer`: `std::deque<ReplayPacketPtr>`, учёт памяти, эвикция целыми GOP и изоляция по `sessionId`.
- Параметры буфера и энкодера читаются из `video`/`replayBuffer` в настройках приложения.
- Snapshot хранит разделяемые ссылки на пакеты от выбранного keyframe и экспортируется remux в MP4.
- Проверка probe: 8 секунд захвата, GOP-буфер в RAM и валидный snapshot MP4 подтверждены ffprobe.
- Живой прогон 13:28: NVENC 1920×1080 @ 60 fps, DXGI DISPLAY2, буфер 605 с; `Alt+F10` сохранил
  `Replay_20261210_132857_269.mp4` (618 пакетов, 2.3 МБ), ffprobe: H.264 High, 1920×1080,
  yuv420p, 60 fps, 10.3 с. После `WM_CLOSE` процесс завершился сам, в логе `Capture stopped`,
  `Video encoder finished: 862 frame(s)` и `exiting with code 0`.
- Живой прогон 13:27: `Alt+F11` открыл темизированный диалог, Enter сохранил клип
  `Replay_20261210_132726_625.mp4` (680 пакетов, 2.4 МБ) и показал toast «Replay saved (15 s)».
- `Alt+F10` при активном окне подтверждён скриншотами с toast; сочетание продолжает работать и без
  фокуса на окне благодаря глобальному хуку.
- Глобальность проверена отдельно: окно DesktopReplay было не в фокусе (foreground — OpenCode),
  нажатие `Alt+F10` всё равно сохранило `Replay_20261210_133035_445.mp4` (620 пакетов, 2.4 МБ).
- 37/37 тестов проходят после миграции настроек и изменений UI.

### Шаг B. Этап 5 (Replay Export) — реализовано

- `ReplayExporter`: фоновая очередь не более чем из 4 ожидающих задач, экспорт не блокирует
  захват и кодирование. `ReplayNaming` формирует имя
  `Replay_YYYY-MM-DD_HH-mm-ss_duration.ext`, добавляет суффиксы `_2`, `_3`, если имя занято.
- Экспорт пишется во временный `.part` и переименовывается только после успешного trailer;
  при ошибке временный файл удаляется. Поддержаны MP4 и MKV (remux без перекодирования).
- Нормализация PTS/DTS привязана к первому пакету выбранного диапазона; snapshot всегда
  начинается с keyframe, поэтому клип независимо декодируется.
- UI: строка ожидающих экспортов в панели Replay buffer, общий toast «Saving replay…» /
  «Replay saved» для кнопки, горячей клавиши и диалога, звуковой сигнал через `MessageBeep`
  при включённом `notifications.soundEnabled`. Позиция и длительность toast берутся из
  `notifications.position` и `notifications.durationMs`.
- Живой прогон 13:39: MP4 `Replay_2026-12-10_13-39-01_10s.mp4` — 618 пакетов, 10.3 с,
  H.264 High 1920×1080 60 fps; MKV `Replay_2026-12-10_13-39-48_9s.mkv` — 555 пакетов, 9.25 с,
  `matroska,webm`. Приложение завершилось с кодом 0, 41/41 тест проходил на тот момент.

### Шаг C. Этап 6 (Audio) — реализовано

- `WasapiLoopback`: системный звук через WASAPI loopback с default render endpoint или
  выбранным устройством, собственный MTA-поток, event-driven/опросный цикл, float32 mix
  format, handshake запуска и корректный `stop()` с join. Если активного render-потока нет,
  в encoder подаётся тишина, чтобы дорожка не рвалась.
- `AudioEncoder`: AAC-LC 48 кГц, stereo, 192 кбит/с по умолчанию; `libswresample` приводит
  формат устройства к FLTP. PTS считаются в сэмплах от первого закодированного видеокадра
  (`m_videoOriginNs`), поэтому звук и видео используют одну шкалу времени.
- `ReplayBuffer` получил режим `gopAligned=false` (эвикция по одному пакету) и
  `snapshotFromPts()`; аудиобуфер ограничен теми же 605 с и отдельным лимитом 64 МиБ.
- `SnapshotExporter` мультиплексирует видео и аудио с interleaving по DTS, отбрасывает
  пакеты до начала клипа и нормализует обе дорожки к нулю.
- Настройки `audio.*` (codec, sampleRate, channels, bitrateKbps, systemAudioEnabled,
  systemVolume, outputDeviceId) читаются при старте; громкость применяется до кодирования.
  В панели Replay buffer отображается состояние аудиодорожки и имя устройства.
- Живой прогон 14:04: 54.4-секундный клип
  `Replay_2026-12-10_14-04-26_54s.mp4` содержит H.264 High 1920×1080 и AAC-LC 48 кГц
  stereo; `ffprobe` — video start 0.000, audio start 0.005, video 54.367 с, audio 54.229 с.
  `volumedetect` на реальном тоне 523 Гц: mean −24.9 dB, max −21.0 dB. Приложение
  завершилось с кодом 0; в логе `Audio snapshot: ... 2542 packet(s)`, экспорт
  3262 video + 2542 audio пакетов. 45/45 тестов, включая AAC и режим аудиобуфера.
- Ограничения MVP: микрофон в `AudioSettings` есть, но в захват ещё не подключён; выбор
  устройства в UI пока не редактируется (берётся default endpoint); при отсутствии звука
  в системе пишется цифровая тишина; идеальная компенсация AAC priming delay не делается
  (первый пакет с отрицательным PTS отбрасывается, потеря ≈21 мс в начале клипа).

### Шаг D. Технический долг захвата и кодирования

- GPU-конвертация BGRA → NV12 вместо libswscale на CPU.
- GPU-композиция курсора вместо CPU-версии из пробника.
- Состояние «paused» на время блокировки/смены secure desktop.
- Выбор монитора на лету и обновление `CaptureManager` при изменении настроек.
- Красивые имена мониторов через `DisplayConfig`/EDID.
- CBR/VBR/CQP из настроек и фактическая проверка битрейта.

---

## 7. Открытые решения

1. **Лицензия проекта не выбрана.** До фиксации не распространять бинарники. См.
   `THIRD_PARTY_NOTICES.md`.
2. **Git не инициализирован.** Рекомендуется `git init` и первый коммит текущего состояния, пока
   изменения не накопились.
3. **HDR/WGC.** ТЗ допускает WGC как альтернативный backend; сейчас реализован только DXGI.
   Решение о поддержке HDR и WGC отложено до Этапа 3/12.
4. **Qt 6.8.3 зафиксирован вручную (aqt).** Обновление Qt — отдельная задача с прогоном тестов и
   проверкой `windeployqt`.
5. **CI не проверен.** Workflow собирает debug/release и гоняет unit-тесты; GPU-тесты остаются
   ручными, так как требуют интерактивного сеанса.

---

## 8. Быстрая проверка «с нуля»

```powershell
cd E:\DesktopReplay
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Preset debug
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test.ps1 -Preset debug
.\out\build\debug\dr_capture_probe.exe --list
.\out\build\debug\dr_capture_probe.exe --frames 5 --out out\verify.png
.\out\build\debug\dr_export_probe.exe --seconds 5 --out out\verify.mp4
E:\ffmpeg\bin\ffprobe.exe -v error -show_entries stream=codec_name,width,height,r_frame_rate -of default=nw=1 out\verify.mp4
```

Ожидается: сборка без ошибок, `100% tests passed out of 45`, список из двух мониторов, строка
`Saved ...verify.png`, PNG с реальным рабочим столом и курсором, а затем
`Video encoder opened: h264_nvenc ...`, `Saved ...verify.mp4` и строки `codec_name=h264`,
`width=1920`, `height=1080`, `r_frame_rate=30/1` от ffprobe. При запуске
`DesktopReplay.exe` страница Overview должна показать `Running`, монитор и растущее число кадров.
Если PNG чёрный — проверьте, что монитор включён и не является выключенной внутренней панелью; если
`DuplicateOutput failed` с `0x887a0022` (`DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`) — закройте другой
захватчик/пробник; приложение и пробник не могут дублировать один output одновременно.

---

## 9. Карта документации

- `SPECIFICATION.md` — исходное ТЗ (копия файла из Downloads).
- `ARCHITECTURE.md` — архитектура; раздел 3.1 описывает реализованный захват.
- `docs/BUILD.md` — сборка, тесты, использование `dr_capture_probe` и `dr_export_probe`.
- `THIRD_PARTY_NOTICES.md` — лицензии; FFmpeg зафиксирован как GPL-сборка.
- `docs/DESIGN_SYSTEM.md`, `docs/PERFORMANCE.md`, `docs/USER_GUIDE.md` — как раньше.
- `README.md` — статус Этапов 1–2 и ограничения.
- `SPECIFICATION_ADDENDUM.md` — этот файл, состояние на момент передачи.

## 10. Продолжение разработки: горячие клавиши (10.12.2026)

Актуальный краткий статус находится в README. Таблица в начале этого документа историческая:
этапы 5 и 6 уже реализованы (см. шаги B/C), синхронный экспорт заменён фоновой очередью.
Выбор аудиоустройства уже доступен на странице Audio/System.

Добавлена страница Settings/Hotkeys. Обе комбинации нормализуются, проверяются на совпадение
и регистрируются без перезапуска. Новые конфликты Windows отклоняются; при ошибке регистрации
или записи JSON восстанавливаются прежние назначения. Для старых сохранённых конфликтов при
запуске остаётся hook с предупреждением в UI. QML использует настроенные комбинации только
при недоступности глобального механизма. Автоповтор hook подавляется до отпускания клавиши;
отложенные события старых назначений игнорируются после смены настроек.

Проверено: Debug-сборка, 49/49 тестов, включая реальные RegisterHotKey/UnregisterHotKey и конфликт
с регистрацией в другом потоке. Новая страница и смена сочетаний в живом приложении вручную ещё
не проверены. Следующий функциональный этап — 8: фиксация времени snapshot до взаимодействия
с меню, произвольная длительность и тайм-аут.

Для сборки использованы существующие пакеты в out/build/debug/vcpkg_installed:
`cmake --preset debug -DVCPKG_MANIFEST_INSTALL=OFF`, затем `scripts/build.ps1 -SkipConfigure`.
Обычная установка vcpkg была недоступна из-за ограничений доступа к кэшу вне workspace.
Флаг OFF сохранён только в локальном CMakeCache; для установки/обновления зависимостей нужно
вернуть `-DVCPKG_MANIFEST_INSTALL=ON` в окружении с доступным кэшем.
## 11. Этап 8: фиксация конца ролика при открытии меню (10.12.2026)

- Все точки входа (кнопка, глобальная клавиша, резервный Shortcut) вызывают
  `Application::requestSelectiveSave()`. До сигнала открытия создаётся один snapshot видео/аудио.
- Snapshot хранит shared references на неизменяемые пакеты и копии codec metadata. Он переживает
  продолжение записи, вытеснение GOP и перезапуск энкодера, не копируя payload.
- `ReplaySelection` выбирает GOP-aligned хвост уже зафиксированного диапазона. Аудио использует
  исходную временную привязку и отсекается по обеим границам выбранного видео. Полный AAC-пакет,
  пересекающий конец, исключается (до ~21 мс при 48 кГц).
- Повторное открытие при активном snapshot игнорируется без продления тайм-аута. Длительность
  в UI фиксирована. Имя файла использует момент открытия меню; временная шкала пакетов монотонная.
- Cancel/закрытие/тайм-аут/завершение приложения освобождают ссылки. После успешного enqueue
  нужные пакеты принадлежат очереди экспорта. При переполнении очереди меню сохраняет snapshot
  для повторной попытки в пределах исходного тайм-аута.
- Тайм-аут — `selectiveSave.menuTimeoutSeconds`, по умолчанию 30 с. Фиксация для этого сценария
  обязательна; исторический `freezeTimestampOnHotkey` не переключает поведение.
- Подтверждено: Debug, 55/55 тестов. Шесть новых тестов проверяют неизменный конец после
  вытеснения/смены сессии, keyframe, короткий буфер, неверную длительность, границы AAC,
  освобождение ссылок и реальный MP4 после продолжения кодирования. Логи: out/stage8-build.log,
  out/stage8-tests.log. Живой QML-интерфейс в этой итерации вручную не проверялся.
- Ограничение: фиксируются уже готовые пакеты, без ожидания lookahead энкодера. В тесте libx264
  на момент подачи 60 кадров были готовы 45; дальнейшие пакеты не включаются в snapshot.
  Поэтому конец может отставать от момента нажатия на задержку кодирования.
- Этап 8 ещё не закрыт целиком: пользовательская длительность, настройка пресетов и расширенное
  Quick Replay Menu остаются дальнейшей работой.

## 12. Этап 8: пользовательская длительность, пресеты и UI (10.12.2026)

Добавлены Custom (1–1800 целых секунд), Entire available clip, кнопки пресетов из настроек
и встроенный редактор. Общий PresetEditor используется в меню и на Save replays. Backend
проверяет до 12 значений, диапазон, формат; сортирует и удаляет повторы. Сохранение JSON
атомарное, при ошибке остаются прежние настройки.

В боковой панели пять рабочих страниц: Overview / Save replays / System audio / Hotkeys /
Application. Заглушки удалены. Главная посвящена записи; тема и диагностика перенесены
в Application, папка роликов — в Save replays. Кнопка быстрого сохранения читает instantSave.
Громкость System audio в UI ограничена 100%, согласно существующему SettingsValidator.

Проверки: Debug, 57/57 тестов (новые тесты пресетов включают round-trip JSON и отказ при
неверном вводе). Живой UI: обзор, сохранение, встроенный редактор, Application, обе темы;
Custom=5 дал успешный экспорт Replay_2026-12-10_14-39-51_5s.mp4. При растущем живом буфере
диалог сохранял исходные 9.0 с доступной истории. В UI сохранён список с перестановкой
и повтором, результат нормализован до прежних 60,180,300,600. Тема возвращена к исходной dark;
тестовое приложение закрыто штатно. Логи сборки/тестов: out/stage8-ui-build.log и
out/stage8-ui-tests.log.

Дополнения этапа 8:

- `selectiveSave.lastDurationSeconds` сохраняется в JSON после успешной постановки экспорта в очередь
  и используется как начальный выбор при следующем открытии, если значение доступно в snapshot.
- Клавиши 1–9 выбирают соответствующие пресеты, 0 — десятый. Обработчик не поглощает цифры,
  когда поле пользовательской длительности имеет фокус или открыт редактор пресетов.
- Валидатор ограничивает сохранённую длительность диапазоном 1–1800 секунд.

Проверки после этих изменений: Debug-сборка прошла; `scripts/test.ps1 -Preset debug` — 57/57.
Ввод цифровых клавиш в живом окне после изменений отдельно не проверялся. Ограничения точности
конца из раздела 11 сохраняются.

## 13. Страница настроек Replay Buffer

Добавлена страница Replay buffer с настройкой максимальной истории (5–1800 с) и жёсткого
лимита памяти (128–32768 MiB), текущими показателями фактической длительности/памяти и
приближённой оценкой RAM по текущему видеобитрейту и аудиобитрейту. При превышении лимита
показывается предупреждение. Изменения сохраняются в настройках; если буфер активен, настройки
применяются перезапуском capture и replay engine, поэтому накопленная история сбрасывается.

Проверено: Debug-сборка успешна, все 57/57 тестов прошли. Изменение параметров в живом окне
и повторный запуск записи после применения пока не проверялись.

## 14. Базовые видеонастройки

Добавлена страница Video с рабочими настройками частоты 30/60 FPS, битрейта 1–200 Mbps и
выбора encoder backend: Auto, NVENC, AMF, Quick Sync или Software. При применении настройки
сохраняются, а активный replay engine и захват перезапускаются, чтобы новая конфигурация
кодирования начала действовать; накопленная история очищается. Список encoder backend отражает
запрошенную конфигурацию, фактический encoder по-прежнему показывается из активного replay engine.

Страница Video включает выбор монитора, частоту 30/60 FPS, битрейт 1–200 Mbps, backend кодировщика,
разрешение Native/720p/1080p/1440p и CBR/VBR/CQP. Выбор монитора сохраняет его ID; параметры
разрешения и rate control передаются при применении и используются при запуске replay engine.
Список разрешений отключает варианты крупнее выбранного дисплея; Apply также проверяет ограничение,
чтобы смена монитора не позволила применить недопустимое разрешение. Изменение разрешения масштабирует
кадр до выбранного размера; Native использует размер выбранного экрана. Добавлен `logo.png` как Qt
resource и задан как иконка приложения.

Проверено: Debug-сборка успешна после добавления ограничения и серверной проверки разрешения.
Живое применение параметров и визуальная проверка иконки пока не выполнялись. В текущей реализации
RateControl CBR/VBR/CQP настраивается через параметры FFmpeg encoder context; практическое поведение
зависит от выбранного backend и требует проверки на живом запуске.
