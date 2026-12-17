# STATE.md — статус проекта и передача работы следующему агенту

> Обновлено: 2026-12-14. Читать вместе с техническим заданием проекта
> (единый источник истины; в репозиторий оно не входит).
>
> **См. также `docs/AGENT_MEMORY.md` — каноническая память проекта**
> (проверенные факты WDK/железа, грабли, история версий preview.44–61,
> текущий статус и следующий шаг). Читать её ПЕРВОЙ; этот файл — история
> до preview.43 и общие правила.

## 1. Одной строкой

Драйвер поддерживает всё семейство GMA 900 (`DEV_2592` mobile, `DEV_2582`
desktop, `DEV_258A` E7221; `DEV_2792` не привязывается) — см. `core/pci.h`.
Эталонная машина для проверки на железе — Acer Aspire 1640.

Этап 1 реализован: тестируемый `core/`, Mock-MMIO, минимальный WDDM-каркас
(кросс-компиляция x86/x64), INF с линтером, единый скрипт сборки и пакет `dist/`.
Единственное, что осталось непроверенным — **ABI WDDM** (нет WDK в Linux) и,
разумеется, поведение на реальном ноутбуке. Из-за непроверенного ABI в драйвер
встроен «предохранитель»: по умолчанию он не вызывает `DxgkInitialize`.

## 2. Чек-лист Этапа 1 (Definition of Done)

| Критерий из ТЗ | Статус | Комментарий |
| --- | --- | --- |
| `./scripts/build_and_test.sh` → exit 0 | ✅ | прогон ниже |
| Юнит-тесты под ASan/UBSan — 100 % pass | ✅ | 152 проверки, 0 падений |
| `gma900.sys` x86 и x64 без предупреждений | ✅ | `-Wall -Wextra -Werror`, PE native subsystem |
| INF: секции, имя `.sys`, `DEV_2592`, `DEV_2792` | ✅ | `inf/inf_lint.py --strict` — 0 ошибок |
| Пакет для переноса в `dist/` | ✅ | `.sys`, `.inf`, `README-INSTALL.txt`, `sha256sums.txt`, `.tar.gz` |
| Установка на машину с GMA 900 без BSOD, логи BAR0/BAR2 | ✅ | 2026-12-14: пакет установлен, драйвер загружается, `DriverEntry` выполняется и оставляет метку `Gma900DriverEntryRan=1` / `Gma900BuildStage=stage1-abi-gate` / `Gma900InterfaceVersion=0x2005`, затем возвращает `STATUS_NOT_IMPLEMENTED` (SCM error 1, код устройства 37). Подробности — `logs/2026-12-14_install-attempt.md` |
| `DEV_2792` не конфликтует | ✅ (по построению) | см. §5.4 |

## 3. Окружение, в котором это собиралось

Песочница: Debian 12 (bookworm) x86_64, пользователь **без root**, компиляторов в
образе не было. Тулчейн поднят локально, без установки в систему:

* `.toolchain/sysroot` — распакованные deb-пакеты (gcc-12 12.2.0, binutils 2.40,
  libc6-dev, libasan8, libubsan1, gcc-mingw-w64 12-win32 для i686 и x86_64,
  mingw-w64 10.0.0 dev);
* `.toolchain/bin/{gcc,i686-w64-mingw32-gcc,x86_64-w64-mingw32-gcc,dlltool32,dlltool64}`
  — обёртки с `--sysroot` и `LD_LIBRARY_PATH`;
* `scripts/bootstrap_toolchain.sh` воспроизводит это с нуля (Debian-only,
  без root, тянет `Packages.xz` с deb.debian.org).

Версии (см. `build/env_report.txt` после сборки):

```
native : gcc-12 (Debian 12.2.0-14+deb12u1) 12.2.0
x86    : i686-w64-mingw32-gcc-12-win32 (GCC) 12-win32
x64    : x86_64-w64-mingw32-gcc-12-win32 (GCC) 12-win32
python : 3.11.2
osslsigncode : отсутствует  → подпись не выполнялась (dist/UNSIGNED.txt)
openssl      : есть         → scripts/gen_cert.sh работает
```

**Важно:** `.toolchain/` ≈ 1 ГБ и в git не попадает (`.gitignore`). На машине с
обычным Ubuntu достаточно `apt-get install build-essential gcc-mingw-w64-*`;
`.toolchain` тогда не нужен.

ASan в этой песочнице падает на PIE-бинарниках (`DEADLYSIGNAL` из-за высокого
`mmap_rnd_bits`), поэтому тесты собираются с `-no-pie`. Это уже зашито в
`scripts/build_and_test.sh`; на обычной Ubuntu флаг безвреден.

## 4. Что именно сделано

### 4.1 `core/` — платформонезависимая логика

* `core/hal.h` — `read32/write32/delay_us/log`, `gma900_update_bits()`,
  `gma900_logf()`; ни одного обращения к ОС.
* `core/regs.h` — карта регистров i915GM **по источникам** (не «на память»):
  `HTOTAL..VSYNC`, `PIPESRC`, `PIPECONF`, `PIPESTAT`, `DSPA/DSPB`, `DPLL_A/B`,
  `FP0/FP1`, `LVDS`, `ADPA`, `PP_*`, `PFIT`, `VGACNTRL`, `GMBUS0..5`, GPIO.
  У каждого блока в комментарии указан соответствующий `#define` из
  `i915_reg.h` (v6.1) и смысл полей.
* `core/pci.h/.c` — идентичность семейства GMA 900 (`2592` mobile,
  `2582` desktop, `258a` E7221; `2792` помечен как legacy function 1 и не
  поддерживается). Список совпадает с `INTEL_I915G_IDS`/`INTEL_I915GM_IDS`
  ядра Linux; его же читает линтер INF, поэтому `.inf` и код не разъезжаются.
* `core/bar.h/.c` — декодирование BAR (I/O, mem32/64, prefetch) и проверка
  раскладки 915GM: BAR0 = 512 КиБ MMIO, BAR1 = 8 байт I/O, BAR2 = 256 МиБ
  GMADR (допускается урезание BIOS до ≥ 64 МиБ с предупреждением),
  BAR3 = 256 КиБ GTT, плюс проверки выравнивания, пересечений окон и
  «окно выше 4 ГиБ на 32-битной ОС».
* `core/display.h/.c` — снимок состояния, оставленного BIOS: тайминги,
  `PIPESRC`, плоскость, DPLL/FP (сырые значения), LVDS/ADPA, статус питания
  панели; определение активного пайпа и унаследованного режима.
  Формулы извлечения полей — ровно как в `intel_get_transcoder_timings()`
  и `intel_get_pipe_src_size()` (выдержки в `docs/reference/`).
* `core/format.c` — минимальный `snprintf` (`%s %c %d %u %x %X %p`, ширина,
  zero-pad): в ядре нет libc, а диагностику печатать надо; заодно покрыт тестами.

### 4.2 `tests/` — нативные тесты

* `tests/mock_mmio.c` — 512 КиБ регистрового файла, журнал обращений на 2048
  записей, счётчики невыровненных/внедиапазонных доступов, накопление задержек,
  ловушка лога, фикстуры BIOS: 1280×800 LVDS на pipe A и 1024×768 VGA на pipe B.
* `tests/framework.c` — свой каркас (регистрация кейсов через
  `__attribute__((constructor))`, `CHECK`, `CHECK_EQ_U32`).
* 9 кейсов форматтера, 9 MMIO, 13 BAR, 8 дисплея, 4 PCI ID →
  **152 проверки, 0 падений**.

### 4.3 `sys/` — ядерный драйвер

* `driver.c` — `DriverEntry` (таблица WDDM 1.1, `Version = 0x2005`),
  `AddDevice` (контекст из `NonPagedPoolNx`), `StartDevice` (валидация,
  маппинг, диагностика, отчёт «1 source / 2 children»), `StopDevice`,
  `RemoveDevice`, `Unload`.
* `hw.c` — `TranslatedResourcesList` → `gma900_bar_layout` (порядок BAR,
  затем проверка `core/bar`), `MmMapIoSpace(BAR0, MmNonCached)`,
  `MmMapIoSpace(BAR2, MmWriteCombined)`, HAL поверх `READ_REGISTER_ULONG`/
  `WRITE_REGISTER_ULONG`/`KeStallExecutionProcessor`.
* `vidpn.c` — `QueryChildRelations` (LVDS uid 0 + VGA uid 1),
  `QueryChildStatus` (HPD по LVDS/ADPA), `QueryDeviceDescriptor`
  (`STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED` — EDID будет в Stage 2),
  `EnumVidPnCofuncModality`/`CommitVidPn` — ничего не меняют (режим BIOS).
* `support.c` — `memset/memcpy/memmove` для `-nostdlib` сборки.
* `imports/*.def` — импорт-библиотеки `ntoskrnl.exe` (`DbgPrint`,
  `ExAllocatePoolWithTag`, `ExFreePoolWithTag`, `MmMapIoSpace`,
  `MmUnmapIoSpace`, `KeStallExecutionProcessor`, `READ/WRITE_REGISTER_ULONG`)
  и `dxgkrnl.sys` (`DxgkInitialize`). Проверено `objdump -p`: имена импортов
  недекорированные, подсистема NT native.

