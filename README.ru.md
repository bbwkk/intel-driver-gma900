# gma900 — WDDM 1.1 драйвер для Intel GMA 900 (Windows 7 x86)

Open-source драйвер дисплея WDDM 1.1 и D3D9Ex user-mode драйвер для
встроенной графики Intel GMA 900 (Gen 3, 915G/915GM/910GL/E7221) под
32-битной Windows 7. Intel официально остановилась на XPDM, поэтому драйвер
написан с нуля; разработка ведётся на Linux (MinGW-w64), проверка — на
реальном Acer Aspire 1640 (915GM, 8086:2592).

Английская версия — [README.md](README.md), план — [ROADMAP.md](ROADMAP.md),
история — [CHANGELOG.md](CHANGELOG.md), заметки к релизу —
[docs/RELEASE_v0.1.0.md](docs/RELEASE_v0.1.0.md).

## Поддерживаемые PCI ID (функция 0)

`8086:2592` (мобильные 915GM/915GMS/910GML), `8086:2582` и `8086:2782`
(настольные 915G/915GV/910GL), `8086:258A` (E7221). Функция 1 (`8086:2792`)
намеренно не привязывается.

## Что работает в v0.1.0

- родной режим LVDS 1280×800, масштабируемые 1024×768 и 800×600 через
  панельный фиттер (PFIT);
- аппаратный курсор 64×64 ARGB (с контуром для монохромного I-beam);
- GTT-пейджинг, оптимизированный `Present` (переменный пакет со всеми
  SubRect, SPSC-очередь, `rep movsl`, порядок полос Y/X), `GetScanLine`,
  каркас обработчика VSync;
- `gma900umd.dll` (D3D9Ex UMD): `OpenAdapter`, `D3DCAPS9` (PS 2.0/VS 2.0,
  MaxTex 2048), таблица `FORMATOP`, все 121 слот `D3DDDI_DEVICEFUNCS`,
  создание/открытие/уничтожение ресурсов, `Lock`/`Unlock`, `Present`,
  программные `Clear`/`ColorFill`/`Blt`;
- на железе: `Direct3DCreate9Ex → CreateDeviceEx → Clear → PresentEx = S_OK`,
  `done 20 presents`.

## Ограничения v0.1.0

- нет композиции Aero/DWM (только базовая тема);
- нет аппаратного 2D/3D (Ring Buffer, PS 2.0) — блиты программные;
- нет S3/S4 и DPMS, внешний VGA/EDID не задействованы;
- сборка без подписи: установка через Диспетчер устройств → «Обновить
  драйвер» → «Установить с диска» (`gma900.inf`, Have Disk); `pnputil -a`
  работает только для подписанной тестовой сборки с `gma900.cat`.

## Установка (в один шаг)

1. Скопировать архив на целевую машину.
2. Диспетчер устройств → «Видеоадаптеры» → GMA 900 → «Обновить драйвер» →
   «Выполнить поиск» → «Выбрать из списка» → «Установить с диска» →
   `gma900.inf`, перезагрузка. (Подписанную тестовую сборку с `gma900.cat`
   можно ставить через `pnputil -a gma900.inf` / `install.bat`; неподписанный
   пакет pnputil отклоняет — нет каталога, подписанного Authenticode.)

Инструкция подробнее: [docs/INSTALL.txt](docs/INSTALL.txt) (EN),
[docs/INSTALL-ru.md](docs/INSTALL-ru.md) (RU).

## Сборка

```sh
./scripts/build_and_test.sh      # -> BUILD AND TEST OK
./scripts/package_release.sh     # -> dist/gma900-wddm-v0.1.0-win7-x86.zip
```
