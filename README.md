# gma900 — WDDM-драйвер для Intel GMA 900

Проект WDDM 1.1-драйвера для встроенной графики **Intel GMA 900** (Gen 3.0,
кодовое имя Alviso) под **Windows 7 x86**.

Поддерживается всё семейство GMA 900, а не конкретная машина:

| PCI ID (function 0) | Чипсеты |
| --- | --- |
| `PCI\VEN_8086&DEV_2592` | mobile 915GM / 915GMS / 910GML |
| `PCI\VEN_8086&DEV_2582` | desktop 915G / 915GV / 910GL |
| `PCI\VEN_8086&DEV_258A` | server E7221 |

Список ID взят из `INTEL_I915G_IDS` / `INTEL_I915GM_IDS` ядра Linux и хранится в
[core/pci.h](core/pci.h) — оттуда же его читает линтер INF, чтобы `.inf` не
разъезжался с кодом. `DEV_2792` (вторая функция mobile-чипов, наследие XPDM)
намеренно не привязывается: под WDDM оба выхода идут через function 0.

Эталонная машина для проверки на железе — ноутбук Acer Aspire 1640
(915GM, `SUBSYS_008F1025&REV_03`, 1280×800 LVDS); драйвер от неё не зависит.

Разработка ведётся в Linux (Ubuntu/Debian x86_64): платформонезависимая логика и
юнит-тесты собираются нативно с ASan/UBSan, ядерный драйвер кросс-компилируется
MinGW-w64. Техническое задание — `wddm_intel_gma_900_acer_aspire_1640.md`, текущий
статус и передача работы — [STATE.md](STATE.md).

## Что уже есть

| Слой | Содержимое | Состояние |
| --- | --- | --- |
| `core/` | HAL, карта регистров i915GM, валидация PCI BAR, снимок состояния дисплея BIOS, компактный `snprintf` | готово для Stage 1, покрыто тестами |
| `tests/` | Mock-симулятор 512 КиБ MMIO с журналом обращений, каркас тестов, фикстуры BIOS (1280×800 LVDS, 1024×768 VGA) | 152 проверки, ASan+UBSan — зелёные |
| `sys/` | `DriverEntry`, `AddDevice/StartDevice/StopDevice/RemoveDevice/Unload`, маппинг BAR0/BAR2, диагностика через `DbgPrint`, VidPN-заглушки | кросс-компилируется под x86 и x64, **ABI WDDM не подтверждён** (см. ниже) |
| `inf/` | `gma900.inf` (общие ID семейства) + линтер `inf/inf_lint.py` | линтер проходит |
| `scripts/` | `build_and_test.sh` (тесты + кросс-сборка + INF + упаковка), `gen_cert.sh`, `sign.sh`, `bootstrap_toolchain.sh`, `windows/*.bat` | работает |
| `tools/` | `gma900_diag.c` → `gma900-diag.exe`: адаптеры, привязанный драйвер, режим, сервис | собирается, требует проверки на Windows |
| `docs/reference/` | Выдержки из Linux i915 (регистры, i9xx-тактовые генераторы, GMBUS) | справочные материалы (MIT, см. NOTES), в драйвер не линкуются |

## Быстрый старт

```sh
./scripts/bootstrap_toolchain.sh   # только если в системе нет gcc и MinGW-w64
./scripts/build_and_test.sh        # обязательный контур проверки, exit code 0
```

Результат: `dist/gma900.sys`, `dist/gma900.inf`, `dist/gma900.cat` (при подписи),
`dist/gma900-diag.exe`, `dist/install.bat`, `dist/uninstall.bat`,
`dist/collect-logs.bat`, `dist/README-INSTALL.txt`, архив `dist/gma900-wddm-<версия>.tar.gz`.

### Требования к окружению

* Linux x86_64, `bash`, `python3`, `make` не требуется;
* для нативных тестов: `gcc` или `clang` с поддержкой ASan/UBSan;
* для драйвера: `i686-w64-mingw32-gcc`, `x86_64-w64-mingw32-gcc`,
  `*-w64-mingw32-dlltool` и заголовки DDK (`/usr/share/mingw-w64/include/ddk`);
* опционально: `osslsigncode` (подпись), `openssl` (сертификат).

В Debian/Ubuntu:

```sh
sudo apt-get install build-essential gcc-mingw-w64-i686 gcc-mingw-w64-x86-64 \
                     osslsigncode python3
```

## Важно: «предохранитель» WDDM ABI