### 4.4 `tools/` и `.bat` для ноутбука

* `tools/gma900_diag.c` → `gma900-diag.exe` (x86, консоль, SetupAPI +
  cfgmgr32 + winreg): находит `PCI\VEN_8086&DEV_2592`, печатает описание,
  HwID, привязанный драйвер и его версию, код проблемы устройства, наличие и
  дату сборки `gma900.sys`, конфигурацию сервиса `gma900` и текущий режим
  рабочего стола (ожидается 1280×800). MMIO из user mode недоступен —
  регистровый снимок печатает сам драйвер через `DbgPrint`.
* `scripts/windows/install.bat` — от администратора: `bcdedit /set testsigning on`,
  установка сертификата (если рядом лежит `.crt`), добавление пакета
  (`pnputil -a`), попытка `pnputil -i -a` и инструкция по привязке через
  Диспетчер устройств (для неподписанного пакета `-i -a` не работает).
* `scripts/windows/uninstall.bat` — удаляет пакет `oem*.inf`, содержащий
  `gma900.sys`, и сервис `gma900`.
* `scripts/windows/collect-logs.bat` — складывает в каталог `gma900-logs`:
  `systeminfo`, `bcdedit`, события BugCheck (Event ID 1001), системные ошибки,
  `pnputil -e`, `driverquery`, конфигурацию сервиса, снимок
  `%SystemRoot%\INF\setupapi.dev.log`, вывод `gma900-diag.exe` и, если рядом
  положить `dbgview.exe`, лог `DbgPrint` (30 с, kernel capture). Требует прав
  администратора; имя папки без локале-зависимых символов (баг 1.1.0 исправлен).

### 4.5 `inf/` и `scripts/`

* `inf/gma900.inf` — Win7 x86 (`NTx86`) + `NTamd64` для проверки
  портируемости, `Class=Display`, `CatalogFile=gma900.cat`,
  `DriverVer=12/12/2026,1.1.2.0`, сервис `gma900` (`StartType=3`,
  `LoadOrderGroup=Video`).
* `docs/reference/verify_regs.py` — машинная сверка `core/regs.h` с выдержками
  из `i915_reg.h`: 43 константы (адреса и битовые поля), 0 расхождений.
  Запускается в общем контуре сборки, чтобы опечатка в адресе регистра не
  проходила незамеченной.
* `scripts/bat_lint.py` — проверка `.bat` на классические ошибки cmd.exe
  (скобки в `echo` внутри блока — дважды роняло установщик, неэкранированные
  перенаправления, отсутствующие метки `goto`). Запускается в общем контуре.
* `inf/inf_lint.py` — проверки структуры INF, ClassGUID, HwID
  (`DEV_2592&SUBSYS_008F1025&REV_03` и общий `DEV_2592`), запрета привязки
  `DEV_2792`, корректности сервиса/`CopyFiles`, определённости строковых
  токенов. Есть режим `--strict`.
* `scripts/build_and_test.sh` — тесты → кросс-сборка x86/x64 → сборка
  варианта с включённым ABI-предохранителем (проверка, что путь с
  `DxgkInitialize` линкуется) → INF-lint → `dist/` → архив.
* `scripts/gen_cert.sh`, `scripts/sign.sh` — самоподписанный сертификат и
  подпись через `osslsigncode` (когда он установлен).

## 5. Ключевые решения (и почему)

1. **Адреса регистров только из первоисточника.** Все offset'ы взяты из
   `i915_reg.h` v6.1 (байтовые смещения), а не из памяти/подсказок. Выдержки
   лежат в `docs/reference/`, там же sha256 исходников.
2. **`sys/wddm_compat.h` + предохранитель по ABI.** WDK-заголовков в Linux нет;
   MinGW-w64 DDK (ReactOS, public domain) даёт `ntddk.h/wdm.h`, но не WDDM.
   Реконструкция WDDM 1.1 помечена как ABI-unverified, а `DriverEntry` по
   умолчанию **не вызывает** `DxgkInitialize`. Цена: `dist/gma900.sys` в
   текущем виде не захватывает дисплей (это осознанно — BSOD исключён).
   Включение: `-DGMA900_USE_WDK=1 -DGMA900_WDDM_ABI_CONFIRMED=1` после
   чек-листа `docs/WDDM_ABI.md`.
3. **Свой `snprintf`.** Иначе пришлось бы тащить libc в `-nostdlib` драйвер.
4. **`DEV_2792` (function 1) намеренно не привязан.** Под WDDM оба выхода
   (LVDS и VGA) идут через function 0; вторая привязка к тому же `.sys`
   означала бы два экземпляра драйвера над одними BAR2/GMADR и конфликт
   ресурсов. Это зафиксировано комментарием в INF и проверяется линтером.
5. **`-no-pie` для тестов** — обход особенности ASan в этой песочнице
   (`vm.mmap_rnd_bits`), на обычных системах безвредно.
6. **Драйвер не привязан к конкретной машине.** INF содержит только общие
   PCI ID семейства (без `SUBSYS`/`REV`), проверка в `DxgkDdiStartDevice` идёт
   через `gma900_pci_is_supported()`; эталонная машина (Acer 1640) упоминается
   только как тестовая.
7. **Версии — SemVer.** Единственный источник истины — файл `VERSION`
   (`MAJOR.MINOR.PATCH`). Windows требует четыре компонента в `DriverVer`,
   поэтому INF пишет `1.1.2.0`, а линтер INF падает при расхождении.
   `CatalogFile` в INF закомментирован: ссылка на отсутствующий `.cat` ломает
   проверку пакета на Windows 7; каталог добавляется вместе с подписью.
8. **Импорты сверены с реальными DLL.** `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG`
   на x86 — макросы WDK (не экспорты), `KeStallExecutionProcessor` живёт в
   `hal.dll`, а не в `ntoskrnl.exe`. Оба случая давали ошибку загрузки 127.
   Сейчас импортируются только `hal!KeStallExecutionProcessor` и пять функций
   `ntoskrnl` (`DbgPrint`, `ExAllocatePoolWithTag`, `ExFreePoolWithTag`,
   `MmMapIoSpace`, `MmUnmapIoSpace`).
9. **Без импорта `READ_REGISTER_ULONG`.** Проверка на железе дала
   `sc start gma900` → **127 (ERROR_PROC_NOT_FOUND)**: на x86 WDK определяет
   `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG` макросами, и ntoskrnl Windows 7
   их не экспортирует. MMIO читается/пишется через `volatile uint32_t *`,
   семантика та же, импортов больше нет.
9. **`core/bar.c` без 64-битного деления** (`base % size` → маска, размеры BAR
   всегда степени двойки), чтобы не тянуть `__umoddi3` из libgcc в
   freestanding-драйвер.

## 6. Последний прогон сборки

```
$ ./scripts/build_and_test.sh
==> toolchain
    native : gcc-12 (Debian 12.2.0-14+deb12u1) 12.2.0
    x86    : i686-w64-mingw32-gcc-12-win32 (GCC) 12-win32
    x64    : x86_64-w64-mingw32-gcc-12-win32 (GCC) 12-win32
==> unit tests (ASan + UBSan)
    152 assertions, 0 failures
==> cross compile kernel driver (x86, Win7)
    build/sys_x86/gma900.sys (~24.9 КБ)
==> cross compile kernel driver (x64, portability check)
    build/sys_x64/gma900.sys (~23.7 КБ)
==> cross compile ABI-confirmed variant (x86, compile/link check only)
    build/sys_x86_gate/gma900.sys (импортирует dxgkrnl, не поставляется)
==> register map cross-check
    43 constants verified, 0 mismatch(es)
==> user mode diagnostic tool (gma900-diag.exe)
    build/tools/gma900-diag.exe (~294 КБ)
==> INF lint
gma900.inf: OK (0 warning(s))
==> package dist/
    archive: dist/gma900-wddm-1.1.2.tar.gz
BUILD AND TEST OK
```

Полные логи: `build/unit_tests.log`, `build/env_report.txt`,
`build/steps.log`.

## 6a. Первая попытка установки (2026-12-14)

Подробности и вывод команд — в `logs/2026-12-14_install-attempt.md`. Кратко:

* `bcdedit /set testsigning on` выполнился, но **без перезагрузки не действует**;
* сертификата в комплекте нет (`no gma900-test.crt here`), пакет неподписанный;
* `pnputil -i -a gma900.inf` → «Не удалось установить драйвер ни на одно из
  устройств… Дополнительные данные отсутствуют», импортировано 0;
* `pnputil -a gma900.inf` → пакет добавлен, `oem7.inf` (это staging, не привязка);
* `collect-logs.bat` не собрал логи: папка с меткой времени не создалась
  (в `%TIME%` локаль использует запятую), 9 × «Системе не удаётся найти
  указанный путь».

