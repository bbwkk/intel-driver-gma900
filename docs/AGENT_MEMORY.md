- **Брендинг bbwk (v0.2.0, после релиза)**: логотип из
  general/bbwk-logo.svg → `assets/bbwk-logo-dark.svg` (копия) и
  `assets/bbwk-logo-light.svg` (все `#FFFFFF` → `#0F172A`: текст + белые
  стопы градиента).  `scripts/gen_assets.py` (чистый Python+Pillow,
  собственный SVG-растеризатор: flatten bezier + scanline fill nonzero/
  evenodd + радиальный градиент k) генерирует `assets/bbwk.ico`
  (16/24/32/48/256, тёмная скруглённая плашка #0B1020, логотип 0.62),
  `assets/social-preview.png` 1280×640, `assets/installer-sidebar.bmp`
  164×314 24-bit, `assets/installer-header.bmp` 150×57 24-bit.  В
  build_and_test.sh: `diag.rc` (IDI_ICON1=101 ICON assets/bbwk.ico +
  VERSIONINFO CompanyName=bbwk, ProductName="Intel GMA 900 WDDM 1.1 Driver
  (bbwk)", FileVersion="0.2.0.0") линкуется в gma900-diag.exe; KMD/UMD
  VERSIONINFO: CompanyName="bbwk", LegalCopyright="Copyright (c) 2026 bbwk
  (Apache-2.0)".  INF: ProviderString="bbwk", GMA900.DeviceDesc="Intel(R)
  GMA 900 WDDM 1.1 (bbwk)".  NSIS: MUI_ICON/MUI_UNICON=assets/bbwk.ico,
  MUI_HEADERIMAGE с installer-header.bmp, MUI_WELCOMEFINISHPAGE_BITMAP
  installer-sidebar.bmp, DisplayIcon="$INSTDIR\uninstall.exe,0".
  package_release.sh: шапка SHA256SUMS теперь `# sha256 of the v<VERSION>
  release package files`.  README: `<picture>` логотип dark/light (300px),
  скриншот assets/aero-v020.png.  Проверено: RT_ICON+RT_GROUP_ICON+RT_VERSION
  в gma900-diag.exe, RT_VERSION в sys/umd, строки bbwk/Apache-2.0
  встроены; PE import policy OK; новый zip
  gma900-wddm-v0.2.0-win7-x86.zip 253 120 байт, SHA256
  4679d17026da2707dab30f9a02ce53a437c453f1455a555848849039ee6405c0,
  SHA256SUMS 12/12 сходится, шапка v0.2.0.  Тег v0.2.0 передвинут на новый
  коммит, релиз GitHub обновлён (ассеты перезалиты).
- **Релиз v0.2.0 (финальный)**: VERSION=0.2.0 (DriverVer 8.15.2.0 =
  12/19/2026,8.15.2.0; формула CC=MAJOR*100+MINOR=2, DDDD=PATCH*100=0).
  В `build_and_test.sh` добавлена проверка PE-импортов (`objdump -p`):
  UMD — только KERNEL32.dll+msvcrt.dll, KMD — только ntoskrnl.exe+hal.dll+
  dxgkrnl.sys; libgcc*/libwinpthread*/libstdc* запрещены (после инцидента с
  libgcc_s_dw2-1.dll в preview.112).  `package_release.sh` кладёт в zip
  enable_aero.cmd/disable_aero.cmd, LICENSE (Apache 2.0), NOTICE, INSTALL.txt;
  архив `dist/gma900-wddm-v0.2.0-win7-x86.zip` 232 894 байт.  CHANGELOG
  (v0.2.0), README (Aero Done, лимиты), docs/INSTALL.txt обновлены.
  На ноутбуке: развёрнуты финальные gma900.sys (8.15.2.0, заменён с
  переименованием старого + перезагрузка) и gma900umd.dll; после reboot
  Composition=0 (disable_aero перед копированием) → enable_aero →
  `DwmIsCompositionEnabled=1`; `d3d9_test` done 10 presents,
  `d3d10l9_test` FeatureLevel=0x9100; скриншот
  general/v0.2.0/aero_v020.png (81.19% ненулевых); Gma900DebugTrace=0,
  gma900umd.debug отсутствует; Aero включён.
- **preview.112**: 1) Blt/TexBlt: 1:1 Blt → memmove по строкам, scaled →
  16.16 fixed-point (32-bit!), TexBlt — clip один раз + memcpy строк;
  **ВАЖНО: 64-bit деление в UMD (`long long` /) тянет libgcc_s_dw2-1.dll,
  которой нет на Windows → DLL не загружается → DWM/устройство падают
  (DwmIsCompositionEnabled=0, D3DERR_NOTAVAILABLE). Проверять импорты DLL:
  только KERNEL32 + msvcrt.**  2) shadow для pool==2 не-Primary: malloc
  вместо calloc.  3) 604B glass (bi->active==2) в blur-цикле: если все тапы
  по одной u (vertical-only), кэш 2 вертикальных 8-таповых колонок +
  линейная интерполяция по x (tx=(uu-32768)>>16, fx=(uu>>8)&0xFF) — убирает
  4-px сетку; тест 4×8→16×8 плавность vs билинейный эталон (352 assertions).
  4) frame-профиль в Present: `frame(draw=ms/кол-во blt=ms/кол-во texblt=ms
  create=ms)` + счётчики в UMD_DEVICE.  5) inv255 в sw_texel.
  На железе: после фикса импортов preview.112 работает — DWM enabled=1,
  d3d9_test Ok, frame(draw=31/6 blt=0/1..6 texblt=0 create=0) — Blt 0 мс
  (быстро!), copy_ms 0..16, cb_ms=0; скриншот aero_live_112.png в
  general/l112/; debug выключен, Aero включён.
- **preview.112**: 1) Blt/TexBlt: 1:1 Blt → memmove по строкам, scaled →
  16.16 fixed-point (32-bit!), TexBlt — clip один раз + memcpy строк;
  **ВАЖНО: 64-bit деление в UMD (`long long` /) тянет libgcc_s_dw2-1.dll,
  которой нет на Windows → DLL не загружается → DWM/устройство падают
  (DwmIsCompositionEnabled=0, D3DERR_NOTAVAILABLE). Проверять импорты DLL:
  только KERNEL32 + msvcrt.**  2) shadow для pool==2 не-Primary: malloc
  вместо calloc.  3) 604B glass (bi->active==2) в blur-цикле: если все тапы
  по одной u (vertical-only), кэш 2 вертикальных 8-таповых колонок +
  линейная интерполяция по x (tx=(uu-32768)>>16, fx=(uu>>8)&0xFF) — убирает
  4-px сетку; тест 4×8→16×8 плавность vs билинейный эталон (352 assertions).
  4) frame-профиль в Present: `frame(draw=ms/кол-во blt=ms/кол-во texblt=ms
  create=ms)` + счётчики в UMD_DEVICE.  5) inv255 в sw_texel.
  На железе: после фикса импортов preview.112 работает — DWM enabled=1,
  d3d9_test Ok, frame(draw=31/6 blt=0/1..6 texblt=0 create=0) — Blt 0 мс
  (быстро!), copy_ms 0..16, cb_ms=0; скриншот aero_live_112.png в
  general/l112/; debug выключен, Aero включён.
- **preview.111 (112B/76B fast-path, dirty-rect Present, fixed-point scale)**: