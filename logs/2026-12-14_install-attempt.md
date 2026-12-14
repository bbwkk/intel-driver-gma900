# 2026-12-14 — первая попытка установки на Acer Aspire 1640

Источник: фото экрана (install.bat и collect-logs.bat), ОС Windows 7 x86,
пакет из релиза v1.1.0 (`gma900-wddm-1.1.0.tar.gz`).

## Что запускалось

```
E:\gma> install.bat            (от администратора)
E:\gma> collect-logs.bat       (от администратора)
```

## Наблюдения

install.bat:

```
[1/4] enabling test signing ...            -> bcdedit выполнился
[2/4] trusting the test certificate ...
      no gma900-test.crt here - skipping.
[3/4] installing the driver package ...
      pnputil -i -a gma900.inf
        Обработка INF-файла: gma900.inf
        Не удалось установить драйвер ни на одно из устройств в системе:
        Дополнительные данные отсутствуют.
        Всего попыток: 1   Успешно импортированных: 0
      pnputil -i -a failed, trying pnputil -a ...
        Пакет драйвера успешно добавлен.
        Опубликованное имя: oem7.inf
[4/4] driver packages mentioning gma900:
      Издатель: gma900 WDDM project   gma900.inf
```

collect-logs.bat:

```
Collecting information into:
  E:\gma\gma900-logs-14.12.2026_08-29-54,03
Системе не удается найти указанный путь.   (9 раз)
diag.txt written
dbgview.exe not found ...
```

## Разбор (по setupapi.dev.log)

Из лога видно точную причину отказа `pnputil -i -a` — это не «нет устройства»,
а выбор драйвера по рангу:

```
>>> [Device Install (DiInstallDriver) - C:\Windows\INF\oem7.inf]
  dvi: Created Driver Node:
       HardwareID   - PCI\VEN_8086&DEV_2592
       DevDesc      - Intel GMA 900 (915G/915GM/910GL/910GML/E7221) WDDM 1.1 display adapter
       Signer Score - Not digitally signed
       Rank         - 0x80ff2001
  dvi: Created Driver Node:
       DevDesc      - Стандартный VGA графический адаптер
       InfName      - ...\display.inf_x86_neutral_36353e26d7770ebb\display.inf
       Rank         - 0x00fe2006
  dvi: Selected driver installs from section [vga] in display.inf
<<<  [Exit status: FAILURE(0x00000103)]
```

То есть Windows ставит неподписанный пакет по рангу ниже подписанного
штатного `display.inf` (штраф `0x80000000`), поэтому автоматическая установка
выбирает «Стандартный VGA». Дополнительно проверка подписи падала:

```
sig: Verifying file against specific (valid) catalog failed! (0x00000057)
sig: Error 0x80092003: An error occurred while reading or writing to a file.
inf: Installing catalog gma900.cat as: oem7.CAT
!    inf: Failed to install catalog - error ignored
!    inf: Error 2: The system cannot find the file specified.
```

— в INF был `CatalogFile = gma900.cat`, а самого `.cat` в пакете нет.

Успешный `pnputil -a` означает лишь, что пакет добавлен в хранилище
(`oem7.inf`, затем `oem8.inf` при повторных запусках), но не привязан к
устройству. `testsigning` в `bcdedit` уже `Yes`, устройство присутствует и
работает под штатным драйвером (problem code 0), `gma900.sys` в
`System32\drivers` отсутствует, службы `gma900` нет.
2. Пакет неподписанный (сертификата в комплекте нет), поэтому и ранг ниже, и
   предупреждение при установке. Для автоматической установки нужна подпись
   тестовым сертификатом + доверие ему (`TESTSIGNING` уже включён).
3. Папка логов не создалась: пакет лежит на загрузочной флешке Ventoy
   (`Ventoy (E:)`), том только для чтения — `mkdir "E:\gma\gma900-logs"`
   невозможен. Исправлено: `collect-logs.bat` выбирает первое доступное
   место (папка пакета → `Desktop` → `%TEMP%`), имя без локале-зависимых
   символов, создание проверяется, `setupapi.dev.log` копируется.