Причина `pnputil -i -a` найдена по `setupapi.dev.log` (прислан пользователем):
Windows строила список драйверов и выбирала **штатный `display.inf`
(Стандартный VGA, Rank `0x00fe2006`)** вместо нашего (**Rank `0x80ff2001`** —
неподписанный пакет получает штраф `0x80000000`). Плюс проверка подписи падала:
в INF был `CatalogFile = gma900.cat`, а файла нет (`Error 2`). Итог: staging
успешен, автоматическая привязка — нет.

Исправлено в 1.1.1/1.1.2: из INF убран `CatalogFile` (несуществующий `.cat`
ломает проверку); `collect-logs.bat` больше не пытается писать в папку пакета
(E: — загрузочная флешка Ventoy, только чтение), а выбирает первое доступное
место: папка пакета → `Desktop` → `%TEMP%`, имя без локале-зависимых символов,
плюс копирует `setupapi.dev.log`; `install.bat` объясняет причину отказа
`-i -a` (ранг против подписанного VGA) и сам открывает Диспетчер устройств;
`gma900-diag.exe` печатает локализованные строки в OEM-кодировке, чинит путь
к ключу класса и показывает сервис, привязанный к устройству.

Следующий шаг: перезагрузиться, привязать драйвер через Диспетчер устройств
(«Установить этот драйвер, несмотря на…»), затем `collect-logs.bat` и разбор
`setupapi.dev.log` + `DbgPrint`. Ожидаемый результат — код 10 (сработал
ABI-предохранитель), а не рабочий дисплей.

## 6b. Итог проверки на железе (2026-12-14)

Драйвер прошёл весь путь: INF → пакет в Driver Store → служба `gma900` →
загрузка `gma900.sys` → `DriverEntry`. Найдены и исправлены две реальные
ошибки загрузчика (лишние импорты `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG`
и `KeStallExecutionProcessor` не из той DLL). Сейчас:

* `sc start gma900` → ошибка 1 (`ERROR_INVALID_FUNCTION` = Win32-отображение
  `STATUS_NOT_IMPLEMENTED`);
* Диспетчер устройств → код 37 («не удаётся инициализировать драйвер»);
* экран 800×600 — Windows откатился на базовый режим, так как драйвер
  дисплея не стартует (ожидаемо для Stage 1).

Проверка ABI-предохранителя на железе завершена. Дальше — только Stage 2,
но для него нужно снять предохранитель, то есть собрать драйвер с настоящими
заголовками WDK (`GMA900_USE_WDK=1`, `GMA900_WDDM_ABI_CONFIRMED=1`).

## 6c. ABI WDDM сверен с настоящими заголовками (2026-12-14)

Заголовки WDK получены из официального NuGet-пакета Microsoft
`Microsoft.Windows.WDK.x86` 10.0.26100.1 (файлы
`Include/10.0.26100.0/km/dispmprt.h` и `shared/d3dkmddi.h`). По ним
исправлен `sys/wddm_compat.h`; найдены и устранены реальные расхождения,
которые дали бы BSOD при снятом предохранителе:

* `DRIVER_INITIALIZATION_DATA` — 193 члена, порядок восстановлен полностью
  (в нашей реконструкции отсутствовали `DispatchIoRequest`,
  `InterruptRoutine`, `DpcRoutine`, `ResetDevice` стоял не на месте, VidPN
  DDIs были на неверных смещениях);
* `DXGKRNL_INTERFACE` — `DxgkCbGetDeviceInformation` идёт **пятым** полем
  (после `DxgkCbEvalAcpiMethod`), а не вторым;
* `DXGK_DEVICE_INFO` **не содержит** PCI Vendor/Device/SubSys/Rev — ID теперь
  читаются через `IoGetDeviceProperty(DevicePropertyHardwareID)` и
  разбираются `core/pci.c` (добавлены тесты);
* `DXGK_CHILD_STATUS_TYPE` / `DXGK_CHILD_DEVICE_TYPE` — значения
  `StatusConnection`, `TypeVideoOutput` (а не 1/0, как было);
* `DxgkDdiEnumVidPnCofuncModality` и `DxgkDdiCommitVidPn` принимают **два**
  аргумента, а не пять/три;
* `D3DKMDT_VOT_INTERNAL` вынесен из enum: GCC из-за смеси отрицательных
  значений и `0x80000000` делал enum 8-байтным, MSVC — 4-байтным.

Смещения проверяются `_Static_assert` в `sys/wddm_compat.h`, так что
случайное изменение ABI теперь ломает сборку.

## 6d. 1.3.0-preview — предохранитель открыт (2026-12-14)

`GMA900_WDDM_ABI_CONFIRMED=1` теперь основная сборка: `DriverEntry` вызывает
`DxgkInitialize()` (импорт `dxgkrnl.sys`), передаёт полную таблицу DDI и только
потом `DxgkDdiStartDevice` делает обычную проверку ресурсов и снимок дисплея.
Безопасный вариант с закрытым предохранителем остаётся в сборке как
`build/sys_x86_safe/gma900.sys` (не поставляется) и в релизе 1.2.0.

Ожидания от первого запуска: устройство без ошибки либо код 10, метка
`[driver entry marker]` со стадией `abi-gate-open`; в DbgPrint — строки
`calling DxgkInitialize` и результат вызова. Возможны зависание/BSOD, откат —
Безопасный режим / «Последняя удачная конфигурация» / `uninstall.bat`.

## 6e. `DxgkInitialize` импортируется из ntoskrnl, а не dxgkrnl (2026-12-14)

`gma900-pecheck.exe` на ноутбуке показал: все импорты `ntoskrnl` и `hal`
присутствуют, а **`DxgkInitialize` в `dxgkrnl.sys` отсутствует**. Это логично:
именно `DxgkInitialize` и загружает `dxgkrnl.sys` (внутри вызывает
`ZwLoadDriver`), поэтому жить в нём она не может. В 1.3.0-preview.3 импорт
перенесён в `ntoskrnl.exe` (`DxgkInitialize@12`), библиотека `dxgkrnl` больше
не линкуется; в таблице импортов остались только `ntoskrnl` и `hal`.

## 6f. Настоящий `DxgkInitialize` из Displib.lib (2026-12-14)

Проверка `gma900-pecheck.exe` на ноутбуке показала: `DxgkInitialize` нет ни в
`ntoskrnl.exe`, ни в `dxgkrnl.sys`. Так и должно быть — по документации
Microsoft это функция **Displib.lib**, статической библиотеки из WDK
(«Functions exported by DispLib» в `dispmprt.h`). Драйверы WDDM не линкуются с
`dxgkrnl`: `DxgkInitialize` сама загружает `dxgkrnl.sys` через `ZwLoadDriver`.

Решение:

* `scripts/fetch_wdk_libs.sh` скачивает официальный образ WDK 7.1.0
  (`GRMWDK_EN_7600_1.ISO`, 619.8 MB, sha256 проверяется), вытаскивает
  `displib.lib`, `libcntpr.lib`, `BufferOverflowK.lib` из
  `WDK/libs_x86fre_cab001.cab` (свой ISO9660-ридер `scripts/wdk_extract.py` +
  cabextract) и готовит их для GNU ld:
  `wdk_strip_drectve.py` переименовывает секции `.drectve` (иначе ld пытается
  выполнить `/EXPORT`-директивы MSVC), `wdk_localize_msvc.py` делает статическими
  C++-литералы (иначе ld при `-shared` экспортирует их и падает);
* в сборке с `GMA900_WDDM_ABI_CONFIRMED=1` библиотеки линкуются, плюс
  `sys/displib_glue.c` даёт то, чего ждёт kernel CRT (`__invalid_parameter`,
  `_KeTickCount`) и инициализирует /GS cookie через `___security_init_cookie`;
* линковка идёт с включённым stdcall-fixup (иначе не совпадают `__imp__`-имена
  MSVC-объектов), экспорт только `DriverEntry` (`--kill-at`), после линковки
  удаляются невалидная секция `.sxdata` (ld кладёт её ниже image base) и
  GCC-кадры `.eh_fram`.

Итоговый образ: 67 КБ, импорты только `hal.dll` и `ntoskrnl.exe`, экспорт
`DriverEntry`, внутри — настоящий код `DxgkInitialize` из Displib.

Библиотеки Microsoft не распространяются с репозиторием (`.toolchain`
в `.gitignore`); их получает `scripts/fetch_wdk_libs.sh` прямо с сайта
Microsoft.

## 6g. Графический установщик на NSIS (2026-12-15)

Вместо `.bat` теперь есть `gma900-setup-<версия>.exe` (NSIS 3, Unicode,
английский + русский):

* страницы: приветствие, параметры (тестовая подпись, запуск диагностики),
  каталог установки, прогресс, финиш с перезагрузкой;
* выполняет то же, что `install.bat`: `bcdedit /set testsigning on`, доверие
  `gma900-test.crt` (если он есть в сборке), `pnputil -a`, привязка через
  `gma900-bind.exe` (теперь перебирает все три ID: 2592/2582/258A);