Заголовок `d3dkmddi.h` — часть WDK, он не распространяется с проектом и отсутствует в
MinGW-w64. Реконструкция структур WDDM 1.1 лежит в `sys/wddm_compat.h`; её корректность
**не подтверждена** сверкой с WDK. Ошибка в раскладке означала бы BSOD, поэтому по
умолчанию:

* `gma900.sys` собирается и линкуется, но `DriverEntry` **не вызывает** `DxgkInitialize`,
  печатает в `DbgPrint` причину и возвращает `STATUS_NOT_IMPLEMENTED`;
* драйвер физически не может уронить систему;
* чтобы включить реальную загрузку, нужно собрать вариант с
  `-DGMA900_USE_WDK=1 -DGMA900_WDDM_ABI_CONFIRMED=1` после прохождения чек-листа
  [docs/WDDM_ABI.md](docs/WDDM_ABI.md).

## Установка на ноутбук (кратко)

1. Скопировать содержимое `dist/` на машину с GMA 900 (эталон — Acer Aspire 1640).
2. ПКМ по `install.bat` → «Запуск от имени администратора»: включает `TESTSIGNING`,
   доверяет тестовому сертификату (если он в комплекте) и выполняет
   `pnputil -i -a gma900.inf`. Для неподписанной сборки дополнительно нужна
   загрузка с отключённой проверкой подписи (F8).
3. Перезагрузка, затем `gma900-diag.exe` — проверка адаптера, версии драйвера,
   кода проблемы и текущего режима (должен быть 1280×800).
4. `collect-logs.bat` собирает BugCheck-события (Event ID 1001), состояние
   драйвера и, если положить рядом `dbgview.exe`, лог `DbgPrint` драйвера.
5. Удаление — `uninstall.bat` (от администратора). Подробности — в
   `dist/README-INSTALL.txt`.

## Структура репозитория

```text
core/                 платформонезависимая логика (C11, без ОС)
  hal.h               интерфейс MMIO/задержек/лога
  regs.h              карта регистров i915GM (Gen 3) с указанием источника
  bar.h/.c            разбор и валидация PCI BAR0/BAR1/BAR2/BAR3
  display.h/.c        снимок состояния дисплея, оставленного BIOS
  format.h/.c         компактный snprintf для ядра и тестов
  hal.c               update_bits + логирование
sys/                  ядерный драйвер Windows (MinGW-w64)
  driver.c            DriverEntry и жизненный цикл устройства
  hw.c                ресурсы -> BAR, маппинг, HAL поверх READ_REGISTER_ULONG
  vidpn.c             VidPN-заглушки Stage 1
  support.c           memset/memcpy/memmove для -nostdlib сборки
  wddm_compat.h       реконструкция WDDM 1.1 (ABI не подтверждён)
  imports/*.def       def-файлы для import-библиотек ntoskrnl/dxgkrnl
inf/                  INF + линтер
tests/                нативные тесты и Mock MMIO
docs/                 WDDM_ABI.md, reference/ (выдержки из i915)
logs/                 сюда пользователь кладёт логи BSOD/DbgView
scripts/              сборка, подпись, сертификат, bootstrap тулчейна
  windows/            install.bat, uninstall.bat, collect-logs.bat
tools/                gma900_diag.c — диагностическая утилита для Windows
```

## Лицензия и происхождение данных

Проект распространяется по лицензии **MIT** — текст в [LICENSE](LICENSE).

* `core/`, `sys/`, `tests/`, `scripts/`, `tools/`, `inf/` — оригинальный код, без
  сторонних зависимостей.
* `docs/reference/` содержит фрагменты исходников ядра Linux v6.1
  (`drivers/gpu/drm/i915`) исключительно как справочный материал для сверки
  адресов регистров и формул. Эти файлы имеют собственные MIT-заголовки
  (подробности и sha256 — в [docs/reference/NOTES.md](docs/reference/NOTES.md)),
  в драйвер не компилируются и не линкуются.
* Заголовки DDK, используемые при кросс-компиляции, берутся из MinGW-w64
  (ReactOS DDK, public domain).

## Полезные ссылки

* ТЗ: `wddm_intel_gma_900_acer_aspire_1640.md`
* Статус и следующий шаг: [STATE.md](STATE.md)
* Чек-лист ABI: [docs/WDDM_ABI.md](docs/WDDM_ABI.md)
* Справочные материалы: [docs/reference/NOTES.md](docs/reference/NOTES.md)