4. В INF была строка `CatalogFile = gma900.cat`, но файла `.cat` в пакете нет
   (подпись в Linux недоступна). Ссылка на отсутствующий каталог — отдельный
   источник ошибок валидации; строка закомментирована до появления подписи.

## Что делать дальше

1. Перезагрузить ноутбук.
2. Диспетчер устройств → Видеоадаптеры → Intel ... → Обновить драйвер →
   Выполнить поиск на этом компьютере → Выбрать из списка → Установить с диска
   → `gma900.inf` → «Intel GMA 900 ...» → «Установить этот драйвер, несмотря
   на предупреждение».
3. Перезагрузить, запустить `collect-logs.bat` (от администратора) и прислать
   папку `gma900-logs` (в ней будут `setupapi.dev.log`, `diag.txt`, журналы).
4. Ожидаемый результат: устройство с кодом 10 («не удаётся запустить») — это
   штатная работа ABI-предохранителя Stage 1; в `DbgPrint` должна быть строка
   `gma900: WDDM ABI not confirmed at build time - refusing DxgkInitialize.`

## Вторая попытка (09:03–09:06, пакет 1.1.2)

* `install.bat` отработал: `pnputil -a` → **oem9.inf** (третья копия пакета
  в хранилище), `-i -a` снова упал — причина та же (ранг неподписанного
  пакета против `display.inf`).
* В Диспетчере устройств было выбрано устройство **«Видеоконтроллер»** —
  это `PCI\VEN_8086&DEV_2792&SUBSYS_008F1025&REV_03`, вторая функция
  (legacy XPDM). Наш INF её намеренно не поддерживает, поэтому мастер
  обновления закономерно ответил «Не удалось найти драйверы для этого
  устройства».
* `diag.txt` подтверждает: `DEV_2592` по-прежнему на «Стандартный VGA»
  (service `vga`, problem code 0), `gma900.sys` в `System32\drivers` нет,
  службы `gma900` нет.

Вывод: обновлять нужно **«Видеоадаптеры» → «Стандартный VGA графический
адаптер»** (`DEV_2592`), а не «Видеоконтроллер». В 1.1.3 это явно написано в
`install.bat`, README и `README-INSTALL.txt`, а `gma900-diag.exe` печатает
отдельный блок про legacy-функцию с подсказкой.

Накопились три копии пакета (`oem7`, `oem8`, `oem9`) — перед финальной
установкой имеет смысл один раз прогнать `uninstall.bat`, чтобы удалить их.

## Третья попытка (09:14, пакет 1.1.3)

* Пользователь распаковал пакет в `%USERPROFILE%` и запустил «поиск драйверов
  в этой папке». Мастер снова ответил «Не удалось найти драйверы для этого
  устройства». Судя по предыдущим скриншотам, обновление опять запускалось на
  устройстве «Видеоконтроллер» (`DEV_2792`, код 28, функция 1) — для него
  драйвера в INF нет by design.
* `install.bat` 1.1.3 добавил в хранилище `oem10.inf` (четвёртая копия).

Вывод: навигация по Диспетчеру устройств слишком легко приводит не к тому
устройству, а поиск «по папке» зависит от того, что выбрано. Поэтому в 1.1.4
добавлен `gma900-bind.exe` (`UpdateDriverForPlugAndPlayDevices` +
`INSTALLFLAG_FORCE`), который жёстко нацелен на `PCI\VEN_8086&DEV_2592` и
запускается прямо из `install.bat`.

## Четвёртая попытка (09:18–09:20, пакет 1.1.4)

* `uninstall.bat` вызывал `pnputil -d oem10.inf -f`, а в Windows 7 порядок
  аргументов другой: `-f` должен идти **до** действия. pnputil печатал справку
  («Использование…»), пакеты `oem7…oem10` не удалялись.
