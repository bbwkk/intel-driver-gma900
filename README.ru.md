<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-dark.svg" type="image/svg+xml">
  <source media="(prefers-color-scheme: light)" srcset="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-light.svg" type="image/svg+xml">
  <img src="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-dark.svg" alt="bbwk" width="300">
</picture>

# gma900

**Открытый WDDM 1.1 драйвер дисплея для Intel GMA 900 — Windows 7 x86**

[English version](README.md)

[![Windows 7 x86](https://img.shields.io/badge/Windows%207-x86-0078d4?style=flat-square)](#supported-hardware)
[![WDDM 1.1](https://img.shields.io/badge/WDDM-1.1-2b6cb0?style=flat-square)](#architecture)
[![License](https://img.shields.io/badge/license-Apache%202.0-blue?style=flat-square)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.4.0-informational?style=flat-square)](https://github.com/bbwkk/intel-driver-gma900/releases/tag/v0.4.0)

</div>

Intel GMA 900 (Gen 3 «Alviso», 2005) так и не получила WDDM 1.1 драйвер для
Windows 7 — официальная поддержка остановилась на XPDM (модель драйвера
Windows XP). Этот проект — написанный с нуля WDDM 1.1 дисплейный минипорт
и D3D9Ex user-mode драйвер для 32-битной Windows 7; разработка ведётся на
Linux с MinGW-w64, проверка — на реальном ноутбуке Acer Aspire 1640
(915GM, 8086:2592).

![Рабочий стол Windows 7 Aero, отрисованный gma900 v0.2.0](assets/aero-v020.png)

*Живой рабочий стол Windows 7 Aero Glass (композиция DWM, 8-тапное
размытие, тени, прозрачная рамка и панель задач) через программный
2D-конвейер gma900 на Acer Aspire 1640 (Windows 7 x86).*

## Поддерживаемые PCI ID (функция 0)

`8086:2592` (мобильные 915GM/915GMS/910GML), `8086:2582` и `8086:2782`
(настольные 915G/915GV/910GL), `8086:258A` (E7221). Функция 1 (`8086:2792`)
намеренно не привязывается.

## Что работает в v0.4.0

- **Сквозной WDDM DMA-конвейер (UMD → KMD)** — D3D9Ex UMD строит
  валидируемые Gen3 командные буферы (`'G9CM'`-заголовок, строгий белый
  список опкодов), ядро предпатчит адреса в `DxgkDdiRender` и отправляет
  их через кольцо `PRB0` с асинхронными фенсами `HWS[0x84]`; аппаратные
  `ColorFill` и 1:1 `Blt` для `D3DPOOL_DEFAULT`/локальной видеопамяти без
  CPU-копирования GPU-кадров; нативный `d3d9_dma_test.exe` проверяет
  конвейер попиксельно (0/65536 на `surfA`, `surfB` и backbuffer).
- **Аппаратный `MI_BATCH_BUFFER_START` GGTT-пул** — 256 КБ `MmNonCached`
  в GGTT (`0x0FF3C000`): 8 слотов × 32 КБ, подпулы WDDM (0..5) и
  escape (6..7) со спинлоком и ограниченными ожиданиями; 200 батчей /
  3200 BLT-команд на **~1.35–1.39 ГБ/с**, 0 TDR под параллельным стрессом.
- **Аппаратный paging fill** — `DXGK_OPERATION_FILL` исполняется полосами
  `XY_COLOR_BLT` и закрывается WDDM-фенсом.
- **Аппаратный командный процессор** — 16 КБ кольцо **PRB0** (MmNonCached)
  и Hardware Status Page, прерывания `MI_USER_INTERRUPT`, защита оборота
  кольца и восстановление после TDR. Проверено на железе: 1000/1000
  итераций самотеста, `EIR = ESR = 0`.
- **Аппаратный 2D BLT-движок** — `XY_COLOR_BLT` / `XY_SRC_COPY_BLT` в
  конвейере WDDM `Present` (`ColorFill` / `Blt` 1:1) с `CLFLUSH` для
  кэшируемых GDI-источников и чанками по 24 подпрямоугольника:
  **~1.3 ГБ/с** (50 МиБ за ~39 мс) против ~185 МБ/с у CPU `memcpy` —
  примерно **7× быстрее**.
- **Асинхронные WDDM-фенсы** — `HWS[0x84]` + `MI_USER_INTERRUPT` →
  `DXGK_INTERRUPT_DMA_COMPLETED` из ISR, wrap-safe монотонный контроль
  фенсов на DIRQL.
- **Windows 7 Aero Glass** (DWM) продолжает работать вживую: композиция,
  8-тапное размытие, тени, прозрачные рамки/панель задач.
- **Родной режим LVDS 1280×800** на панели 915GM, 32 bpp, аппаратный
  курсор 64×64 ARGB, масштабируемые режимы 1024×768 / 800×600 через
  панельный фиттер (PFIT).
- **WDDM 1.1 минипорт** (`gma900.sys`): таблица DDI, GTT-пейджинг
  (`BuildPagingBuffer` MAP/UNMAP_APERTURE_SEGMENT), `Present` со всеми
  dirty-субретками (пакет переменной длины, SPSC-очередь между Present и
  SubmitCommand), `GetScanLine`, обработчик VSync, аппаратный курсор.
- **D3D9Ex UMD** (`gma900umd.dll`): `OpenAdapter`, `D3DCAPS9` (PS 2.0 /
  VS 2.0, MaxTex 2048), `FORMATOP`, все 121 слот `D3DDDI_DEVICEFUNCS`,
  создание/открытие/уничтожение ресурсов, `Lock`/`Unlock`, `Present`,
  `Clear`, `ColorFill`, `Blt`, `TexBlt`, полный **программный 2D-растеризатор**
  (`umd/sw_rast.c`: vs_2_0 / ps_2_0 интерпретатор, bbox/quads, alpha-blend,
  A8R8G8B8/X8R8G8B8/A8/L8/A8L8, 8-тапное размытие Aero Glass).

### Aero Glass / DWM (v0.3.0)

- **Живой рабочий стол Windows 7 Aero Glass** через DWM/milcore:
  `DwmIsCompositionEnabled = 1`, 8-тапное размытие Aero Glass (fast-path
  шейдеры DWM 496B/604B с горизонтальной билинейной интерполяцией), тени
  окон, прозрачные панель задач и рамки окон, подсветка при наведении.
- D3D10Level9 (`d3d10level9.dll`) достигает **FEATURE_LEVEL_9_1**
  (`D3D10CreateDevice1(HARDWARE, FL 9_1) = 0`), `d3d9_test` и
  `d3d10l9_test` проходят при включённой композиции.
- Оптимизации: RAM shadow-буферы, dirty-rect `Present` (0 мс, если ничего
  не изменилось), быстрые `Blt`/`TexBlt` (построчные `memmove`/`memcpy`,
  16.16 fixed-point), fast-path `sw_rast` для типовых шейдеров DWM
  (60B/68B/76B/88B/96B/112B/496B/604B/304B). Полный кадр Aero ~48–70 мс;
  при перетаскивании окна `blt` ≈ 0 мс, draw ≈ 31 мс на ~6 draw
  (~30 FPS).
- Включение Aero: `tools/enable_aero.cmd` (Composition=1,
  CompositionPolicy=2, UseMachineCheck=0, тема Aero, Animations=0,
  перезапуск `uxsms`); откат — `tools/disable_aero.cmd`.
- Проект лицензирован под **Apache License 2.0** (см. `LICENSE` и `NOTICE`).

### Этап 4 — аппаратный `PRB0` + 2D BLT-движок + асинхронные WDDM-фенсы (v0.3.0)

- `sys/gma900_ring.c/.h`: кольцо **PRB0** (4 страницы = 16 КБ `MmNonCached`
  в GTT по адресу `0x0FFFC000`, WDDM-апертура уменьшена на 528 КБ под
  кольцо + 2 scratch-поверхности BLT), **Hardware Status Page**
  (`MmNonCached`, `HWS_PGA`; seqno в байте `0x80`, WDDM-фенс в `0x84`),
  QWORD-выравнивание tail, posting read-back + `mfence`, охранный зазор
  128 Б и добивание `MI_NOOP` до границы оборота (многодвойные пакеты
  никогда не разрываются на границе кольца).
- Самотест кольца при `StartDevice`, восстановление после TDR в
  `DxgkDdiResetFromTimeout` / `DxgkDdiRestartFromTimeout`; обработка
  `I915_USER_INTERRUPT` в ISR/DPC.
- Аппаратный 2D BLT: `XY_COLOR_BLT` (PATCOPY) / `XY_SRC_COPY_BLT` (GXCOPY)
  1:1, чанки по 24 подпрямоугольника, `MI_FLUSH` на чанк, `CLFLUSH` для
  кэшируемых GDI/shadow-источников, порядок BLT+Flip (ожидание перед
  `DSPxADDR`).
- Асинхронные WDDM-фенсы: `MI_STORE_DATA_INDEX(0x84, fence)` +
  `MI_USER_INTERRUPT` → ISR `DXGK_INTERRUPT_DMA_COMPLETED`; wrap-safe
  монотонные сравнения на DIRQL; синхронное завершение на DIRQL через
  `DxgkCbSynchronizeExecution`.
- Диагностика: `gma900-diag.exe --test-ring [N]`, `--test-blt` (5 проверок
  + бенчмарк), `--blt-stats` (счётчики, фенсы, HEAD/TAIL, EIR/ESR).
- Kill-switch'и реестра (ключ службы `gma900`, по умолчанию `1`):
  `Gma900EnableRing`, `Gma900EnableHwBlt`, `Gma900AsyncFence`.
- Проверено на железе (Acer Aspire 1640, Windows 7 x86): `--test-ring 1000`
  `failed=0`, `--test-blt` `PASS` (`0/65536` на t1..t4, HW BLT ~1.3 ГБ/с
  против ~185 МБ/с CPU), `--blt-stats` в Basic и Aero: 591–719 аппаратных
  копирований, 0 fallback'ов, `wddm_async_submitted == wddm_async_completed_irq`,
  `ring_reset_count = 0`, `EIR = ESR = 0`; Aero включён, `d3d9`/`d3d10l9`
  проходят.
- Дальше: аппаратный 3D-конвейер (PS 2.0), перевод `Clear`/`TexBlt` и
  масштабируемых блитов на BLT-движок (UMD → KMD), внешний VGA/EDID, S3.

### Этап 5 — WDDM DMA-конвейер UMD→KMD + `MI_BATCH_BUFFER_START` + аппаратный Paging Fill (v0.4.0)

- `core/gma900_cmd.c`: общий валидируемый протокол `'G9CM'`/`'G9DM'`
  (16-байтный заголовок, 28-байтная запись DMA-буфера с `cmd_offset`,
  `cmd_bytes`, `total_len`, `dma_va`, флагами `HAS_BLT`/`READY`), белый
  список опкодов (`MI_NOOP`/`MI_FLUSH`/`XY_COLOR_BLT`/`XY_SRC_COPY_BLT`) и
  проверка `PatchOffset` (патчить можно только поля GTT-адресов).
- Сквозная цепочка `gma900umd.dll (pfnRenderCb)` → `DxgkDdiRender`
  (валидация, предпатч GTT-адресов, `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`
  при нехватке DMA-буфера/private data/patch-списка) → `DxgkDdiPatch` →
  `DxgkDdiSubmitCommand` → `PRB0` → `HWS[0x84]` IRQ; несколько `Render` в
  одном DMA-буфере (сдвиг private data на запись, обход всего среза).
- `sys/gma900_ring.c`: 256 КБ `MmNonCached` batch-пул в GGTT
  (`0x0FF3C000`, 8×32 КБ), `GMA900_RING_RESERVE = 0xC4000`, константы из
  i915_reg.h v3.11 (`MI_BATCH_BUFFER_START=0x18800000`, `MI_BATCH_GTT=0x80`,
  `MI_BATCH_BUFFER_END=0x05000000`); подпулы WDDM 0..5 / escape 6..7,
  `batch_lock`, ограниченные ожидания (5/20 мс); kill-switch
  `Gma900UseBatchBuffer`.
- Аппаратный `ColorFill`/1:1 `Blt` в UMD для pool 2/3 (32 bpp) с
  когерентностью `gpu_dirty`/`shadow` и нулевым CPU-копированием на
  `Present` для GPU-кадров.
- Аппаратный `DXGK_OPERATION_FILL` в `DxgkDdiBuildPagingBuffer` (полосы
  1024 px, pitch 4096, до 4096 строк на `XY_COLOR_BLT`), закрытие через
  `HWS[0x84]`; счётчики `paging_hw_fills`/`paging_fill_bytes`.
- Диагностика: `gma900-diag.exe --test-batch` (3-командный батч + 200
  батчей / 3200 BLT-команд), расширенный `--blt-stats` (`umd_dma_*`,
  `batch_*`, `paging_*`, `patch_*`, `submit_priv_no_va`), нативный
  `d3d9_dma_test.exe` (ColorFill/StretchRect/64-операционный батч/10 кадров;
  проверка пикселей `surfA`, `surfB` и backbuffer — 0/65536).
- Kill-switch'и реестра (default 1): `Gma900EnableRing`, `Gma900EnableHwBlt`,
  `Gma900AsyncFence`, `Gma900EnableUmdDma`, `Gma900UseBatchBuffer`;
  `Gma900DebugTrace` (default 0).
- Проверено на железе (Acer Aspire 1640, Windows 7 x86, Aero):
  `--test-batch` PASS (B1/B2 0/65536, ~1.07–1.39 ГБ/с), `--test-blt` PASS
  (`t1..t4` 0/65536, ~1.13 ГБ/с), `d3d9_dma_test` PASS (`A/B/D(backbuffer)`
  0/65536), `umd_dma_rendered == umd_dma_submitted` (490/490),
  `submit_priv_no_va = 0`, `batch_fallbacks = 0`, `ring_reset_count = 0`,
  `EIR = ESR = 0`; 0 BugCheck 1001 / 0 Display TDR 4101 под двойным
  параллельным стрессом; 1000 host unit-test assertions (ASan/UBSan).
- Дальше: **Stage 6 (`v0.5.0`) — аппаратный 3D-конвейер Gen3** (`3DSTATE_*`,
  `3DPRIMITIVE`, PS 2.0 → Gen3 микрокод); затем Stage 7 (`v0.6.0`) — S3
  Sleep/Resume, внешний VGA/GMBUS EDID, dual-pipe.

### Ограничения v0.4.0

- 3D-шейдеры и размытие Aero Glass по-прежнему работают на **программном
  растеризаторе на CPU** в `gma900umd.dll`; аппаратный 3D-конвейер Gen3
  запланирован на `v0.5.0` (Stage 6), S3 Sleep + внешний VGA/EDID — на
  `v0.6.0` (Stage 7). `Clear`/`TexBlt` и масштабируемые блиты пока
  программные; аппаратный путь покрывает `ColorFill`/1:1 `Blt` в `Present`
  и WDDM `Paging Fill`.
- Нет S3/S4 sleep-resume, нет DPMS.
- **Внешний VGA-выход / EDID** не задействованы (VGA-ребёнок объявляется,
  но не включается); активна только внутренняя LVDS-панель.

См. [ROADMAP.md](ROADMAP.md) — план до v1.0.0, [CHANGELOG.md](CHANGELOG.md) —
история, [docs/RELEASE_v0.1.0.md](docs/RELEASE_v0.1.0.md) — заметки v0.1.0.

## Установка (в один шаг)

1. Скопировать архив на целевую машину.
2. Диспетчер устройств → «Видеоадаптеры» → GMA 900 → «Обновить драйвер» →
   «Выполнить поиск» → «Выбрать из списка» → «Установить с диска» →
   `gma900.inf`, перезагрузка. (Подписанную тестовую сборку с `gma900.cat`
   можно ставить через `pnputil -a gma900.inf` / `install.bat`; неподписанный
   пакет pnputil отклоняет — нет каталога, подписанного Authenticode.)
3. Включить Aero: `enable_aero.cmd` (откат — `disable_aero.cmd`).

Подробнее: [docs/INSTALL.txt](docs/INSTALL.txt) (EN),
[docs/INSTALL-ru.md](docs/INSTALL-ru.md) (RU).

## Диагностика

`gma900-diag.exe` — состояние устройства, драйвера, службы, режима;
`--test-ring 100` — самотест кольца PRB0; `--test-blt` — 5 проверок
аппаратного 2D BLT и бенчмарк; `--test-batch` — самотест
`MI_BATCH_BUFFER_START` (3-командный батч + 200 батчей / 3200 BLT-команд);
`--blt-stats` — счётчики HW BLT, состояние WDDM-фенсов, UMD DMA
(`umd_dma_*`, `batch_*`, `paging_*`, `patch_*`, `submit_priv_no_va`),
HEAD/TAIL, EIR/ESR; `d3d9_dma_test.exe` — сквозной Direct3D 9 тест
DMA-конвейера (ColorFill, StretchRect, 64-операционный батч, 10 кадров,
попиксельная проверка `surfA`, `surfB` и backbuffer).

Логи включаются по требованию: создать `C:\Users\Public\gma900umd.debug`
для лога UMD (`C:\Users\Public\gma900umd.log`); DWORD
`Gma900DebugTrace = 1` в `HKLM\SYSTEM\CurrentControlSet\Services\gma900`
включает трассу KMD (`Gma900Trace` / `Gma900Milestones` / `Gma900Sticky` /
`Gma900Regs`). Kill-switch'и (DWORD, по умолчанию 1, `0` отключает слой):
`Gma900EnableRing`, `Gma900EnableHwBlt`, `Gma900AsyncFence`,
`Gma900EnableUmdDma`, `Gma900UseBatchBuffer`.

## Сборка

```sh
./scripts/build_and_test.sh      # -> BUILD AND TEST OK
./scripts/package_release.sh     # -> dist/gma900-wddm-v0.4.0-win7-x86.zip
```

## Документация

- [ROADMAP.md](ROADMAP.md) — этапы до v1.0.0
- [CHANGELOG.md](CHANGELOG.md) — история релизов
- [docs/RELEASE_v0.1.0.md](docs/RELEASE_v0.1.0.md) — заметки v0.1.0
- [docs/INSTALL-ru.md](docs/INSTALL-ru.md) — установка (RU)
- [docs/INSTALL.txt](docs/INSTALL.txt) — установка (EN)
- [docs/WDDM_ABI.md](docs/WDDM_ABI.md) — заметки по ABI WDDM 1.1
- [docs/AGENT_MEMORY.md](docs/AGENT_MEMORY.md) — инженерный журнал
- [docs/reference/](docs/reference/) — выдержки i915 / даташита

## Лицензия

Apache License 2.0 (см. [LICENSE](LICENSE) и [NOTICE](NOTICE)).
