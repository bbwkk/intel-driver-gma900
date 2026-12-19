<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/bbwk-logo-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="assets/bbwk-logo-light.svg">
  <img src="assets/bbwk-logo-dark.svg" alt="bbwk" width="300">
</picture>

# gma900

**Открытый WDDM 1.1 драйвер дисплея для Intel GMA 900 — Windows 7 x86**

[English version](README.md)

[![Windows 7 x86](https://img.shields.io/badge/Windows%207-x86-0078d4?style=flat-square)](#supported-hardware)
[![WDDM 1.1](https://img.shields.io/badge/WDDM-1.1-2b6cb0?style=flat-square)](#architecture)
[![License](https://img.shields.io/badge/license-Apache%202.0-blue?style=flat-square)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.2.0-informational?style=flat-square)](https://github.com/bbwkk/intel-driver-gma900/releases)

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

## Что работает в v0.2.0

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

### Aero Glass / DWM (v0.2.0)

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

### Этап 4 (в разработке): кольцо команд PRB0 (preview.113)

- `sys/gma900_ring.c/.h`: кольцевой буфер **PRB0** (4 страницы = 16 КБ,
  выровненный tail, `MI_STORE_DATA_INDEX` / `MI_FLUSH` /
  `MI_USER_INTERRUPT` / `XY_COLOR_BLT` / `XY_SRC_COPY_BLT`), **Hardware
  Status Page** (seqno в слове 0x20 → байт 0x80), GTT-слот в конце
  апертуры (0x0FFFC000) и обработка `I915_USER_INTERRUPT` в ISR.
- Самотест кольца при `StartDevice` (до 100 мс, при таймауте кольцо
  выключается и драйвер продолжает работать в режиме v0.2.0), kill-switch
  `Gma900EnableRing` (по умолчанию 1).
- `gma900-diag.exe --test-ring [N]` — самотест через `D3DKMTEscape` с
  выводом HEAD/TAIL, seqno, HWS, IIR/IMR/IER, IPEHR, INSTDONE, ESR/EIR и
  латентности.
- Проверено на железе: 100/100 итераций, seqno +100, user IRQ +100,
  `HEAD == TAIL`, `EIR = ESR = 0`, латентность 1 мкс. Рендер/Aero пока
  остаётся на программном 2D-пути v0.2.0.
- Дальше: аппаратный 2D BLT-движок и перевод `Clear`/`ColorFill`/`Blt`/
  квадов на GPU.

### Ограничения v0.2.0

- 2D-конвейер — **программный растеризатор на CPU**; аппаратного 2D/3D
  движка (Ring Buffer `PRB0`, `XY_SRC_COPY_BLT`, PS-конвейер) пока нет,
  OpenGL нет.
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
`gma900-diag.exe --test-ring 100` — самотест кольца PRB0.

Логи включаются по требованию: создать `C:\Users\Public\gma900umd.debug`
для лога UMD (`C:\Users\Public\gma900umd.log`); DWORD
`Gma900DebugTrace = 1` в `HKLM\SYSTEM\CurrentControlSet\Services\gma900`
включает трассу KMD (`Gma900Trace` / `Gma900Milestones` / `Gma900Sticky` /
`Gma900Regs`). KILL-switch кольца: `Gma900EnableRing = 0`.

## Сборка

```sh
./scripts/build_and_test.sh      # -> BUILD AND TEST OK
./scripts/package_release.sh     # -> dist/gma900-wddm-v0.2.0-win7-x86.zip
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