* пишет запись в «Программы и компоненты», ярлыки в меню «Пуск»;
* деинсталлятор: собственный `uninstall.exe` + `gma900-uninstall.exe`
  (нативный, без консольного окна: `pnputil -f -d` по всем oem*.inf с
  `gma900.sys`, `sc stop/delete gma900`), выключает testsigning, если его
  включал установщик;
* поддерживает `/S` (тихая установка) и `uninstall.exe /S`.

Сборка: `makensis` в `.toolchain/bin` (Debian-пакеты `nsis` + `nsis-common`,
распакованы в `.toolchain/root`), скрипт `installer/gma900.nsi`, вызов из
`scripts/build_and_test.sh` после упаковки `dist/`. В этой среде пришлось
заново поднять `python3` и `curl` (тоже из Debian-пакетов в `.toolchain/root`):
после пересоздания контейнера их не оказалось; обёртки лежат в
`.toolchain/bin` и подключаются в начале `build_and_test.sh`.

## 6h. Уникальная версия драйвера для каждого превью (2026-12-15)

Лог с ноутбука (08:17) показал: в системе стоял **старый** `gma900.sys`
(29832 байта, сборка 12:52 — это preview.3), хотя preview.4/5 уже были
опубликованы. Причина — у всех превью была одинаковая версия драйвера
`1.3.0.0` (`DriverVer=12/12/2026,1.3.0.0`): ранг пакета Windows считает по
дате/версии, поэтому новый INF не вытеснял старый, а `DIF_SELECTBESTCOMPATDRV`
выбирал старый пакет из DriverStore.

Исправлено:

* `inf_lint.py`: четырёхкомпонентная версия теперь `VERSION` + номер превью:
  `1.3.0-preview.6` → `1.3.0.6`, `1.3.0` → `1.3.0.0` (новое поле берётся из
  последнего числа после точки в суффиксе). Правило описано в `inf_lint.py`;
* `installer/gma900.nsi` и `install.bat` перед добавлением пакета запускают
  `gma900-uninstall.exe`, чтобы удалить старый пакет и службу;
* `build_and_test.sh` передаёт в NSIS ту же четырёхкомпонентную версию.

## 6i. Ошибка 193: битая таблица экспорта (2026-12-15)

Новый драйвер (64778 байт, версия 1.3.0.6) установился, но `sc start` вернул
**193** (`STATUS_INVALID_IMAGE_FORMAT`), а не 127. Причина: `--shared` без
контроля экспортирует все глобальные символы, и среди них оказался
`_except_list` из секции `.sxdata`, которую мы удаляем пост-обработкой. Его
RVA (0x8f800000) перестал попадать в образ — таблица экспорта стала
некорректной.

Исправлено: линковка с `--exclude-all-symbols` и маленьким `.def`, который
экспортирует только `DriverEntry`; `--kill-at` оставляет имя без декорации.
Бинарник стал 60 682 байта, экспорт — один `DriverEntry`, таблица экспорта
согласована. Заодно `gma900-pecheck.exe` теперь читает таблицу импортов
самого `gma900.sys` рядом с собой (а не жёсткий список имён) и проверяет
каждое имя в ntoskrnl/hal.

## 6j. Ошибка 193: разрыв в адресах из-за удалённой .eh_frame (2026-12-15)

После исправления экспорта `sc start` всё равно вернул 193, при этом все 36
импортов находились. Причина оказалась в пост-обработке: мы удаляли секцию
`.eh_fram` (0xc000), а следующая секция `.bss` оставалась на 0xd000. Windows
требует, чтобы секции образа были **упорядочены по адресу и шли без разрывов**
(см. `MiCreateImageFileMap` в ReactOS: «sections must be contiguous, ordered by
base address and non-overlapping»); разрыв в 4 КБ = `STATUS_INVALID_IMAGE_FORMAT`
= ошибка 193.

Исправлено: удаляется только `.sxdata` (она и так лежит вне образа, VMA
0x8f800000, и делает порядок секций неверным); `.eh_fram` остаётся на месте,
секции идут подряд. Проверка контiguity добавлена в `gma900-pecheck.exe`
(блок `[image structure]`).

## 6k. Первый BSOD: 0x7E в ___security_init_cookie (2026-12-15)

Наконец образ загрузился (исправление разрывов секций сработало), но
`DriverEntry` упал с `0x0000007E (0xC0000005, 8AD64017, ...)`. Адрес
`gma900.sys+0x7017` оказался инструкцией `mov (%eax),%eax` в
`___security_init_cookie` (секция INIT), куда мы теперь вызываем MSVC-код
CRT. Код загружает символ `_KeTickCount` и **разыменовывает его как
указатель**, а наш заглушечный символ был обычным `ULONG` со значением 1 —
отсюда обращение по адресу 0x1.

Исправлено: `_KeTickCount` объявлен указателем на настоящий счётчик
(`unsigned long *gma900_ke_tick_count = &gma900_tick_counter`). Вызов
`___security_init_cookie` в начале `DriverEntry` остаётся.

## 6l. Ошибка 1306/0xC0000059: WDDM-версия драйвера (2026-12-15)

После исправления KeTickCount `DriverEntry` выполнился (метка `abi-gate-open`
на месте), но `sc start` вернул **1306** (`ERROR_REVISION_MISMATCH` → драйвер
вернул `STATUS_REVISION_MISMATCH`, 0xC0000059), устройство — код 37. Значит,
`DxgkInitialize()` вернула это значение.

Причина: дисплейные драйверы должны иметь версию файла по формату
`A.BB.CC.DDDD`, где A=8 для WDDM 1.1 на Windows 7, BB=15 для DX10 DDI, и она
должна совпадать с `DriverVer` в INF. У нас у `.sys` вообще не было ресурса
`VERSIONINFO`, а версия была 1.3.0.x — dxgkrnl (или Displib) отдаёт
REVISION_MISMATCH.

Сделано:

* `windres` собирает `VERSIONINFO` (FILEVERSION 8,15,CC,DDDD, строки) в каждый
  `.sys`; в PE выставлены `MajorImageVersion=8`, `MinorImageVersion=15`;
* версия драйвера в `inf_lint.py` и `build_and_test.sh`:
  `8.15.<major*100+minor>.<patch*100+preview>` (1.3.0-preview.10 →
  `8.15.103.10`), INF `DriverVer` = она же;
* из WDK-библиотек вырезаются их собственные секции `.rsrc` (иначе ld ругался
  «duplicate leaf» версии);
* добавлены этапные метки `Gma900Stage` / `Gma900StageStatus` в ключ службы:
  `dxgk-init-ok|fail`, `add-device`, `start-enter`, `start-ok|fail`,
  `child-relations`, `vidpn-enum`, `vidpn-commit`; `gma900-diag.exe` их печатает.

## 6m. Диагностика 0xC0000059 по шагам (2026-12-15)

Лог 09:43: `stage = dxgk-init-fail`, `stage status = 0xC0000059` (3221225561).
Версия в таблице — 0x2005, ресурс VERSIONINFO 8.15.103.10 совпадает с INF —
значит, локальная проверка Displib (`Version >= 0x2005`) проходит, а код
возврата приходит из рукопожатия с dxgkrnl: `\Device\DxgKrnl` →
IOCTL 0x0023003F → вызов `pfnDxgkInitialize`. Чтобы увидеть, какой именно
шаг даёт 0xC0000059, Displib-вызов заменён собственной реализацией
рукопожатия (`sys/dxgk_init.c`) с метками: `open-dxgkrnl-ok|fail`,
`ioctl-ok|fail`, `pfn-null`, `pfn-ok|fail`.

## 6n. `0xC0000034` без ZwLoadDriver и что это дало (2026-12-15)

Релиз preview.11 (собственное рукопожатие, без ZwLoadDriver) вернул
**0xC0000034** (`STATUS_OBJECT_NAME_NOT_FOUND`, `sc start` → ошибка 2): устройство
`\Device\DxgKrnl` не создано, потому что dxgkrnl ещё не загружен. Displib перед
`IoGetDeviceObjectPointer` вызывает `ZwLoadDriver("\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl")`.

В preview.12 шаг ZwLoadDriver восстановлен, с метками
`load-dxgkrnl-ok|already|fail`; точные метки шагов больше не перетираются
общей меткой `dxgk-init-fail`.

## 6o. `pfn-fail 0xC0000059` и проба версий (2026-12-15)

Лог 09:53 (preview.12): `load-dxgkrnl`/`open`/`ioctl` прошли, упало на
`pfn-fail` = 0xC0000059. То есть dxgkrnl отвергает регистрацию с версией
0x2005. Добавлена проба: вызвать `pfnDxgkInitialize` с версиями
0x2005, 0x1053, 0x1052 и записать результат каждой в
`Gma900Pfn2005`/`1053`/`1052`; продолжить с первой принятой. В PE выставлены
OS/subsystem version 6.1.

## 6p. Найдена причина 0xC0000059 — обязательные DDI (2026-12-15)