* `install.bat` на шаге `[4/5]` падал с `Непредвиденное появление: .` и
  завершался до вызова `gma900-bind.exe`: строка
  `echo ... (see below).` внутри блока `if exist ... (` содержит
  неэкранированные скобки, которые cmd принимает за конец блока.

Исправлено в 1.1.5: `pnputil -f -d <inf>`; блок привязки переписан на метки
(`goto`) без вложенных скобок и без скобок в `echo`; в `install.bat` добавлен
понятный путь при неудаче привязки.

## Пятая попытка (09:24, пакет 1.1.5) — драйвер установлен

Привязка наконец прошла: `gma900-bind.exe` поставил пакет на `DEV_2592`.
По `diag.txt`:

```
description  Intel GMA 900 (915G/915GM/910GL/910GML/E7221) WDDM 1.1 display adapter
DriverVersion 1.1.5.0      InfPath oem7.inf      service gma900
problem code 39 (driver failed to load)
driver file  C:\Windows\System32\drivers\gma900.sys  26856 bytes
[service gma900] Start=3 Type=1 Group=Video  (служба создана)
```

Код **39** означает, что ядро не смогло загрузить образ `gma900.sys`, а не
отказ `DriverEntry` (тот дал бы код 10). Возможные причины: проверка подписи
(включён `TESTSIGNING`, а пакет не подписан), несовместимый формат образа или
неразрешённый импорт (READ_REGISTER_ULONG/WRITE_REGISTER_ULONG — валидные
экспорты ntoskrnl, но это надо подтвердить кодом ошибки SCM).

Для точной диагностики в `collect-logs.bat` добавлены `sc start gma900` и
`/rd:true` для журнала (новые события первыми) — версия 1.1.6.

Следующий шаг: `sc start gma900` → код ошибки; при 577 (подпись) попробовать
`bcdedit /set testsigning off` и перезагрузку (на x86 подпись ядра не
требуется, а режим TESTSIGNING как раз включает проверку).

## Шестая попытка (09:38, пакет 1.1.6) — причина кода 39 найдена

```
> sc start gma900
[SC] StartService: ошибка: 127: Не найдена указанная процедура.
WIN32_EXIT_CODE : 127 (0x7f)
```

127 = `ERROR_PROC_NOT_FOUND`: ядро не нашло один из импортов `ntoskrnl.exe`.
Виноваты `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG`: в WDK на x86 это
**макросы** (обычное volatile-обращение), а не экспортируемые функции, поэтому
в Windows 7 их в ntoskrnl нет. Именно поэтому образ не загружался (код 39).

Исправлено в 1.1.7: MMIO идёт через `volatile uint32_t *`, оба имени убраны из
`sys/imports/*.def`; в таблице импортов остались только
`DbgPrint`, `ExAllocatePoolWithTag`, `ExFreePoolWithTag`,
`KeStallExecutionProcessor`, `MmMapIoSpace`, `MmUnmapIoSpace`.

Ожидаемый результат после переустановки: драйвер загружается, `DriverEntry`
возвращает `STATUS_NOT_IMPLEMENTED` → устройство с **кодом 10** и строка в
`DbgPrint` про ABI-предохранитель.

## Седьмая попытка (09:44, пакет 1.1.7) — всё ещё 127

После удаления `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG` код остался **39**,
`sc start gma900` снова вернул **127**. Значит не нашлась ещё одна процедура:
`KeStallExecutionProcessor` — это функция **HAL** (`hal.dll`), а не экспорт
`ntoskrnl.exe`. Драйверы WDK линкуются и с `ntoskrnl.lib`, и с `hal.lib`;
наш импорт был зарегистрирован только на ntoskrnl.

Исправлено в 1.1.8: `sys/imports/hal.def` (`KeStallExecutionProcessor@4`,
`LIBRARY hal.dll`), сборка линкует `-lhal`. Итоговая таблица импортов:

```
hal.dll      KeStallExecutionProcessor
ntoskrnl.exe DbgPrint, ExAllocatePoolWithTag, ExFreePoolWithTag,
             MmMapIoSpace, MmUnmapIoSpace
```

## Восьмая попытка (09:53, пакет 1.1.8) — драйвер загрузился

```
problem code : 37 (Windows cannot initialize the device driver)
driver file  : C:\Windows\System32\drivers\gma900.sys  26449 bytes  (1.1.8)
sc start gma900 -> ошибка 1: «Неверная функция»
WIN32_EXIT_CODE : 1 (0x1)
```

Кода 39 и ошибки 127 больше нет: образ загрузился, `DriverEntry` выполнился.
Ошибка SCM **1 = ERROR_INVALID_FUNCTION** — это Win32-отображение
`STATUS_NOT_IMPLEMENTED` (0xC0000002), которое и возвращает наш
ABI-предохранитель. Код 37 («не удаётся инициализировать драйвер») —
следствие того же отказа.

Экран переключился на 800×600: Windows откатился на базовый режим, потому что
драйвер дисплея не стартует. Это ожидаемо для Stage 1.

Осталось подтвердить строку `DbgPrint` через DebugView (Capture Kernel) — тогда
инфраструктура Stage 1 полностью проверена на железе.

## Девятая попытка (11:18, пакет 1.1.9) — снова bat-парсер

`collect-logs.bat` упал с `Непредвиденное появление: ...`: в блоке
`if exist dbgview.exe (` строка `echo   starting DebugView (kernel capture) ...`
содержала неэкранированные скобки. Тот же класс ошибки, что был в
`install.bat` 1.1.4.

Исправлено в 1.1.10: скобки убраны из `echo`, а в сборку добавлен
`scripts/bat_lint.py`, который проверяет все `.bat` на этот и смежные классы
ошибок (скобки в `echo` внутри блока, неэкранированные `|`/`>`/`<`, отсутствие
метки для `goto`, незакрытые блоки).

## Итог (11:22, пакет 1.1.10) — Stage 1 подтверждён на железе

```
DriverVersion 1.1.10.0   problem code 37 (Stage 1 ABI gate)
sc start gma900 -> ошибка 1 (ERROR_INVALID_FUNCTION = STATUS_NOT_IMPLEMENTED)

[driver entry marker]
  DriverEntry ran        yes (1)
  build stage            ???????e
  interface version      8197 (0x2005)
```

Метка `DriverEntryRan` присутствует — значит ядро загрузило образ, вызвало
`DriverEntry`, тот прочитал `RegistryPath`, записал метку и вернул
`STATUS_NOT_IMPLEMENTED`. Это полное подтверждение работоспособности
инфраструктуры Stage 1.

Косметический баг: `Gma900BuildStage` записывался как ANSI-строка в REG_SZ,
поэтому читался как «???????e» (байты интерпретировались как UTF-16).
Исправлено в 1.1.11: строки теперь `WCHAR`, дизайн выводит версию интерфейса
и в десятичном, и в шестнадцатеричном виде.

## Регрессионные последствия

* `collect-logs.bat`: тест — запуск с read-only носителя (Ventoy/CD) и с
  русской локалью; проверять, что папка создана в доступном месте и содержит
  `setupapi.dev.log`, `pnputil.txt`, `diag.txt`.
* INF: `inf_lint.py` следит за версией `VERSION`+`.0` и сообщает об отсутствии
  `CatalogFile` (неподписанный пакет) как о примечании.
* Установка: `pnputil -i -a` для неподписанного пакета не работает by design
  (ранг ниже `display.inf`); проверять установку только через Диспетчер
  устройств. Если появится подпись — вернуть `CatalogFile` и проверить, что
  `pnputil -i -a` проходит без предупреждений.
