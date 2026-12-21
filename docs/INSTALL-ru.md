# Установка на Windows 7 x86 — gma900 WDDM 1.1 (v0.3.0)

Драйвер написан с нуля для Intel GMA 900 (Gen 3, 915G/915GM/910GL/E7221) под
32-битную Windows 7; проверен на Acer Aspire 1640 (915GM, 8086:2592).
После установки работает живой рабочий стол **Windows 7 Aero** (композиция
DWM через программный 2D-конвейер драйвера).

## Состав пакета

```
gma900.inf        файл установки драйвера
gma900.sys        WDDM 1.1 kernel-mode display miniport
gma900umd.dll     D3D9Ex user-mode display driver (копируется в System32)
gma900-diag.exe   диагностическая утилита (--test-ring, --test-blt, --blt-stats)
install.bat       helper: добавить пакет и привязать его (от администратора)
uninstall.bat     helper: удалить пакет
enable_aero.cmd   включить Aero (композицию DWM) на Windows 7
disable_aero.cmd  вернуться к Базовой теме (остановить DWM)
LICENSE           Apache License 2.0
NOTICE            Apache 2.0 NOTICE
INSTALL.txt       инструкция (EN)
INSTALL-ru.md     этот файл
(gma900.cat + gma900-test.crt — только в подписанной тестовой сборке)
```

## Требования

- Windows 7 x86 (32-бит), видеоадаптер семейства Intel GMA 900:
  `8086:2592` (мобильные 915GM/915GMS/910GML), `8086:2582` (915G/915GV),
  `8086:258A` (E7221), `8086:2782` (настольные) — **функция 0**.
- Функция 1 (`8086:2792`, legacy-выход XPDM) намеренно не привязывается.
- Права администратора; файлы пакета — в папке на диске C: (например
  `C:\gma900`).

## Установка (один шаг, без ручного редактирования реестра)

1. Скопировать папку пакета на целевую машину (на диск C:).
2. Открыть **Диспетчер устройств** → «Видеоадаптеры» → GMA 900 →
   правый клик → **«Обновить драйвер…»** → **«Выполнить поиск на этом
   компьютере»** → **«Выбрать драйвер из списка уже установленных»** →
   **«Установить с диска»** → указать `gma900.inf` → в списке появится
   **«Intel(R) GMA 900 WDDM 1.1 (bbwk)»** → «Далее» → «Установить этот
   драйвер, несмотря на предупреждение» (пакет не подписан).
   Подписанную тестовую сборку с `gma900.cat` можно ставить через
   `pnputil -a gma900.inf` или `install.bat`; неподписанный пакет pnputil
   отклоняет (нет каталога, подписанного Authenticode).
3. Перезагрузка.

INF копирует `gma900umd.dll` в `Windows\System32` и прописывает в ключ
адаптера `UserModeDriverName = "gma900umd.dll"` и
`InstalledDisplayDrivers = "gma900umd"` — после перезагрузки работает
Direct3D 9Ex (и D3D10Level9 через `d3d10level9.dll`, FL 9_1).

Только для подписанной тестовой сборки: `bcdedit /set testsigning on`,
импорт `gma900-test.crt` в «Доверенные корневые центры сертификации» и
«Доверенные издатели», перезагрузка.

## Включение Aero (композиция DWM)

После установки драйвера и перезагрузки запустите **`enable_aero.cmd`**
(от имени вошедшего пользователя / администратора). Он выставляет:
`Composition=1`, `CompositionPolicy=2`, `UseMachineCheck=0`, тему
`Aero.theme`, `ThemeActive=1`, `Animations=0` и перезапускает `uxsms`.

Проверка: `dwm_state.exe` → `DwmIsCompositionEnabled = 1` (или запустите
`gma900-diag.exe`).

Откат к Базовой теме — **`disable_aero.cmd`** (`Composition=0` + перезапуск
`uxsms`). 2D-конвейер — программный растеризатор на CPU, поэтому Aero идёт
примерно с 30 FPS при перетаскивании окон (полный кадр ~48–70 мс).

## Диагностика

- `gma900-diag.exe` — адаптер, пакет драйвера, служба, метки `DriverEntry`,
  текущий режим экрана.
- `gma900-diag.exe --test-ring 100` — самотест кольца PRB0 через
  `D3DKMTEscape`: HEAD/TAIL, seqno, HWS, IIR/IMR/IER, IPEHR, INSTDONE,
  ESR/EIR, латентность.
- `gma900-diag.exe --test-blt` — 5 проверок аппаратного 2D BLT
  (`XY_COLOR_BLT` заливка, `XY_SRC_COPY_BLT` паттерн, перекрытия в обе
  стороны, оборот кольца на 1000 команд) + бенчмарк 200×256×256 (50 МиБ):
  ожидается ~1.3 ГБ/с HW BLT против ~185 МБ/с у CPU `memcpy`.
- `gma900-diag.exe --blt-stats` — счётчики HW BLT (`hw_blt_copy_rects`,
  `hw_blt_fallbacks`, CLFLUSH), состояние WDDM-фенсов
  (`wddm_async_submitted` / `wddm_async_completed_irq` / `wddm_sync_completed`),
  `ring_ready`, `ring_reset_count`, HEAD/TAIL, EIR/ESR.
- Лог UMD: создать пустой файл `C:\Users\Public\gma900umd.debug` — драйвер
  начнёт писать `C:\Users\Public\gma900umd.log`.
- Трасса KMD: DWORD `Gma900DebugTrace = 1` в
  `HKLM\SYSTEM\CurrentControlSet\Services\gma900` — драйвер дампит
  `Gma900Trace` / `Gma900Milestones` / `Gma900Sticky` / `Gma900Regs`.
- Kill-switch'и реестра (DWORD в `HKLM\SYSTEM\CurrentControlSet\Services\gma900`,
  по умолчанию 1; `0` отключает слой, требуется перезагрузка):
  - `Gma900EnableRing = 0` — кольцо PRB0/HWS/прерывания не трогаются вообще
    (откат к поведению v0.2.0);
  - `Gma900EnableHwBlt = 0` — классический CPU-путь 2D (без HW BLT);
  - `Gma900AsyncFence = 0` — синхронные WDDM-фенсы (без асинхронного
    `HWS[0x84]`-пути).

## Если экран стал неудобным (640×480)

Драйвер не перепрограммирует видеочип, поэтому картинка обычно остаётся.
Если Windows переключился на базовый режим:

- `F8` при загрузке → «Включить низкое разрешение видео (640×480)»;
- либо Диспетчер устройств → «Видеоадаптеры» → наш адаптер → «Откатить…»;
- либо `uninstall.bat` от администратора и перезагрузка — вернётся
  «Стандартный VGA».

## Удаление

```cmd
pnputil -d oem<N>.inf     (найти N: pnputil -e)
```

или `uninstall.bat` от администратора, затем перезагрузка.

## Что прислать разработчику

Папку `gma900-logs` целиком (`setupapi.dev.log`, `diag.txt`, `pnputil.txt`,
`service.txt`, `pnp-devices.txt`, `dbgview.log`) и вывод
`gma900-diag.exe --test-ring 100` (и `--test-blt`).