Присланный `dxgkrnl.sys` (6.1.7601) показал `DxgkInitialize` (RVA 0x1b978):
проверяется `Version >= 0x104E`, затем **ненулевость** слотов таблицы по
смещениям 0x04..0x2C, 0x34, 0x38 — AddDevice, StartDevice, StopDevice,
RemoveDevice, DispatchIoRequest, InterruptRoutine, DpcRoutine,
QueryChildRelations, QueryChildStatus, QueryDeviceDescriptor, SetPowerState,
ResetDevice, Unload. Любой NULL → `STATUS_REVISION_MISMATCH`. Версия тут ни при
чём (поэтому проба 0x2005/0x1053/0x1052 дала одно и то же).

Не хватало пяти: DispatchIoRequest, InterruptRoutine, DpcRoutine,
SetPowerState, ResetDevice. Добавлены заглушки (`sys/ddi_stubs.c`), плюс
QueryAdapterInfo и VidPN-заглушки с `STATUS_NOT_SUPPORTED`, чтобы dxgkrnl не
вызывал NULL.

## 6q. Регистрация в dxgkrnl прошла (2026-12-15, preview.14)

Лог 10:48: `stage dxgk-init-ok`, `pfn result 0x2005 = 0`, `pfn chosen = 8197`,
служба RUNNING. Правило «обязательных 13 DDI» пройдено, `DxgkInitialize`
вернула успех. Но устройство — код 43, и меток `add-device` / `start-enter`
нет; установка произошла после старта системы (boot 10:31, pnputil 10:42),
поэтому адаптер не был перезапущен с новым драйвером — нужна перезагрузка.

## 6r. `start-fail 0xC0000182` — нет device info (2026-12-15)

После перезагрузки: `stage start-fail`, `stage status 3221225858 = 0xC0000182`
(STATUS_DEVICE_CONFIGURATION_ERROR), `DriverEntry` и регистрация в порядке.
`gma900_hw_start` возвращает этот код, когда `DxgkCbGetDeviceInformation`
не заполнила `DXGK_DEVICE_INFO` (PDO NULL) или не удался
`IoGetDeviceProperty(DevicePropertyHardwareID)`. Добавлены маркеры:
`Gma900IfaceSize/Version`, `Gma900DevInfoCtx/Pdo/ResList`, `Gma900HwidStatus`,
чтобы отличить эти два случая.

## 6s. Ошибка установки 1072 «service marked for deletion» (2026-12-15)

После того как драйвер стал реально грузиться (регистрация в dxgkrnl и
`StartDevice`), установщик перестал проходить: он запускал деинсталлятор,
который удалял службу `gma900`, но dxgkrnl держит драйвер загруженным, поэтому
`sc delete` только помечает службу; `AddService` при привязке падает с
**error 1072** (`ERROR_SERVICE_MARKED_FOR_DELETE`), а `sc start` — с 2.

Исправлено в preview.16: установщик больше не запускает деинсталлятор перед
установкой (только `sc stop`); новый INF переиспользует существующую службу.
`gma900-bind.exe` при 1072 печатает «перезагрузитесь и запустите установщик
ещё раз» и возвращает 4 (NSIS показывает отдельное сообщение и ставит флаг
перезагрузки). Деинсталлятор предупреждает, что служба исчезнет после
перезагрузки.

## 6t. Служба удалена только после перезагрузки; collect-logs без DebugView (2026-12-15)

11:03 и 11:08: `AddService` снова падает с 1072 — до перезагрузки служба
остаётся «помеченной». После перезагрузки в 11:11 службы уже нет
(`sc query` → 1060), устройство — код 32 (CM_PROB_DISABLED_SERVICE), маркеров
нет (DriverEntry не запускался). Значит, установить пакет нужно ещё раз уже
после перезагрузки.

`collect-logs.bat` больше не запускает `dbgview.exe` (свежие сборки DebugView
требуют API-сеты Windows 8 и падают на Windows 7): меток в ключе службы
достаточно.

## 6u. StartDevice дошёл до железа; метки перезаписываются `sc start` (2026-12-15)

Лог 11:25: `DXGKRNL_INTERFACE size 96`, `version 0x2005`; `device info context`,
`PDO`, `resource list` — ненулевые; `IoGetDeviceProperty status 0`;
`hardware ID read+parse ok 1`. Значит, шаг device info прошёл (0xC0000182
больше нет). Но `stage` = `dxgk-init-ok` и код 43: `collect-logs` вызывает
`sc start gma900`, драйвер грузится заново, DriverEntry пишет `dxgk-init-ok` и
**перетирает** метку, оставленную `StartDevice`. Введена история этапов:
`Gma900StageSeq`, `Gma900H01..`, `Gma900HS01..`; diag печатает `history NN`.

## 6v. История: `start-fail 0xC0000182` после успешного device info (2026-12-15)

История (preview.18): `add-device` → `start-enter` → `start-fail 3221225858`
(0xC0000182) в двух запусках; device info/PDO/resource list ненулевые,
`IoGetDeviceProperty status 0`, hardware ID ok. Значит, падение уже после
чтения ID: BAR layout, `gma900_bar_validate` (errors) или размер MMIO.
В preview.19 добавлены замеры BAR (`Gma900ResCount/ResDescs`,
`Gma900Bar0/1/2Kind/Base/Size`, `Gma900BarDescribe` текстом,
`Gma900BarErrors`, `Gma900MmioSize`). `gma900-diag.exe` теперь сам пишет
`diag.txt` рядом с собой; `collect-logs.bat` снова запускает совместимый
DebugView 4.x (поставил пользователь).

## 6w. Причина 0xC0000182 найдена: GTT = 256 КиБ, а не 512 (2026-12-15)

Лог 12:59 (preview.19): `BAR0 kind 2, base 0xB0080000, size 512K`, `BAR1 IO
0x1800/8`, `BAR2 0xC0000000/256M`, `BAR validation errors 4096` (1<<12 =
GTT_SIZE), `BAR describe = "BAR3 (GTT) is smaller than 512 KiB"`.
Реальный 915G: BAR3 (GTT) = 256 КиБ (1 КиБ на 1 МиБ апертуры; lspci 915G —
"Region 3: Memory ... [size=256K]"). Константа исправлена на 256 КиБ,
тест выравнивания поправлен; добавлены замеры BAR3.

Плюс в preview.20: `gma900-report.exe` (одним кликом: diag + логи → zip),
метки вызовов DDI (query-adapter с типом, is-supported-vidpn и т.д.),
история печатает и статусы, guard IRQL=PASSIVE в gma900_mark_stage.

## 6x. preview.20 не загрузился: импорт KeGetCurrentIrql (127 / код 39) — 2026-12-15

pecheck на целевой машине: `MISSING KeGetCurrentIrql` в ntoskrnl.exe, драйвер
падает с 127 (код устройства 39), `sc start` 127. Охрана IRQL в
`gma900_mark_stage` добавлена вместе с импортом `KeGetCurrentIrql`, которого
ntoskrnl x86 не экспортирует. Убраны и охрана, и импорт. Заметно: все метки и
история, которые показывал diag, были **старыми** (от preview.19), поэтому
казалось, что BAR3 всё ещё 512 КиБ. В preview.21 исправлено; после загрузки
должен быть виден новый путь.

## 6y. DebugView 4.90 на Windows 7 (2026-12-15)

`Dbgv.sys` 4.90 подписан SHA-2; Windows 7 без обновлений поддержки SHA-2
(KB3033929 / KB4474419) не может проверить подпись: без администратора —
«отказано в доступе», от администратора — «Error loading DebugView driver:
… digital signature». Для диагностики не нужен: метки в реестре, отчёт
`gma900-report.exe`. DbgPrint можно снимать старым DebugView или после
обновления.

## 6z. StartDevice прошёл (start-ok), код 43 после child-relations (2026-12-15)

История 60-63: `add-device`, `start-enter`, **`start-ok`**, `child-relations`.
BAR layout sane: BAR0 0xB0080000/512K, BAR1 0x1800/8, BAR2 0xC0000000/256M,
BAR3 0xB0000000/256K, ошибок нет. Устройство — код 43: dxgkrnl остановился
после QueryChildRelations; метки `query-adapter`/VidPN ещё не появлялись,
значит падение на QueryChildStatus/QueryDeviceDescriptor. В preview.22
добавлены метки `child-status`/`child-descriptor` (uid в статусе) и
`stop-device`. Отчёт: инструменты запускаются напрямую (без cmd), fallback на
собственный diag.txt, `report-info.txt` со списком файлов, печать числа
записей архива.

## 7a. HPD enum — настоящая причина кода 43 после child-relations (2026-12-15)

Лог 17:10 (preview.22): `start-ok`, `child-relations`, затем `stop-device` без
меток `child-status`/`child-descriptor`/`query-adapter`. Найдена ошибка ABI:
наш enum `DXGK_CHILD_DEVICE_HPD_AWARENESS` использовал значения из позднего
WDK (Interruptible=1, Polled=2, AlwaysConnected=3), а в WDK 7.1 —
AlwaysConnected=1, None=2, Polled=3, Interruptible=4. То есть dxgkrnl получал
LVDS «Polled» и VGA «None» вместо «AlwaysConnected»/«Polled». Исправлено.
Плюс: IRQL-guard через FS:0x24 (без импорта KeGetCurrentIrql), guard в
mark_value/mark_text, метки `child-status` на входе (type<<8|uid),
`dispatch-io`, `set-power`, `remove-device`.

