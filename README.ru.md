<div align="center">
  <img src="docs/assets/logo.svg" width="96" height="96" alt="Intel GMA 900">
  <h1>gma900</h1>
  <p><em>WDDM 1.1 display driver for Intel GMA 900 · Windows 7 x86</em></p>

  [![License](https://img.shields.io/badge/license-MIT-blue?style=flat-square)](LICENSE)
  [![Platform](https://img.shields.io/badge/platform-Windows%207%20x86-0078d4?style=flat-square)](#поддерживаемое-железо)
  [![WDDM](https://img.shields.io/badge/WDDM-1.1-2b6cb0?style=flat-square)](#почему-wddm-11-а-не-kmdod)
  [![Stage](https://img.shields.io/badge/stage-1%20of%203-718096?style=flat-square)](#статус)
  [![Release](https://img.shields.io/github/v/release/bbwkk/intel-driver-gma900?style=flat-square)](https://github.com/bbwkk/intel-driver-gma900/releases)

  [Возможности](#возможности) · [Сборка](#быстрый-старт) · [Установка](#установка-на-целевую-машину) · [Диагностика](#диагностика) · [Архитектура](#архитектура) · [Документация](#документация)

  [English](README.md) · **Русский**
</div>

Драйвер дисплея для встроенной графики **Intel GMA 900** (Gen 3.0 «Alviso»,
ядра 915G / 915GM / 910GL / 910GML и серверного E7221) под Windows 7 x86.
Разрабатывается в Linux: платформонезависимая логика и юнит-тесты собираются
нативно с ASan/UBSan, ядерный драйвер кросс-компилируется MinGW-w64.

> Проект не привязан к конкретной машине: поддерживается всё семейство GMA 900,
> а ноутбук Acer Aspire 1640 используется только как эталонная машина для
> проверки на реальном железе.

> [!WARNING]
> **1.3.0-preview** открывает ABI-предохранитель: `DriverEntry` вызывает
> `DxgkInitialize()` и передаёт dxgkrnl полную таблицу DDI. Структуры WDDM 1.1
> сверены с официальными заголовками WDK 10.0.26100, но сами DDIs остаются
> заглушками Stage 1 — первый запуск может зависнуть или уронить систему в
> BSOD. Перед установкой убедитесь, что доступны Безопасный режим и «Последняя
> удачная конфигурация». Стабильный пакет 1.2.x оставляет предохранитель
> закрытым и уронить систему не может.
> Подробности — [docs/WDDM_ABI.md](docs/WDDM_ABI.md).

## Поддерживаемое железо

| PCI ID (function 0) | Чипсеты | Заметки |
| --- | --- | --- |
| `PCI\VEN_8086&DEV_2592` | mobile 915GM / 915GMS / 910GML | LVDS + VGA, вторая функция `DEV_2792` не привязывается |
| `PCI\VEN_8086&DEV_2582` | desktop 915G / 915GV / 910GL | выходы VGA / DVI через SDVO |
| `PCI\VEN_8086&DEV_258A` | server E7221 | тот же дисплейный блок |

Список device ID взят из `INTEL_I915G_IDS` / `INTEL_I915GM_IDS` ядра Linux и
хранится в [core/pci.h](core/pci.h). Оттуда же его читает линтер INF, поэтому
`.inf` и код не могут разъехаться.

## Возможности

- **Один драйвер на всё семейство GMA 900** — общий ID-лист, никаких
  `SUBSYS`-специфичных записей в INF.
- **Изолированная логика** — работа с регистрами, валидация BAR и разбор
  состояния дисплея живут в `core/` (чистый C11, без ОС), ядро только
  транслирует MMIO через `core/hal.h`.
- **Тестируемость без железа** — 512 КиБ Mock-MMIO с журналом обращений,
  фикстуры BIOS 1280×800 LVDS и 1024×768 VGA, 152 проверки под ASan/UBSan.
- **Проверка адресов регистров** — 43 константы `core/regs.h` машинно
  сверяются с выдержками из `i915_reg.h` при каждой сборке.
- **Безопасная валидация ресурсов** — BAR0 = 512 КиБ MMIO, BAR1 = 8 байт I/O,
  BAR2 = 256 МиБ GMADR, BAR3 = 256 КиБ GTT; проверяются типы, размеры,
  выравнивание, пересечения и «окно выше 4 ГиБ на 32-битной ОС».
- **Диагностика на целевой машине** — `gma900-diag.exe` и `.bat`-скрипты для
  установки, удаления и сбора логов (включая BugCheck и `DbgPrint`).
- **INF-линтер** — проверяет структуру пакета, ClassGUID, HwID, сервис и
  запрет привязки legacy-функции `DEV_2792`.

## Статус

| Этап | Содержание | Состояние |
| --- | --- | --- |
| 1 | Каркас проекта, Mock-тесты, минимальный WDDM-драйвер, INF, упаковка | Готов; ABI сверен с WDK 10.0.26100; сборка 1.3.0-preview открывает предохранитель |
| 2 | GMBUS/EDID, DPLL, нативный modesetting, VidPN | Не начат |
| 3 | S3/S4, аппаратный курсор, оптимизация вывода | Не начат |

Подробный чек-лист, принятые решения и следующий шаг — в [STATE.md](STATE.md).

## Быстрый старт

Нужны Linux x86_64, `bash`, `python3`, компилятор с ASan/UBSan и MinGW-w64:

```sh
# Debian / Ubuntu
sudo apt-get install build-essential gcc-mingw-w64-i686 gcc-mingw-w64-x86-64 \
                     osslsigncode python3

# если компиляторов нет и нет root (например, в песочнице CI)
./scripts/bootstrap_toolchain.sh

# обязательный контур проверки
./scripts/build_and_test.sh
```

Скрипт собирает тесты, кросс-компилирует драйвер под x86 и x64, проверяет
ABI-вариант на линковку, сверяет регистры, линтит INF и упаковывает `dist/`:

```text
dist/
├── gma900.sys              WDDM 1.1 miniport, Windows 7 x86
├── gma900.inf              установка
├── gma900-diag.exe         диагностика на целевой машине
├── install.bat             установка (от администратора)
├── uninstall.bat           удаление
├── collect-logs.bat        сбор логов и BugCheck
├── gma900-wddm-1.1.4.tar.gz
└── README-INSTALL.txt
```

> [!NOTE]
> Версии — по [SemVer](https://semver.org/), `MAJOR.MINOR.PATCH` (файл
> `VERSION`). Windows требует четырёхкомпонентную версию драйвера, поэтому в
> INF записывается та же версия с завершающим `.0` (`1.1.0` → `1.1.0.0`);
> линтер INF проверяет совпадение.

### Контур проверки

| Шаг | Что проверяется |
| --- | --- |
| Юнит-тесты | `core/` + Mock-MMIO под ASan/UBSan, 152 проверки |
| Кросс-сборка x86 | драйвер, PE native subsystem, `-Wall -Wextra -Werror` |
| Кросс-сборка x64 | портируемость типов, `uintptr_t`/`SIZE_T` |
| ABI-вариант | сборка с `GMA900_WDDM_ABI_CONFIRMED=1` линкуется с `dxgkrnl` |
| Регистры | 43 константы `core/regs.h` против `docs/reference/i915_regs_gen3.h` |
| INF | `inf/inf_lint.py --strict` |
| Упаковка | `dist/` + `sha256sums.txt` + архив |

## Установка на целевую машину

Пошаговая инструкция с точными названиями пунктов русской Windows —
[docs/INSTALL-ru.md](docs/INSTALL-ru.md).

1. Скопировать содержимое `dist/` (или архив релиза) на машину с GMA 900
   в папку с правом записи (эталон — Acer Aspire 1640); с read-only флешки
   пакет не установится.
2. ПКМ по `install.bat` → **«Запуск от имени администратора»**: включает
   `TESTSIGNING`, доверяет тестовому сертификату (если он в комплекте),
   добавляет пакет в хранилище (`pnputil -a gma900.inf`) и запускает
   `gma900-bind.exe` — он принудительно привязывает пакет к адаптеру
   (`UpdateDriverForPlugAndPlayDevices` с `INSTALLFLAG_FORCE`, тот же API, что
   у `devcon update`). Подтвердите предупреждение «Установить этот драйвер,
   несмотря на…».
3. Перезагрузить машину.
4. Установить драйвер из Диспетчера устройств: **Видеоадаптеры → Intel... →
   Обновить драйвер → Выполнить поиск на этом компьютере → Выбрать из списка →
   Установить с диска → `gma900.inf` → «Intel GMA 900 ...» → «Установить этот
   драйвер, несмотря на...»**.
5. Перезагрузить и запустить `collect-logs.bat` (от администратора).

Вручную то же самое:

```cmd
bcdedit /set testsigning on
certutil -addstore Root gma900-test.crt
certutil -addstore TrustedPublisher gma900-test.crt
pnputil -a gma900.inf
```

> [!IMPORTANT]
> Обновлять нужно адаптер в разделе **«Видеоадаптеры»** («Стандартный VGA
> графический адаптер»). Отдельное устройство **«Видеоконтроллер»** с жёлтым
> значком — это PCI-функция 1 (`DEV_2792`), legacy-выход XPDM, который драйвер
> намеренно не привязывает. Его можно отключить или скрыть, на дисплей он не
> влияет. Если выбрать его в мастере обновления — будет «Не удалось найти
> драйверы».

> [!WARNING]
> `pnputil -i -a gma900.inf` не установит этот пакет. Драйвер **неподписанный**,
> а Windows ставит неподписанный пакет по рангу ниже подписанного штатного
> драйвера «Стандартный VGA», поэтому автоматическая установка выбирает
> драйвер Microsoft. Добавление в хранилище (`pnputil -a`) при этом проходит —
> привязывать драйвер нужно явно через Диспетчер устройств («Установить с
> диска»), это шаг 4 выше.
>
> В INF намеренно нет строки `CatalogFile`, пока пакет не подписан: ссылка на
> отсутствующий `.cat` ломает проверку подписи. Подпись тестовым сертификатом
> (`scripts/gen_cert.sh`, `scripts/sign.sh`) снимает и предупреждение, и
> штраф к рангу.

Удаление — `uninstall.bat` (от администратора): удаляет пакет `oem*.inf`,
содержащий `gma900.sys`, и сервис `gma900`. Откат также описан в
`dist/README-INSTALL.txt`.

## Диагностика

- `gma900-diag.exe` — адаптер и HwID, привязанный драйвер и его версия, код
  проблемы устройства, наличие и время сборки `gma900.sys`, конфигурация
  сервиса, текущий режим (должен быть 1280×800 на эталонной машине).
- `gma900-report.exe` — **одним кликом**: запускает `gma900-diag.exe`, собирает
  те же данные, что `collect-logs.bat`, и упаковывает всё в
  `gma900-report-YYYYMMDD-HHMMSS.zip` рядом с собой — присылать нужно этот один
  файл.
- `collect-logs.bat` — складывает в папку с меткой времени `systeminfo`,
  `bcdedit`, события BugCheck (Event ID 1001), `pnputil`, `driverquery`,
  конфигурацию сервиса и вывод diag-утилиты. Если положить рядом `dbgview.exe`
  (Sysinternals), снимает и лог `DbgPrint` драйвера (строки `gma900: ...`).
- Готовые логи складываются в [logs/](logs/README.txt) — по ним сначала
  пишется регрессионный тест, потом исправление.

> [!NOTE]
> Регистры GPU из user mode недоступны: MMIO привилегирован. Поэтому
> регистровый снимок печатает сам драйвер через `DbgPrint`, а `gma900-diag.exe`
> показывает состояние установки и текущий режим экрана.

## Архитектура

```text
                    ┌──────────────────────────────┐
   Windows 7        │  sys/  (WDDM 1.1 miniport)   │
   dxgkrnl ───────► │  driver.c · hw.c · vidpn.c   │
                    │         │  gma900_hal        │
                    └─────────┼────────────────────┘
                              │ MMIO / delay / log
                    ┌─────────▼────────────────────┐
                    │  core/  (C11, без ОС)        │
                    │  regs · bar · display · pci  │
                    └─────────▲────────────────────┘
                              │ тот же HAL
                    ┌─────────┴────────────────────┐
                    │  tests/  Mock-MMIO 512 КиБ   │
                    │  журнал, фикстуры, ASan      │
                    └──────────────────────────────┘
```

- **HAL** — единственная точка доступа к железу: `read32`/`write32`/`delay_us`/
  `log`. В ядре это `READ_REGISTER_ULONG` / `WRITE_REGISTER_ULONG` /
  `KeStallExecutionProcessor`, в тестах — программный симулятор.
- **Регистры** — байтовые смещения строго из `i915_reg.h`; у каждого блока в
  комментарии указан исходный `#define`. Никаких «примерно таких» адресов.
- **BAR** — раскладка `BAR0/BAR1/BAR2/BAR3` проверяется до первого обращения к
  железу; при несоответствии драйвер отказывается стартовать, а не гадает.
- **VidPN (Stage 1)** — режим BIOS передаётся как есть: драйвер только читает
  состояние и сообщает два выхода (LVDS и VGA), ничего не перепрограммируя.

### Почему WDDM 1.1, а не KMDOD

KMDOD (`DxgkInitializeDisplayOnlyDriver`) появился только в Windows 8 и на
Windows 7 не загрузится. Для Win7 нужен интерфейс WDDM 1.0/1.1
(`DXGKDDI_INTERFACE_VERSION_WIN7`, `0x2005`), что и реализовано.

## Структура репозитория

```text
core/                платформонезависимая логика (C11, без ОС)
  hal.h              интерфейс MMIO / задержек / лога
  regs.h             карта регистров i915GM (Gen 3) с источниками
  pci.h/.c           ID семейства GMA 900
  bar.h/.c           разбор и валидация PCI BAR
  display.h/.c       снимок состояния дисплея, оставленного BIOS
  format.h/.c        компактный snprintf для ядра и тестов
sys/                 ядерный драйвер Windows (MinGW-w64)
  driver.c           DriverEntry и жизненный цикл устройства
  hw.c               ресурсы → BAR, маппинг, HAL поверх портов ввода-вывода
  vidpn.c            VidPN-заглушки Stage 1
  wddm_compat.h      реконструкция WDDM 1.1 (ABI не подтверждён)
  support.c          memset/memcpy/memmove для -nostdlib сборки
  imports/*.def      import-библиотеки ntoskrnl/dxgkrnl
inf/                 INF + линтер
tests/               нативные тесты и Mock-MMIO
tools/               gma900_diag.c — диагностика для Windows
docs/                WDDM_ABI.md, reference/ (выдержки из i915)
logs/                сюда пользователь кладёт логи BSOD/DbgView
scripts/             сборка, подпись, сертификат, bootstrap тулчейна, windows/*.bat
```

## Тесты

```text
$ ./scripts/build_and_test.sh
==> unit tests (ASan + UBSan)
    152 assertions, 0 failures
==> cross compile kernel driver (x86, Win7)
==> cross compile kernel driver (x64, portability check)
==> cross compile ABI-confirmed variant (x86, compile/link check only)
==> register map cross-check
    43 constants verified, 0 mismatch(es), 0 skipped
==> INF lint
gma900.inf: OK (0 warning(s))
BUILD AND TEST OK
```

## Документация

- [STATE.md](STATE.md) — статус, принятые решения, ограничения, следующий шаг.
- [docs/WDDM_ABI.md](docs/WDDM_ABI.md) — что сверить с WDK, прежде чем включать
  реальную загрузку драйвера.
- [docs/reference/NOTES.md](docs/reference/NOTES.md) — происхождение и sha256
  справочных выдержек из i915.

## Ограничения

- Структуры WDDM 1.1 сверены с официальными заголовками WDK 10.0.26100
  (NuGet-пакет Microsoft) и проверяются `_Static_assert` при сборке;
  предохранитель остаётся включённым до первого испытания с ним.
- Зарегистрирован неполный набор DDI: нет `CreateDevice`, `Present`, `Render`,
  `BuildPagingBuffer`, `SetPowerState` — это Stage 2–3.
- EDID не читается (GMBUS — Stage 2), VidPN не перечисляет режимы.
- На эталонном ноутбуке (2026-12-14) подтверждено: пакет ставится, образ
  `gma900.sys` загружается, `DriverEntry` возвращает `STATUS_NOT_IMPLEMENTED`
  (ошибка SCM 1, код устройства 37) — предохранитель Stage 1 работает.
  Для снятия предохранителя нужна сборка с настоящими заголовками WDK.

Проект распространяется по лицензии MIT — текст в [LICENSE](LICENSE).
