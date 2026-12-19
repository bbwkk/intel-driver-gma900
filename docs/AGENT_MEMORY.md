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