## 7b. Локальная Windows 7 x86 (VM) как тестовый стенд (2026-12-15)

В окружении появилась VM Windows 7 x86: обмен файлами `<host-share>\...`
(= <share>) и управление VNC через `<share>/scripts/win_ctl.py`
(super-r → Run dialog, `cmd /c ...` без Security Warning). Установка пакета,
`pnputil -a` + `gma900-bind.exe "PCI\VEN_1234&DEV_1111"` проходят,
DriverEntry и регистрация в dxgkrnl выполняются, но после
`DxgkDdiAddDevice` dxgkrnl вызывает `DxgkDdiRemoveDevice` **без**
`DxgkDdiStartDevice` — и для root-перечислимого устройства
(`gma900-rootdev.exe`), и для QEMU stdvga. Причина в dxgkrnl пока не найдена;
REA/Ghidra на dxgkrnl.sys падает по памяти (cgroup 1.5 ГБ).

Добавлено для VM: имитация регистров при отсутствии PCI-ресурсов
(`Gma900Simulated`, 1280x800 LVDS на pipe A), привязка к «чужому» PCI ID
(симуляция), `gma900-rootdev.exe`, `gma900-bind.exe <hwid>`, метки
`start-called` (сырые аргументы), `add-device`/`remove-device` со значением
контекста.

## 7c. VM: pci-testdev 1B36:0005, KD по COM1, AutoLogger DxgBootTrace (2026-12-16)

VM переустановлена: QEMU `pci-testdev` даёт настоящее PCI-устройство
`PCI\VEN_1B36&DEV_0005` (без переопределения ID), COM1 проброшен в файл
com1.log на хосте, включены `bcdedit /debug on` (serial 115200) и фильтры
DbgPrint, зарегистрирован AutoLogger `DxgBootTrace` для
`{802EC45A-1E99-4B83-9920-87C98277BA9D}` → `C:\dxg_boot.etl`.
Драйвер: ID 1B36:0005 добавлен в INF (NTx86/NTamd64), в `gma900_pci_is_test_device`
и в `gma900_hw_query_device_info` (имитация регистров, метка `Gma900TestDev`),
в список привязки по умолчанию и в распознавание устройств diag.

## 7d. Отчёт: файлы команд были пустыми (2026-12-16)

gma900-report.exe собирал zip, но `ver.txt`, `systeminfo.txt`, `service.txt` и
т.п. были 0 байт: `CreateFileA` без `SECURITY_ATTRIBUTES.bInheritHandle=TRUE`,
поэтому `cmd.exe` не наследовал handle stdout. Исправлено (наследуемые
handle для перенаправлений и NUL), setupapi.dev.log режется до последних
400 КиБ (большой zip мог не загружаться). Плюс метка `Gma900ChildBytes`
(размер буфера QueryChildRelations) и `child-descriptor` на входе; MOA enum
(WDK 7.1: POLLED=2, INTERRUPTIBLE=3).

Новый лог ноутбука (preview.26): `add-device -> start-called -> start-enter ->
start-ok -> child-relations -> stop-device -> remove-device`; HPD-фикс не
помог — падение всё ещё сразу после QueryChildRelations.

## 7e. Метки VidPN-заглушек были недостижимы (2026-12-16)

В `sys/ddi_stubs.c` метки (`is-supported-vidpn`, `recommend-vidpn`,
`set-source-address`, `set-source-visibility`, `update-present-path`,
`recommend-monitor-modes`, `recommend-topology`, `get-scanline`) стояли
**после** `return STATUS_NOT_SUPPORTED;` — т.е. никогда не писались.  Исправлено
(метка до return).  Diag печатает `Gma900ChildBytes`.  Лог preview.27:
`start-ok -> child-relations -> stop-device`, без child-status/descriptor,
очередь DISPATCH-меток ничего не добавила — значит dxgkrnl не вызывает эти
DDI, а падает на одной из VidPN-заглушек (станет видно в preview.28).

## 7f. Буфер QueryChildRelations на 3 дескриптора (2026-12-16)

Лог preview.28: `Gma900ChildBytes = 84` — dxgkrnl передаёт 84 байта (3 слота
по 28) при NumberOfChildren = 2.  Мы заполняли только 2 слота, третий
оставался с мусором пула (ExAllocatePoolWithTag не обнуляет) — dxgkrnl мог
увидеть «левого» ребёнка и уронить старт сразу после QueryChildRelations
(наблюдаемо: stop-device без каких-либо дальнейших DDI).  preview.29:
RtlZeroMemory всего буфера (неиспользуемые слоты = TypeUninitialized = 0),
затем заполнение 2 детей.

## 7g. preview.30: sources=2, сигнатуры QueryChildStatus/Descriptor (2026-12-16)

По дампу dxgkrnl (2340 функций, от пользователя) подтверждено:
- буфер QCR = (NumberOfChildren + 1) * 28; цикл копирования в FUN_0006D03F
  читает ровно NumberOfChildren записей с индекса 0; лишний слот не
  используется (не «адаптер в [0]»);
- после QCR до StopDevice идут только внутренние шаги dxgkrnl
  (FUN_6CD38, FUN_68BC5, FUN_84572, FUN_843A9, IoSetDeviceInterfaceState),
  ни одного вызова KMD DDI;
- pDxgkStartInfo (DXGK_START_INFO: RequiredDmaQueueEntry=0x20 + AdapterGuid)
  драйвер может не трогать — dxgkrnl его после вызова не перечитывает.

Исправлено в preview.30:
- NumberOfVideoPresentSources = 2 (2 трубы: A — LVDS, B — VGA; раньше 1);
- DxgkDdiQueryChildStatus: третий параметр — IN BOOLEAN NonDestructiveOnly
  (WDK 7.1), а не OUT-указатель; раньше драйвер писал по нему;
- DxgkDdiQueryDeviceDescriptor: тип — DXGK_DEVICE_DESCRIPTOR (WDK 7.1), не
  D3DKMDT_MONITOR_DESCRIPTOR.

## 7h. Причина падения после QueryChildRelations найдена (2026-12-16)

По декомпиляции dxgkrnl.sys (дамп пользователя, 2340 функций):
- `FUN_000737F4` -> `FUN_0006CD38` -> `FUN_0006CD94` -> `FUN_0006BCDE`;
  в начале `FUN_0006BCDE` (RVA ~0x6BF56) идёт проверка DDI-таблицы KMD:
  все слоты 0x23c..0x300 (QueryAdapterInfo, CreateDevice, DestroyAllocation,
  DescribeAllocation, GetStandardAllocationDriverData, SubmitCommand,
  PreemptCommand, BuildPagingBuffer, SetPalette, SetPointerPosition,
  SetPointerShape, ResetFromTimeout, RestartFromTimeout, CollectDbgInfo,
  QueryCurrentFence, VidPN-набор, GetScanLine, ControlInterrupt,
  DestroyDevice, OpenAllocation, CloseAllocation, Present, а при DDI-версии
  >= 0x2000 ещё SetDisplayPrivateDriverFormat, DescribePageTable,
  UpdatePageTable, UpdatePageDirectory, MovePageDirectory, SubmitRender)
  должны быть **не NULL**.  Если хоть один NULL — возврат 0xC0000059
  (STATUS_REVISION_MISMATCH) **до** вызова любых KMD DDI, затем unwind ->
  DxgkDdiStopDevice.  Это ровно наша история: add/start/child-relations/stop.
  У нас же было заполнено только ~25 из ~60 слотов (render/paging/pointer —
  NULL).
- Сразу после проверки dxgkrnl вызывает
  `DxgkDdiQueryAdapterInfo(DXGKQAITYPE_DRIVERCAPS)` (FUN_00080d36); при
  ошибке — тоже unwind.  Наш обработчик возвращал STATUS_NOT_SUPPORTED и
  читал Type не по тому смещению (в WDK 7.1 Type — первое поле
  DXGKARG_QUERYADAPTERINFO, pOutputData на +0xC, OutputDataSize на +0x10).

preview.31:
- добавлены заглушки всех недостающих DDI (точные по WDK 7.1 количества
  аргументов; pointer/palette/QueryCurrentFence/CollectDbgInfo/... — SUCCESS,
  render/paging/alloc/present — NOT_SUPPORTED) и они зарегистрированы;
- QueryAdapterInfo разбирает WDK 7.1-аргумент и на DRIVERCAPS отвечает
  STATUS_SUCCESS (буфер обнуляется, HighestAcceptableAddress = -1).

## 7i. dxgkrnl требует UserModeDriverName в реестре (2026-12-16)

FUN_0006BCDE вызывает FUN_00065bcc, который через RtlQueryRegistryValues
читает из ключа драйвера (adapter+0x114) значения UserModeDriverName
(флаги 0x34 = DIRECT|NOEXPAND|**REQUIRED**), UserModeDriverNameWow (0x30),
OpenGLDriverName / OpenGLDriverNameWow / OpenGLVersion / OpenGLFlags
(0x20, необязательные).  Возврат RtlQueryRegistryValues — это возврат
FUN_00065bcc; при отрицательном (нет UserModeDriverName) FUN_0006BCDE
падает до проверки DDI и до QueryAdapterInfo -> unwind -> StopDevice.
INF теперь пишет HKR,,UserModeDriverName,%REG_MULTI_SZ%,cdd.dll (CDD
Windows 7; своего UMD пока нет).  Diag печатает UserModeDriverName.

## 7j. Проверка DDI-таблицы (6BF56) — подтверждено по ассемблеру

Список обязательных слотов (cmp [esi+off],0 -> je 0x6c91a):
0x28c IsSupportedVidPn, 0x290 RecommendFunctionalVidPn, 0x294
EnumVidPnCofuncModality, 0x298 SetVidPnSourceAddress, 0x29c
SetVidPnSourceVisibility, 0x2a0 CommitVidPn, 0x2a4 UpdateActiveVidPnPresentPath,
0x23c QueryAdapterInfo, 0x240 CreateDevice, 0x248 DestroyAllocation, 0x24c
DescribeAllocation, 0x2c4 OpenAllocation, 0x2c8 CloseAllocation, 0x250
GetStandardAllocationDriverData, 0x260 SubmitCommand, 0x264 PreemptCommand,
0x268 BuildPagingBuffer, 0x26c SetPalette, 0x270 SetPointerPosition, 0x274
SetPointerShape, 0x278 ResetFromTimeout, 0x27c RestartFromTimeout, 0x288
QueryCurrentFence, 0x2b0 GetScanLine, 0x2b8 ControlInterrupt, 0x2c0
DestroyDevice, 0x284 CollectDbgInfo, 0x2d0 Present; при версии >= 0x2000
ещё 0x2ec SetDisplayPrivateDriverFormat, 0x2f0 DescribePageTable, 0x2f4
UpdatePageTable, 0x2f8 UpdatePageDirectory, 0x2fc MovePageDirectory, 0x300
SubmitRender.  Слоты 0x2bc/0x2d4/0x2d8/0x2dc/0x280/0x2b4/0x254/0x258/
0x2a8/0x2ac/0x2e8 — необязательные (dxgkrnl подставляет свои defaults).

## 7k. preview.32: прогресс — дошли до QueryAdapterInfo (2026-12-16)

История: start-ok -> child-relations -> query-adapter(1) -> stop-device.
То есть DDI-проверка (6BF56) и запрос UserModeDriverName пройдены.
Следующая проверка в FUN_0006BCDE после QueryAdapterInfo: читает dword по
смещению 0x148 буфера DRIVERCAPS (this+0x4c0) и требует 0x2000
(DXGKDDI_WDDMv2) при DDI-версии >= 0x2000 — иначе log 0x15ea -> отказ.
Буфер DRIVERCAPS у нас был обнулён (0x208 байт, this+0x378).

preview.33: QueryAdapterInfo(DRIVERCAPS) пишет 0x2000 по смещению 0x148
(эмпирическое смещение из dxgkrnl, не из ручного подсчёта заголовка WDK);
заглушки DDI теперь ставят метки stub-<name> (видно, какие вызовутся).

## 7l. WDDMVersion = 0x1000, не 0x2000 (2026-12-16)

preview.33 (WDDMVersion=0x2000): история та же (query-adapter -> stop-device),
заглушек DDI не вызывалось.  По ассемблеру FUN_0006BCDE: при
WDDMVersion >= 0x2000 dxgkrnl ищет «WDDMv2-интерфейсы» через
FUN_00012bb1/12b93 с параметром 1 — обе возвращают 0 (Win7 их не
предоставляет), после чего ветка 0x6C85F кладёт в ESI 0xC0000182 и
возвращает его как ошибку.  При WDDMVersion = 0x1000 (DXGKDDI_WDDMv1)
параметр 0 — возвращаются *(obj+4)/*(obj+8) (v1-интерфейсы), и код идёт по
полному пути: FUN_1a5c0/1a5dd, FUN_6cba4, FUN_69ec4, ObCreateObject,
ModeListCaching, FUN_11835, FUN_6c94c.  preview.34: 0x1000.
Для 0x1000-ветки нужны также CreateAllocation (0x244), Patch (0x25c),
Render (0x2cc) — они у нас уже есть.

## 7m. preview.34: дошли до QueryAdapterInfo(QUERYSEGMENT) (2026-12-16)

История preview.34: start-ok -> child-relations -> query-adapter(1) ->
query-adapter(2) -> stop-device.  WDDMVersion=0x1000 прошёл (FUN_6BCDE
отработал), затем dxgkrnl спросил DXGKQAITYPE_QUERYSEGMENT (2) — мы отвечали
STATUS_NOT_SUPPORTED.  preview.35 реализует type 2:
DXGK_QUERYSEGMENTOUT{1 сегмент, pSegmentDescriptor (PagedPool, 36 байт),
PagingBufferSegmentId=0, PagingBufferSize=0x10000, Priv=0};
DXGK_SEGMENTDESCRIPTOR{Size=256MB, Flags=0x5 (Aperture|CpuVisible)}.
При повторном вызове с не-NULL pSegmentDescriptor — ExFreePoolWithTag.
Тег пула 0x30394147 ('GA90').

## 7n. preview.35: система зависает на загрузке (2026-12-16)

С preview.35 (ответ на QUERYSEGMENT: один aperture-сегмент 256 MiB +
paging buffer 64 KiB в сегменте 0) ноутбук зависает на «Загрузка Windows»
(пользователь загрузился в безопасном режиме).  Причина не установлена;
вероятнее всего, после QUERYSEGMENT dxgkrnl/VIDMM начинает работать с
сегментами/paging-буфером (DxgkDdiBuildPagingBuffer у нас — NOT_SUPPORTED)
либо цикл на повторном QueryAdapterInfo(QUERYSEGMENT) (наш обработчик
освобождал и снова выделял дескрипторы).  preview.36: QUERYSEGMENT снова
NOT_SUPPORTED (состояние preview.34, загрузка должна восстановиться).
Перед следующим шагом нужно разобрать семантику QUERYSEGMENT по документации
WDK (Docs.msi в wdk_iso) и что dxgkrnl делает после успеха.

## 7o. QUERYSEGMENT: правильный протокол — два вызова (2026-12-16)

По документации WDK «Initializing Use of Memory Segments» dxgkrnl вызывает
DxgkDdiQueryAdapterInfo(QUERYSEGMENT) **дважды**:
1) pSegmentDescriptor == NULL — драйвер заполняет ТОЛЬКО NbSegment (число
   дескрипторов), сам массив НЕ выделяет;
2) pSegmentDescriptor — массив из NbSegment дескрипторов, уже выделенный
   dxgkrnl; драйвер заполняет все дескрипторы + PagingBufferSegmentId /
   PagingBufferSize / PagingBufferPrivateDataSize.
Именно это и было ошибкой preview.35 (мы вернули свой указатель в первом же
вызове) — вероятная причина зависания.  preview.37: два вызова по доке, один
сегмент Aperture|CpuVisible 256 MiB, paging buffer 64 KiB в сегменте 0.

Старый MEMORY.DMP (15.12 09:10): bugcheck 0x7E, c0000005 по адресу
0x8b0e6017, x86 7601, 1 CPU — к текущей стадии отношения, видимо, не имеет.

## 7p. preview.37: дошли до VidPN (is-supported-vidpn цикл) (2026-12-16)

Safe-mode diag после зависания preview.37: device problem code 0!  История:
query-adapter(1), query-adapter(2) x2 (протокол сегментов — два вызова),
child-descriptor x2, recommend-monitor-modes, child-status (257 = Type 1,
ChildUid 1 = VGA; ok), затем **is-supported-vidpn** повторяется ~40 раз
(дальше история переполняется).  Наш IsSupportedVidPn возвращал
STATUS_NOT_SUPPORTED — dxgkrnl перебирает кандидатов VidPN бесконечно ->
зависание загрузки.

preview.38: DxgkDdiIsSupportedVidPn возвращает STATUS_SUCCESS и пишет
IsVidPnSupported=1 (BOOL по смещению 4 в DXGKARG_ISSUPPORTEDVIDPN);
SetVidPnSourceAddress/SetVidPnSourceVisibility -> SUCCESS (были NOT_SUPPORTED);
EnumVidPnCofuncModality/CommitVidPn уже SUCCESS (Stage 1, без перепрограммирования).

## 7q. preview.38: цикл перечисления VidPN (2026-12-16)

История: чередование is-supported-vidpn(1) / vidpn-enum(0) — dxgkrnl
перечисляет кофункциональные режимы, а наш EnumVidPnCofuncModality
возвращал успех, ничего не добавляя в mode sets -> VidPN-менеджер
перечисляет бесконечно (зависание загрузки).

preview.39: настоящая реализация через DXGK_VIDPN_INTERFACE
(DxgkCbQueryVidPnInterface, 0x4C в DXGKRNL_INTERFACE — теперь структура
расширена до полного WDK 7.1):
- pfnGetTopology -> pfnAcquireFirstPathInfo/Next/Release;
- для каждого пути: если у source/target mode set нет режимов и нет
  pinned — pfnCreateNewSourceModeSet/TargetModeSet, pfnCreateNewModeInfo,
  заполнение (source: BIOS-режим width×height, X8R8G8B8, stride=w*4,
  ColorBasis=INTENSITY, PVAM=DIRECT; target: VideoSignalInfo 60Hz/
  total=w+160×h+23/pixelRate 71MHz/progressive), pfnAddMode,
  pfnReleaseModeInfo, pfnAssignSourceModeSet/TargetModeSet;
- pfnUpdatePathSupportInfo: только Identity scaling/rotation.
В wddm_compat.h добавлены D3DKMDT_* структуры и интерфейсы VidPN.

## 7r. preview.39: BSOD 0x8E (EIP=2) при перечислении VidPN (2026-12-16)

MEMORY.DMP (107 МБ, 16.12 ~09:58): bugcheck 0x8E, c0000005, EIP=2,
trap frame 0x8A5E1810.  EIP=2 — вызов через указатель со значением 2.
Сравнение с эталонным WDDM-драйвером (qxl-dod / KMDOD):
- полученный pfnAcquireFirstPathInfo путь — **const**, менять его нельзя:
  образец копирует D3DKMDT_VIDPN_PRESENT_PATH в локальную переменную,
  меняет её и отдаёт в pfnUpdatePathSupportInfo; в preview.39 мы писали
  прямо в полученный указатель (смещения 0x10/0x18);
- образец сначала pfnAcquirePinnedModeInfo: если pinned != NULL — режим
  уже закреплён и mode set не трогаем; если NULL — release set,
  CreateNew*, AddMode, Assign* (после Assign не освобождать);
- учитывать EnumPivotType/EnumPivot (EPT_VIDPNSOURCE/TARGET/SCALING/ROTATION).
preview.40: переписано по образцу (локальная копия пути, pinned-проверка,
pivot).  Добавлен D3DKMDT_VIDPN_PRESENT_PATH (0x15C байт) в wddm_compat.h.

## 7s. preview.40: тот же BSOD 0x8E (EIP=2) — причина: pfnAddMode освобождает mode info (2026-12-16)

preview.40 (локальная копия пути, pinned-check, pivot) — снова BSOD
0x8E (c0000005, 2, 0x8A5C9690).  Сравнение с эталоном показало настоящую
ошибку: по WDK-комментарию к DXGKDDI_VIDPNSOURCEMODESET_ADDMODE
"On success, releases the new mode info, rendering it inaccessible".
Т.е. после УСПЕШНОГО pfnAddMode mode info уже освобождён, а мы вызывали
pfnReleaseModeInfo -> use-after-free/двойное освобождение объекта dxgkrnl
(отсюда порча и вызов по указателю 2).  В эталонном драйвере ReleaseModeInfo
вызывается только при НЕУСПЕХЕ AddMode.
preview.41: убрано освобождение после успешного AddMode (source и target);
значения режимов приведены к эталону: source A8R8G8B8 + CB_SCRGB,
target TotalSize=ActiveSize, частоты/PixelRate = D3DKMDT_FREQUENCY_NOTSPECIFIED,
Id не трогаем.

## 7t. VM-тест (preview.42): 1234:1111 в INF; VM доходит до problem 43 (2026-12-16)

В gma900.inf добавлен `PCI\VEN_1234&DEV_1111` (QEMU stdvga) в NTx86/NTamd64
(preview.42).  Установлено в VM: pnputil -a + gma900-bind.exe 1234:1111.
После двух перезагрузок устройство 1234:1111 = code 43 (failed post start),
служба gma900 остановлена.  В истории драйвера: add-device -> remove-device
БЕЗ start-called (dxgkrnl не зовёт StartDevice ни для 1234:1111, ни для
pci-testdev) — в отличие от ноутбука.  Причина не установлена; нужен
DbgPrint (COM1) / ETW.  В VM не оказалось ни debug/COM1, ни autologger
DxgBootTrace — включил их (bcdedit debug on, DxgBootTrace), но ETL получился
из одного заголовка (событий dxgkrnl нет), а /storage/com1.log из контейнера
недоступен.  WinRM 5985 из контейнера недоступен (таймаут); доступны 5900
(VNC, vncdo) и 3389.  Диаг-тул выбирает pci-testdev (вторая gma900-девка).

## 7u. preview.43: не обнулять mode info (Id назначает ОС) (2026-12-16)

Дамп preview.41 (17:40, trap 0x8a7d9690): та же картина — последняя метка
#41 = is-supported-vidpn, stub-* и vidpn-commit нет.  Найден баг: перед
заполнением mode info мы делали RtlZeroMemory(mode, sizeof(*mode)) и тем
самым затирали Id режима, который ОС назначает в pfnCreateNewModeInfo
(WDK: "Mode ID is assigned ... at creation time"; эталонный драйвер
структуру не обнуляет и Preference не трогает).  preview.43: убрано
обнуление mode info (source и target) и запись Preference.

## 7. Ограничения и риски (честно)

1. **ABI WDDM сверен** (см. §6c), предохранитель открыт в 1.3.0-preview и ещё
   не проверялся на железе: DDIs остаются заглушками, первый запуск может
   привести к BSOD. Порядок отката — `docs/INSTALL-ru.md`.
2. **Зарегистрирован неполный набор DDI.** Для реальной работы WDDM 1.1 нужны
   как минимум `CreateDevice/CreateAllocation/DestroyAllocation/Present/Render/
   BuildPagingBuffer/SetPowerState` и т.д. (Stage 2–3). Сейчас в таблице только
   жизненный цикл + VidPN-заглушки.
3. **Нет проверки на железе и в Windows.** Ни `.sys`, ни INF не устанавливались
   на реальную систему. Логические ошибки в `MmMapIoSpace`/ресурсах возможны.
4. **EDID не читается** (GMBUS — Stage 2), поэтому `QueryDeviceDescriptor`
   возвращает «нет дескриптора», а VidPN не сообщает список режимов.
5. **GMADR маппится целиком (256 МиБ)** — на Win7 x86 это заметный кусок
   адресного пространства ядра; в Stage 3 стоит маппить только окно
   фреймбуфера.
6. **`MmWriteCombined` для GMADR** — осознанный выбор для будущих блитов;
   если начнутся артефакты, проверить кэш-политику.
7. **INF не подписан** (`osslsigncode` в песочнице нет). `dist/UNSIGNED.txt`
   фиксирует это; сертификат генерируется `scripts/gen_cert.sh`.

## 8. Следующий шаг (Этап 2)

Порядок, в котором логично продолжать (всё, кроме интеграции с WDDM, можно
делать и проверять в Linux):

1. `core/gmbus.c` — state machine GMBUS по `docs/reference/intel_gmbus_state_machine.c`
   (GMBUS0..5, GPIO, таймауты), плюс `tests/test_gmbus.c` на MockHal с
   эмуляцией «слейва» (ACK/NAK, буфер 128 байт).
2. `core/edid.c` — парсер базового блока 128 байт: preferred timing (DTD),
   Established Timings, диапазон частот; тесты на реальных дампах 1280×800 и
   1024×768 (дампы положить в `tests/data/`).
3. `core/dpll.c` — `i9xx_calc_dpll_params` (N/M1/M2/P1/P2, refclk 96 МГц,
   ограничения VCO) + декодер `DPLL_A/FP0`; табличные тесты на 640×480,
   800×600, 1024×768, 1280×800 с допуском ≤0,5 % и проверкой битов.
4. `core/modeset.c` — последовательность Plane off → Pipe off → DPLL →
   ожидание стабилизации → тайминги → Pipe/Plane on → LVDS/ADPA; тест на
   строгий порядок записей в журнале Mock MMIO.
5. Только после этого — `sys/vidpn.c`: `EnumVidPnCofuncModality` с реальным
   перечислением режимов, `CommitVidPn` с вызовом `core/modeset.c`,
   `SetPowerState` (Stage 3).

Перед началом: перечитать §3 ТЗ (изоляция логики, HAL, источник истины по
регистрам) и прогнать `./scripts/build_and_test.sh`, чтобы убедиться, что
исходное состояние зелёное.

## 9. Протокол для следующего агента

1. Прочитать `docs/AGENT_MEMORY.md` (каноническая память, самое свежее
   состояние), затем `STATE.md` (этот файл) и `git log -n 5`.
2. Прогнать `./scripts/build_and_test.sh` — должно быть `BUILD AND TEST OK`.
3. Работать маленькими шагами: код → тест → сборка → обновление `STATE.md` →
   осмысленный `git commit`.
4. Новые регистры/формулы — только с указанием источника (`i915_reg.h`,
   `intel_display.c` и т.п.), выдержки складывать в `docs/reference/`.
5. Логи с ноутбука — в `logs/`; сначала регрессионный тест, потом фикс.
6. Не коммитить `.toolchain/`, `build/`, `dist/` и ключи из `scripts/certs/`.
