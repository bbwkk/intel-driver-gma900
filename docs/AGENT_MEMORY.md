# AGENT_MEMORY.md — каноническая память проекта

> Заведено 2026-12-17 (после preview.61). Читать **первым** в каждой новой
> сессии и после сжатия контекста. Дополнять после каждой итерации и каждого
> теста на железе — вместе с кодом в том же коммите.

Проект: Intel GMA 900 (915GM) WDDM 1.1 драйвер для Windows 7 x86 (Acer Aspire
1640). Репозиторий: `bbwkk/intel-driver-gma900`, ветка `main`.

---

## 1. Текущий статус (на 2026-12-17, после preview.61)

- `preview.44 … preview.61` — **закоммичены и запушены** (commit `33d4866`,
  точка отката перед preview.62).
- **preview.75 — Stage 1 display milestone (тег `stage1-display-ok`)**: все 3
  режима работают на железе (1280×800 1:1, 800×600 через PFIT auto-scale,
  возврат на 1280×800). Финальные данные: `last-commit-wh=[1280x800]`,
  `last-commit-pfit=[8]`, `last-disp-size=[1280x800]`, `last-disp-stride=[1400]`,
  `PIPESRC_B=04ff031f`, `PFIT_CTL=00000008`, `DSPBSTRIDE=1400`,
  `DSPBSIZE=031f04ff`, `PFIT_RATIO=0`. `max-subrects=0x34` (52).
- **preview.111 (112B/76B fast-path, dirty-rect Present, fixed-point scale)**:
  1) `sw_ps_fast_analyze`: константный множитель теперь применяется со
  swizzle (`sw_const_swiz` — c0.wwww = 0xFF → все каналы = c0[3]); добавлен
  паттерн 112B `texld; mov rA.w, cK; mul rA, rA, cM.<swiz>; mov oC0, rA`
  (kind=4 + alpha_override); alpha_override применяется ДО умножения
  (итоговая альфа = (aov*ka+128)>>8) во всех fast-путях (1:1, generic,
  light_tri).  2) UMD dirty-rect: `UMD_RESOURCE` += dirty_valid/dirty_l/t/r/b,
  `umd_res_mark_dirty`; отмечается в Clear/ColorFill/Blt/TexBlt/Lock/draw
  (bbox рендеренных пикселей из sw_rast — новые поля ctx.bbox_x0..y1);
  Present копирует в BAR2 только dirty-прямоугольник (dirty_valid==0 → без
  LockCb/memcpy), логирует `copy_ms= cb_ms= dirty=WxH`.  3) масштабируемая
  ветка `sw_fast_quad` — 16.16 fixed-point (u_fp >> 16, inline clamp, без
  float/fldcw), проверки fmt/color_write вынесены.  4) `enable_aero.cmd` +=
  Animations=0.  Тест `test_sw_rast_fast_112b_mul_wwww` (c0.w=0.5, c1.x=1.0,
  сравнение с float-эталоном) — 322 assertions PASS.
  На железе: 112B/76B шейдеры созданы при открытии «Персонализации»,
  **спайков >100 мс нет** (draws=300 acc_ms=1092; в 110 было 343/359 мс),
  Present: copy_ms 0..16 (GetTickCount 15.6 мс), cb_ms=0, dirty-прямоугольники
  1280×800 первый, далее 747×800, 910×567, 882×508, 1280×550, 1280×68;
  Aero включён (DwmIsCompositionEnabled=1), debug выключен.
- **preview.110 (45°-скашивание 9-slice исправлено)**: в `sw_fast_quad`
  масштабируемая (не 1:1) ветка делала `u += dudx, v += dvdy` в x-цикле
  (на шаг по X прибавлялся вертикальный шаг!) → все 9-slice элементы
  aero.msstyles (углы теней, рамки, кнопки заголовка, hover) скашивались
  на 45°.  Теперь `v` (и `ty`) считаются ОДИН раз на строку, в x-цикле только
  `u += dudx`.  Регрессионные тесты: масштабируемый квад 8×8→32×24 с blend=0
  и с blend=1 + 88B `tex*t2` (сравнение с float-эталоном через
  `sw_rast_no_fast_override`, допуск ≤2; диагональные пиксели пары
  треугольников исключены — там float-эталон даёт пограничный тексель) —
  318 assertions PASS.  Атомарный `shot.ps1` (tmp + Move-Item) в
  tools/shot_atomic.ps1 и general/l110/.  ВАЖНО при деплое: при включённом
  Aero DWM держит DLL — `copy` в System32 молча не срабатывает; копировать
  после `disable_aero.cmd` (net stop uxsms) или `net stop uxsms`, затем
  `enable_aero.cmd`.  На железе (preview.110, окна taskmgr+«Персонализация»):
  кнопка «Закрыть» и углы чистые (сверено с 103c), `DwmIsCompositionEnabled=1`,
  debug-логи выключены.  Тайминги draw#1..#10 = 0/16/16/15/0/0/16/15/0/0 мс
  (итого ~78 мс с открытыми окнами).  Скрипты s1-раннера после рестарта:
  старый цикл зависал; поднимается через schtasks /it как ACER (см. ниже).
- **preview.109 (фикс склейки квадов — диагональные полосы на углах/кнопках)**:
  `sw_rast_draw`: при сборке уникальных вершин пары треугольников 5-я/6-я
  уникальная вершина больше не игнорируется (n=5 → отказ от квада), плюс
  проверка что 2 вершины встречаются дважды, 2 — по разу (диагональ квада);
  `sw_try_fast_quad`: явные 4 угла (tl/tr/bl/br, все найдены и различны),
  проверка площади двух треугольников = 2*rect (±1%), проверка согласованности
  UV на всех 4 углах (du/dy==0, dv/dx==0, BR согласуется с TR/BL; иначе
  fallback в sw_light_tri), константность d0/t0 для solid-видов; в тесты
  добавлен hook `sw_rast_no_fast_override` (принудительный float-эталон) и
  регрессионные тесты: две несвязанные вершины (не склеиваются, зазор пуст),
  повёрнутые на 90° UV, разорванный UV в BR, градиентный t2 в sw_light_tri
  (сравнение с эталоном ≤2) — 282 assertions PASS.
- **preview.108 live-стресс Aero (без watchdog, без debug-логов)**: debug
  выключен (`gma900umd.debug` удалён, `Gma900DebugTrace=0`), `enable_aero.cmd`
  (Composition=1, CompositionPolicy=2, UseMachineCheck=0, Aero-тема, рестарт
  uxsms) → `DwmIsCompositionEnabled=1`; 60-секундный прогон (live_test.cmd,
  Session 1): открыты notepad+calc, `d3d9_test.exe 2` — все hr=0, PresentEx
  hr=0x0, 20 presents; `d3d10l9_test` FeatureLevel=0x9100; скриншот
  aero_live_test.png (99.92% непустых, калькулятор/блокнот/персонализация
  в Aero-glass).  **dwm.exe WS: 38 132 КБ старт → 55 332 КБ через 60 с (после
  открытия 2 окон), через несколько минут 55 308 КБ — стабильно, утечки
  shadow нет**.  Application/System Event Log (последние 25): нет падений
  dwm/milcore, нет TDR 4101/BugCheck.  Скрипты enable_aero.cmd/
  disable_aero.cmd/live_test.cmd в <share>/general/l100/.  **Aero оставлен
  включённым** (Composition=1) для живой проверки пользователем.
- **preview.108 (стабильность/уборка)**: `DestroyDevice` делает sweep
  таблицы ресурсов (free shadow, memset слот), чтобы не течь и не забивать
  1024 слота при рестартах DWM; `umd_res_new` логирует `resource table FULL`.
  `DestroyResource` освобождает shadow и обнуляет слот (переиспользование
  слотов ✓); декл/шейдеры освобождаются в Delete*.  Live-стресс Aero без
  watchdog/debug-логов готовится (enable_aero.cmd/disable_aero.cmd/
  live_test.cmd в <share>/general/l100/); на момент записи ноутбук
  снова был недоступен из сети (EHOSTUNREACH), тест отложен.
- **preview.107 (цвет blur исправлен + fixed-point циклы)**: 1) tap0 в
  blur — это **t1.zw** (было t0.xy): таблица `{1,2},{1,0},{2,0},{2,2},
  {3,0},{3,2},{4,0},{4,2}` весов c1,c0,c2..c7; 2) `mul r0.xyz, r0, c9.x` —
  k9 берётся из c9[0] для всех каналов (было c9[1]/c9[2]=0 → терялся зелёный/
  синий).  В `sw_raster_triangle` ДО общей барицентрики: (a) fixed-point цикл
  blur (8 пар t1..t4 в 16.16 текселях, clamp inline, без float/fldcw/функций);
  (b) `sw_light_tri` для остальных fast-видов PS (copy/tex*const/tex*t2/
  solid) — та же fixed-point интерполяция 1 uv + t2/d0, целочисленный blend.
  Тесты: 604B с c9=(0.6,0,0,0); отельный тест tap0=t1.zw (VS пишет oT1);
  clamp-адресация → fixed-point blur-цикл; 270 assertions PASS.
  Aero (watchdog): draw#1 16 мс, #2 0, #3 0, #4 0, #5 0, #6 0 (26616 px blur),
  #7 16 мс (66141 px blur), **#8 16 мс (208250 px, fast=109391)**, #9 0,
  #10 0 → **суммарно 48 мс на кадр** (было ~327 мс в 106).  Сравнение
  aero_screen107 vs 105: whole 0.28, window 0.21, **taskbar 3.65** (max 237 —
  часы 01:19 vs 01:33), 99.48% ненулевых, zero rows/cols 0.
- **preview.106 (целочисленный 8-tap Aero Glass blur)**: `sw_ps_detect_blur`
  распознаёт 496B (`8×mov, 8×texld, mul, 7×mad, mov, mov`) и 604B
  (+ `mul,mad,mad,mul,mad,add,mov,mov` = glass tint) и при совпадении
  отключает quad fast-path; в `sw_raster_triangle` добавлена ветка: 8 тапов
  `t0.xy,t1.xy,t2.xy,t2.zw,t3.xy,t3.zw,t4.xy,t4.zw` (веса c1,c0,c2..c7,
  масштаб 256), целочисленная сумма `>>8`, для 604B `luma=(54r+183g+19b)>>8`,
  `rgb=(rgb*c9 + luma*c8)>>8 + c10`, alpha=255; запись через blend.
  Тесты: `build_blur_ps` (496B/604B программно) — 266 assertions PASS.
  Aero (watchdog): blur fast=26616 (draw#6, 204×574) 31 мс, fast=66140
  (draw#7, strip 68, 66140 px) 78 мс; draw#10 fast=1 0 мс (381808 px);
  draw#2 fast=16 0 мс.  Остаются медленными: draw#8 (list 208, fast=91 из
  104) 203 мс — остальные 13 квадов/не-квад треугольники идут через
  float-интерпретатор; сумма кадра ~510 мс (draw#1..#10 в этом прогоне:
  0,0,0,0,15,31,78,203,0,0 мс + прочие).  Скриншот aero_screen106.png —
  100%?? см. лог.  Следующее: ускорить оставшиеся 13 квадов draw#8
  (интерполяция `t2` в 16.16 fixed-point в raster_tri для 88B) и blur-ветку
  (вынести barycentric-интерполяцию attr[2..9] за пределы blur-ветки).
- **preview.105 (быстрый fast-quad + t2)**: `sw_fast_quad` переписан:
  проверки (blend/format/color_write/kind) вынесены из цикла, 1:1 ветка —
  целочисленный сканлайн по строкам (без float в x-цикле), kind 7
  (`texld r0,t1,s0; mul r0,r0,t2; mov oC0,r0` — 88B): цвет из `t[mul_t]`
  (если одинаков на 4 вершинах; иначе generic), `alpha_override` для 96B
  (`mov r0.w, c0.x`), 1:1 copy/tex*const/solid с premultiplied blend без
  деления.  Тесты: `test_sw_rast_fast_mul_t2` (88B, t2=0.5 → 0x80),
  258 assertions PASS.  Дамп PS tokens теперь для всех шейдеров ≤160 DWORD
  (блоками по 40) — получены точные токены 496B (124 dword) и 604B (151).
  Результат Aero (watchdog): draw#5 (28924 px, fast=4, 0 мс), draw#6
  (632840 px, fast=4, **16 мс**), draw#10 (409248 px, fast=1, 0 мс), draw#4
  (fast=1, 0 мс); но **496B/604B blur (draw#1 172, draw#2 390, draw#7 187,
  draw#8 406 — fast=0)** остаются на float-интерпретаторе.  Структура 496B:
  def c8=(1,0,0,0); dcl t1..t4; dcl_2d s0; r0..r3=(t1..t4).zw; 8×texld
  (t0,t1,t2,r1,t3,r2,t4,r3, s0); mul r0.xyz,r0,c1; цепочка mad r0.xyz,r0,c2..c7
  с r5/r1/r6/r2/r7/r3; mov r0.w,c8; mov oC0,r0.  604B дополнительно:
  def c11=(0.7152,0.2126,0.0722,1.0); после blur 8 mad с c11 (tint/glass),
  mul c9, mad c11, add c10.  Скриншот aero_screen105.png — 100% ненулевых
  пикселей.  Следующее: специализированный целочисленный fast-path для этих
  двух blur-шейдеров (8×texld + mad-цепочка) и квады внутри TRIANGLESTRIP
  с вырожденными треугольниками (draw#2 prims=68, tris=24).
- **preview.104 (fast-path заработал)**: `sw_ps_fast_analyze` теперь
  сохраняет `texcoord_idx` из `texld` (DWM шлёт texld по **t1**, t0 — константа)
  и распознаёт 96B (`texld,mov,mov`), 88B (`texld,mul,mov` с множителем tN →
  copy), 68B (`4×mov` — `oC0 = t0.bgrw` — solid-цвет из t0 с R/B swap);
  `sw_try_fast_quad` читает `t[texcoord_idx]`; диапазон пикселей в fast-кваде
  полуоткрытый (`ceil(xmin)..ceil(xmax)-1`) — смежные квады не двоят края;
  fast-quad применяется к парам треугольников в TRIANGLELIST (`prim_count`
  чётный, 4 уникальные вершины) и strip; в лог PS ≤96B добавлен дамп токенов
  (`PS tokens:`).
  Результат (Aero, watchdog): **fast>0** — draw#3 fast=91 (140 мс, было 250),
  draw#4..#8 fast=1 и **0 мс**, **draw#9 (обои 1280×800, ps=2 fast=1):
  pixels=1 024 000, 110 мс** (было 2090 мс); скриншот aero_screen104b.png —
  **100.00% ненулевых, zero rows=0, zero cols=0**.  Всё ещё медленно:
  496B/604B blur (draw#1 172 мс, draw#2 390 мс, draw#10 171 мс — fast=0),
  сумма кадра ~0.98 с (было ~1.4 с).  Тесты: 254 assertions PASS.
- **preview.103 (Aero-прогон после возврата темы Windows 7)**: Aero снова
  активен (Composition=1 + рестарт uxsms → DWM рисует: draw#1..10 — окна,
  taskbar, 68/208-prims, ps=0/ps=2).  Тайминги: draw#1 172 мс (204×574),
  draw#2 374 мс (1280×800, 68 prims), draw#3 250 мс (208 prims), draw#4
  249 мс (185 652 px, ps=2), draw#5 265 мс (195 780 px, ps=2), draw#7
  109 мс, draw#10 125 мс.  **`fast=0` во всех draw** — быстрый путь не
  срабатывает: 20-байтный PS (`mov oC0,r0` — без texld) и 96-байтный
  (`texld,mov,mov`) не распознаются `sw_ps_fast_analyze` (там нет паттерна
  `texld,mov,mov`), а 60-байтный (`dcl,dcl,texld,mov`) распознаётся
  (kind=3), но `sw_try_fast_quad` его отклоняет (вероятно детект квада:
  oPos.w/координаты/UV-маппинг).  Фильтры больше не блокируют fast-path.
  В логе stats добавлен `fast=%lu`.  Скриншот aero_screen103c.png —
  Aero-рабочий стол с окнами.  Watchdog вернул Basic (Composition=0).
- **preview.103 (фиксы half-pixel + shadow + быстрые пути)**: в sw_rast
  убран лишний `-0.5` в screen-трансформе (d3d10level9 уже применяет
  D3D9 half-pixel offset), центры пикселей целые (px=x, py=y) → покрытие
  1:1 (1280×800 → 1 024 000 пикселей); в UMD `D3DDDIPOOL_SYSTEMMEM == 1`
  (было проверка 3) — для pool=1 с pSysMem AllocateCb не вызывается;
  добавлены **RAM-shadow** буферы (`UMD_RESOURCE.shadow` — calloc для
  не-shared и не-sysmem ресурсов ≤16 МБ): lock/unlock работают с shadow
  (без LockCb), Present перед PresentCb копирует shadow→реальную аллокацию
  через LockCb+memcpy+UnlockCb, DDI Lock с shadow возвращает shadow+offset;
  DestroyResource free(shadow).  В sw_rast добавлены **быстрые целочисленные
  сканлайн-пути** для осевыровненных квадов: `sw_ps_fast_analyze` (solid
  const/v0, tex copy, tex*const, tex*v0), `sw_fast_texel` (nearest,
  A8R8G8B8/X8R8G8B8/A8/L8/A8L8, wrap/mirror/clamp), `sw_fast_blend`
  (ONE/INVSRCALPHA premultiplied, SRCALPHA/INVSRCALPHA), `sw_fast_quad`
  (заполнение прямоугольника с интерполяцией u/v), `sw_try_fast_quad`
  (детект axis-aligned квада, 2 треугольника, w=1).  Тест: 186 assertions,
  включая 1:1 покрытие ровно W×H со scissor (stat_pixels==32) — PASS.
  **На железе Aero не проверено в этом цикле**: рабочий стол был переключён
  на classic.theme (HKCU Themes\CurrentTheme = classic.theme — окно
  «Персонализация» открыто, тема «упрощённый стиль»), поэтому
  DwmIsCompositionEnabled=0 даже при Composition=1 + рестарте uxsms; попытка
  прописать Aero.theme+ThemeActive=1 без перезахода не помогла.  Скриншот
  aero_screen103.png — Basic-стол с окном «Персонализация» (98.4% ненулевых
  пикселей).  `d3d9_test`/`d3d10l9_test` с preview.103 зелёные.
  Следующее: вернуть Aero-тему (или перезайти) и снять тайминги draw#1..#6.
- **preview.102 (pSysMem — ЖИВОЙ КАДР AERO!)**: d3d10level9 создаёт
  D3DDDIPOOL_SYSTEMMEM (3) ресурсы (кольцевой VB 640032×1, IB 120006×1,
  staging-текстуры) САМ и передаёт буфер через `pSurfList[0].pSysMem`
  (+ SysMemPitch); при Lock(NotifyOnly) отдаёт приложению именно pSysMem.
  UMD: `UMD_RESOURCE` += `sys_mem`, `pool`; CreateResource сохраняет
  sys_mem/SysMemPitch->Pitch, для Pool==3 с sys_mem НЕ вызывает AllocateCb
  (hAllocation=0, hKMResource=0); umd_lock_alloc/unlock_alloc при sys_mem
  обходят LockCb/UnlockCb; DDI Lock при sys_mem или NotifyOnly не зовёт
  LockCb и выставляет pSurfData из sys_mem с учётом Range/Area/Box;
  DestroyResource зовёт DeallocateCb только если hAllocation!=0.
  РЕЗУЛЬТАТ (Aero, Composition=1 + рестарт uxsms, watchdog):
  `vb0: 0.000 0.000 0.500 1.000 … 1280.000 0.000 0.500 1.000` (реальные
  вершины!), **`stats: pixels=1021921 tris=2`** для draw#1 (обои 1280×800),
  draw#2 320×47: 14674 px, draw#3 51160 px и т.д.;
  `aero_screen102.png` — 99.7% ненулевых пикселей, 107 740 уникальных цветов
  (рабочий стол Windows 7 с обоями, иконками и панелью задач нарисован
  программным растеризатором!).  Тайминги: draw#1 2090 ms (полный экран,
  интерпретатор на пиксель — fast-path классифицирован ps=2, но реального
  ускоренного цикла ещё нет), draw#2 312 ms, draw#3 1139 ms, draw#4 187,
  #5 109, #6 0 ms.  Present hr=0x0, DestroyDevice нет, DDI stub=0.
  Watchdog вернул Basic (Composition=0, enabled=0).  Следующее: реальные
  быстрые пути ps (без интерпретатора на пиксель) и снижение времени кадра
  (сейчас ~2 с на полноэкранный квад).
- **preview.101 (Lock range/area/box + диагностика вершин)**: `umd_Lock`
  теперь учитывает RangeValid (Range.Offset), AreaValid (Area.top/left*bpp),
  BoxValid (Box.Top/Left*bpp) и логирует первые 10 Lock (hRes/flags/range/
  area/data).  SetStreamSource сбрасывает `stream_um_base[s]`.  Лог при
  draw#1..#3: `decl[i] st/off/type/usage/uidx`, `stream[0..3] res/off/stride/
  ptr`, первые 12 float из `streams[0].base + vstart*stride`, и для tris==0
  `vtxN oPos/t0/in0/in1`.  `ps_classify` распознаёт паттерн `texld, mov, mov`
  → **`ps=2` для draw#1 ДОСТИГНУТ**.
  Результат preview.101 (Aero, watchdog): decl DWM — 4 элемента:
  `usage=5 uidx=0 type=2(FLOAT3) off=0`, `uidx=1 type=8(UBYTE4N) off=12`,
  `uidx=2 type=1(FLOAT2) off=16`, `uidx=3 type=1(FLOAT2) off=24`,
  stride=32, stream[0].res=72172400; **`vb0` (первые 12 float из буфера) —
  ВСЕ НУЛИ** → вершины из VB не приходят (при том, что Lock#2..6 flags=0x84
  (NoOverwrite|NotifyOnly) возвращают base 03CA0000).  `stats: pixels=0
  tris=0`, Lock-диагностика: Lock#1 flags=0x80 (NotifyOnly), Lock#2..6
  flags=0x84; RangeValid/AreaValid в этом прогоне не встречались.
  Причина нулевого VB — следующий шаг (куда DWM реально пишет вершины:
  возможно, LockCb в нашем umd_lock_alloc с LockEntire=1 возвращает другой
  VA, либо данные в system memory приходят через другой аллокационный путь).
  В System Event Log свежих BugCheck (1001/41/4101) не видно; Minidump —
  только старые от 17.12.  Недоступность ноутбука после Aero — вероятно
  сетевой сбой/зависание, без нового дампа.
- **preview.100 (SM2.0 исправления)**: длина инструкции теперь
  `1 + param_count` (comment — `1 + ((tok>>16)&0x7FFF)`), dcl-пара order
  usage→dst, texld project/bias из бит 16..17 токена опкода, `ps_classify`
  по param_count, format_opcodes без пустых элементов; дебаг-вершины в логе
  при tris==0 (`vtxN oPos=... t0=...`).
  Результат: `ops=` стал чистым (напр. PS 304 байт: 81,31,31,2,1,1,2,1,2,1,1,
  66,66,66,66,2,2,2,5,1,65535), НО на железе `stats: pixels=0 tris=0`, а для
  draw#1 все три вершины дают одинаковый `oPos=-1.001,1.001,0,1` и
  `t0=1,1` (т.е. входные вершины из вершинного буфера не читаются/не доходят
  до VS — надо разобрать vertex decl/streams у DWM и разобрать 196-байтный VS).
  Ноутбук после прогонов Aero снова уходил в недоступность (вероятно сбой),
  восстановлен Basic (Composition=0).
- **preview.99 (программный растеризатор + SM 2.0)**: новый модуль
  `umd/sw_rast.c/h` (чистый C, без Windows API): интерпретатор vs_2_0/ps_2_0
  (dcl/def/mov/add/sub/mul/mad/dp3/dp4/dp2add/min/max/slt/sge/rcp/rsq/frc/
  lrp/cmp/cnd/abs/nrm/exp/log/pow/texld/texkill, swizzle/srсmod/writemask/
  saturate; регистр-типы с учётом D3DSP_REGTYPE_MASK2 — COLOROUT=8, SAMPLER=10;
  пропуск version-токена 0xFFFE/0xFFFF и COMMENT (длина в bits16..30);
  вершины по D3DDDIVERTEXELEMENT (FLOAT1..4/D3DCOLOR/UBYTE4(N)/SHORT(N)/
  USHORT(N)/FLOAT16), треугольники list/strip/fan, scissor, viewport,
  alpha-blend (ZERO/ONE/SRCALPHA/INVSRCALPHA/DESTALPHA/.../BLENDFACTOR),
  color write mask, текстуры A8R8G8B8/X8R8G8B8/A8/L8/A8L8, sampling
  wrap/mirror/clamp point/bilinear, быстрая классификация ps (solid/tex/
  tex*c0)).
  UMD: таблица ресурсов 1024 (было 64); состояние пайплайна в UMD_DEVICE
  (tex[8]+address/filter, streams[16]+offset/stride, IB, vertex decl,
  vs/ps с копией байткода, константы vs[256][4]/ps[32][4]+I/B, render
  states blend/scissor/cull/colorwrite/blendfactor, viewport, scissor);
  реализованы SetRenderState/SetTextureStageState/SetViewport/SetScissorRect/
  SetStreamSource/SetStreamSourceUm/SetIndices/SetIndicesUm/SetTexture/
  Set*Shader*/Set*Const* /DrawPrimitive/DrawIndexedPrimitive/DrawPrimitive2/
  DrawIndexedPrimitive2 (умный разбор индекс-буфера 2/4 байта, лок RT/VB/IB/
  текстур, лог draw#N и раз в 300 draw `draws= acc_ms= last_ms=`).
  Логи шейдеров: `CreatePixelShader … ops=`, `CreateVertexShaderFunc … ops=`;
  `stats: pixels= tris=` после первых 10 draw.
  KMD: `GMA900_ALLOC_TRACK_MAX 64→512`; в SetVidPnSourceAddress форматирование
  sticky только при IRQL<=DISPATCH_LEVEL (MMIO-флип на DIRQL).
  Linux-тест `tests/test_sw_rast.c` (в build_and_test.sh) — textured quad
  vs_2_0+ps_2_0 с alpha-blend и scissor; BUILD AND TEST OK (182 assertions).
  На железе (preview.99, Composition=1+uxsms): DWM рисует (draw#1..10 —
  type 5-strip/4-list, ps generic из-за несовпадения классификации),
  `Present hr=0x0` без DestroyDevice, но **`stats: pixels=0 tris=0`** —
  растеризатор не выдал треугольников.  Исправлено: пропуск version-токена
  (0xFFFE/0xFFFF) и COMMENT (длина в bits 16..30); опкоды DWM теперь видны
  (VS: defi/mov/…, PS: def/dcl/texld/mov…, 0x2048-подобные параметры), но
  `stats: pixels=0 tris=0` сохраняется — интерпретатор на реальных байткодах
  DWM ещё не отрабатывает (нужна отладка разбора токенов/регистров на
  настоящем шейдере).  Composition=0, Basic восстановлен; ноутбук периодически
  пропадал из сети после тестов Aero (возможен сбой/перезагрузка при
  композиции).
- **preview.98 (Flip Present РАБОТАЕТ)**: `tools/flip_test.c` доработан:
  `D3DKMTSetVidPnSourceOwner(EXCLUSIVE)` перед SetDisplayMode, валидные
  `ScanLineOrdering=1`, `DisplayOrientation=1`, `Flags.CreateResource=1` →
  `SetDisplayMode nt=0x0`.  `Present(Flip flags=0x4)` доходит до
  `DxgkDdiPresent`, но приходит **без DMA-буфера** (`present-dmasize=0`,
  `present-pk=0`) — наш KMD требовал пакет и возвращал
  `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER (0xC01E0001)` (dxgi схлопывает
  в E_FAIL).  Исправлено: при `Flags.Flip` и `pk==NULL||dmasize==0` — сразу
  `STATUS_SUCCESS` (sticky `flip-nodma`), флип дальше делает
  `DxgkDdiSetVidPnSourceAddress` на VSync (sticky `setaddr-flip-cnt`).
  Также поднят `GMA900_STICKY_MAX` 48→128 (старые sticky-записи не
  помещались и новые молча терялись!).  Результат: **`Present(Flip
  flags=0x4) nt=0x00000000`**, `setaddr-flip-cnt=0x1`; `flags=0x104`
  (RestrictVidPnSource из user-mode) → 0xC000000D.
  Пробный DWM (Composition=1, рестарт uxsms): **`DwmIsCompositionEnabled=1`**,
  `gma900umd.log` всего 6 КБ: **9× `Present flags=0x4 flipInt=1 ...
  hr=0x0`**, `SetDisplayMode hr=0x0`, `CreateDevice=1 / DestroyDevice=0`
  (цикл уничтожения устройства пропал!), DDI stub=0.
  После теста Basic возвращён: Composition=0 (HKLM+HKU), uxsms restart,
  `DwmIsCompositionEnabled=0`.
- **preview.95 (сырой D3DKMT flip-тест)**: `tools/flip_test.c` (локальные
  структуры WDK x86: D3DKMT_CREATEDEVICE/CREATECONTEXT/CREATEALLOCATION/
  SETDISPLAYMODE/PRESENT; приватные данные 'UMLA' 1280×800 fmt=21) через
  ACER-раннер.  Результат: `OpenAdapterFromHdc nt=0`, `CreateDevice nt=0`,
  **`CreateContext(EngineAffinity=0) nt=0`**, при `EngineAffinity=1` →
  `0xC000000D (STATUS_INVALID_PARAMETER)` — т.е. `EngineAffinity=1` в
  `D3DDDICB_CREATECONTEXT` ставить НЕЛЬЗЯ (текущий 0 верен);
  `CreateAllocation[0/1] nt=0` (hAlloc=400000c0/40000100, hRes=0);
  **`D3DKMTSetDisplayMode nt=0xC000000D`**, **`D3DKMTPresent(Flip,
  Flags=0x104) nt=0xC000000D`** — отказ на валидации параметров в dxgkrnl
  ещё до DDI (в Gma900Sticky нет `present-flip-cnt`/`setaddr-flip-cnt`).
  В KMD добавлены sticky-счётчики `present-flip-cnt` (DxgkDdiPresent с
  Flags.Flip), `setaddr-flip-cnt` (SetVidPnSourceAddress с
  FlipImmediate|FlipOnNextVSync), `src-arg-flags`; `DxgkDdiSetVidPnSourceAddress`
  uses in-memory sticky (safe at DIRQL).
  d3d9_test / d3d10l9_test после preview.95 зелёные.  Экран — Basic
  (DWM Composition=0).
- **preview.94 (Flip-present)**: KMD: `DRIVERCAPS.MaxQueuedFlipOnVSync = 2`
  (+0x30), `FlipCaps = 0x0B` (FlipOnVSyncWithNoWait|FlipOnVSyncMmIo|
  FlipImmediateMmIo); в `DxgkDdiPresent` для `Flags.Flip (0x4)` теперь тоже
  выдаётся patch-location на DXGK_PRESENT_SOURCE_INDEX (1) (было 0 записей);
  sticky `present-ret`/`patch-ret`/`submit-ret`.  UMD: лог `Present
  flags=0x%x flipInt=%u srcAlloc=%x dstAlloc=%x hr=0x%lx`; **реализован
  pfnTexBlt** (LockCb src/dst + копирование SrcRect→DstPoint с учётом Pitch
  и bpp по формату; bpp: L8/A8=1, 16-бит=2, иначе 4) — **DDI stub вызовов
  в логе 0**.
  Итог прогона DWM на железе (Composition=1, uxsms restart, dwm_enable):
  `Present flags=0x4 flipInt=1 dstAlloc=0 hr=0x80004005` **1022 раза**,
  CreateDevice=1024/DestroyDevice=1023 (цикл продолжается — DWM всё ещё
  сносит устройство после неудачного Flip-present).  KMD sticky последние:
  present-ret=0x0, patch-ret=0x0, submit-ret=0x0, patchlist-n=2,
  present-flags=0x1, src-arg-addr=0x0; exec-oob отсутствует.
  Экран после теста возвращён в Basic: Composition=0 в HKLM и HKU, uxsms
  stop/start, DwmIsCompositionEnabled=0.  Замечание: VNC-хост `windows7`
  (172.18.0.11) — это НЕ тестовый ноутбук (<laptop-ip>), на нём другой
  пользователь Docker.
- **preview.93 (DWM дошёл до Present)**: добавлено логирование UMD с hr и
  аргументами (CreateResource flags/vidpn/surfcount, SetDisplayMode
  hRes/hAlloc/hr, Present hr src/dst alloc, FAILED-строки в Lock/Unlock/
  CreateResource/OpenResource/Present/Blt/Clear/GetQueryData/CreateQuery,
  stub-функции логируют ненулевой hr).  KMD: `DescribeAllocation` теперь
  RefreshRate 60/1 (было 0/0), `SetDisplayPrivateDriverFormat` →
  STATUS_SUCCESS, `CreateAllocation` Alignment=4096 + Gma900Sticky записи
  alloc1280x800-*/alloc-last-*.
  Результат на ноутбуке: **`SetDisplayMode hr=0x0`** (стало проходить),
  `DwmIsCompositionEnabled = 1` после рестарта uxsms (композиция
  ВКЛЮЧАЕТСЯ).  DWM создаёт устройство, три RT 1280×800 (fmt 21, usage 1,
  flags 0x10081), рисует (DrawPrimitive, DrawIndexedPrimitive, Blt,
  SetShader/SetTexture, CreateResource текстур, Clear), Flush, Present —
  но **`Present hr=0x80004005 (E_FAIL)` от pfnPresentCb** — после чего
  `DeletePixelShader ×3 → DestroyDevice` и цикл `CreateDevice → … →
  DestroyDevice` повторяется (логи 923 КБ–13 МБ).  Стубы: только
  `pfnTexBlt` (сотни вызовов).  KMD-милстоуны за прогон: present=857,
  patch=4743, submit=5168, dpc=12113, control-interrupt=2585; sticky
  present-flags=0x1 (Blt), patchlist-n=2, exec-oob отсутствует.
  Registry DWM Composition переставлено в 0 (загрузка в Basic, пока Present
  не починен).
- **preview.92 (FL 9_1 ДОСТИГНУТ)**: по разбору d3d10level9 (`0x1780f34a`
  сдвигает младшие 3 бита FORMATOP.Operations <<5; `0x1780f513` srgb-пары
  при SRGBREAD; маппинг `0x17864e40` — BC2/BC3 это DXT2/DXT4, не DXT3/5)
  поправлены k_format_ops: X8R8G8B8/A8R8G8B8 += VOLUMETEXTURE|CUBETEXTURE
  (0x18ed1f/0x18e11f), L8 += 0x6 (0x6007), Q8W8V8U8 += CUBETEXTURE (0x6005),
  DXT1/DXT3/DXT5 = TEXTURE|CUBETEXTURE|SRGBREAD (0x8005), добавлены DXT2 и
  DXT4 (0x8005); 23 формата (GetCaps type=4 size=460).  Callback-заглушки
  шейдеров `CreateVertexShaderDecl/Func`, `CreatePixelShader` теперь
  возвращают ненулевой ShaderHandle и S_OK (раньше E_NOTIMPL →
  0x80004001).  **`D3D10CreateDevice1(HARDWARE, FL 9_1) hr=0x0,
  FeatureLevel=0x9100`**; d3d9_test зелёный.
  Пробный DWM: uxsms restart + `tools/dwm_enable.c` (DwmEnableComposition
  ENABLE → 3 c → DISABLE): ENABLE/DISABLE возвращают S_OK, но
  `DwmIsCompositionEnabled` = 0.  В логе UMD — DWM (d3d10level9) прошёл
  CreateDevice, CreateResource (VB 96x1 fmt=100, 8x8 fmt=21 RT, VB
  640032x1, IB 120006x1, **три 1280x800 fmt=21**), CreateVertexShaderDecl/
  Func ×38, CreatePixelShader ×40, SetRenderTarget/SetDepthStencil/
  SetViewport/SetScissorRect/SetZRange ×38–40, SetDisplayMode ×11,
  DrawPrimitive ×3 (первые вызовы), Blt ×3, `DDI stub pfnTexBlt` ×2,
  SetTexture/SetVertexShaderDecl/SetVertexShaderConst/SetPixelShaderConst ×3,
  Flush ×3, DestroyResource ×40; затем DestroyDevice — и так ~10+ циклов
  create/destroy (DWM перезапускает устройство). OpenResource не вызывался.
  Нужна программная 2D-растеризация DrawPrimitive* (пока stub возвращает S_OK
  без рисования) — это следующий шаг Stage 3.
- **preview.91**: в FORMATOP добавлены 10 форматов, соответствующих
  DXGI-id из 3-го списка требований FL9_1 (A8B8G8R8=32, X8B8G8R8=33,
  Q8W8V8U8=63, V8U8=60, V16U16=64, A32B32G32R32F=116, R32F=114, G32R32F=115,
  A16B16G16R16F=113, R16F=111; всего 21 формат, GetCaps type=4 size=420).
  `D3D10CreateDevice1(HARDWARE, FL 9_1)` — всё ещё `0x80004002
  (E_NOINTERFACE)`; d3d9_test зелёный (CreateDeviceEx/Clear/PresentEx S_OK,
  done 20 presents). 3-й список требований (id — DXGI формат:
  0x57/0x58/0x5b/0x5d = B8G8R8A8/X8R8X8 UNORM/SRGB, 0x1c/0x1d = R8G8B8A8
  UNORM/SRGB, 0x1f = R8G8B8A8_SNORM, 0x3d = R8_UNORM, 0x47/0x48/0x4a/0x4b/
  0x4d/0x4e = BC1/BC2/BC3 UNORM/SRGB, 0x33 = R8G8_SNORM, 0x25 = R16G16_SNORM,
  0x2d = D24S8, 0x37 = D16, 0x2 = R32G32B32A32_FLOAT, 0x6 = R32G32B32_FLOAT)
  проверяется по rb-дереву format-записей `caps+0x134` (строится функцией
  0x1782489e из входной таблицы 12-байтных записей {kind,value,flags};
  lookup 0x1781497b; сравнение [node+0x10] & mask).  Как эта таблица
  выводится из FORMATOP (и какой смысл у масок вроде 0x10af3e0) — пока не
  разобрано; это единственный оставшийся блокер FL9_1.
- **preview.90b (разбор d3d10level9.dll)**: `d3d10level9.dll` (System32,
  489 984 байт, ImageBase 0x17800000) сам грузит наш UMD (`LoadLibrary` +
  `GetProcAddress("OpenAdapter")`, строка "UMD DLL %S didn't export
  OpenAdapter") и вызывает `GetCaps 13,3,4,6,7`. `E_NOINTERFACE` идёт из
  `0x1780faf7`: функция выбора FL `0x1780c932` вызывает проверку требований
  `0x17822b31(caps, &req_FL)` (для FL 9_1 — `0x17864be0`), при false →
  `-0x10(%ebp)=0` → E_NOINTERFACE. Таблица требований FL 9_1:
    AND-список: Caps2 0x20020000, PresentationIntervals 0x80000001,
    PrimitiveMiscCaps 0x80, ShadeCaps 0x84208, TextureFilterCaps 0x03000300,
    TextureCaps 0x4805 (CUBEMAP|MIPMAP|ALPHA|PERSPECTIVE),
    TextureAddressCaps 0x17, TextureOpCaps 0xF, SrcBlendCaps 0x2B3,
    DestBlendCaps 0x3B, StretchRectFilterCaps 0x03000300, ZCmpCaps 0x88,
    RasterCaps 0x06000000 (SLOPESCALEDEPTHBIAS|DEPTHBIAS),
    StencilCaps 0x100 (TWOSIDED);
    GE-список: MaxTextureWidth/Height ≥ 0x800, NumSimultaneousRTs ≥ 1,
    MaxSimultaneousTextures ≥ 8, MaxTextureBlendStages ≥ 8,
    PixelShaderVersion ≥ 0xffff0200, MaxPrimitiveCount ≥ 0xffff,
    MaxVertexIndex ≥ 0xfffe, MaxVolumeExtent ≥ 0x100, MaxAnisotropy ≥ 2;
    FLOAT: MaxVertexW ≥ 0;
    [caps+0x130] & 0x100 — в этот dword пишется битмап типов query
    (1 << QueryType), т.е. нужен D3DQUERYTYPE_EVENT (8) ✓;
    доп.проверка 0x17822a3f: (TextureCaps.bit1 POW2 == bit8 NONPOW2CONDITIONAL)
    и MaxTextureRepeat==0 или ≥0x80;
    3-й список (0x17864a78, 20 записей {id,mask,flag}): id 0x57,0x58,0x5b,0x5d,
    0x1c,0x1d,0x1f,0x3d,0x47,0x48,0x4a,0x4b,0x4d,0x4e,0x33,0x25,0x2d,0x37,
    0x2,0x6 с масками (0x10af3e0, 0x2f3e0, 0x213a0, 0x213e0, 0x21320, 0x10020,
    0x21120, 0x2, ...) — проверяется через lookup 0x1781497b в дереве
    форматов `caps+0x134` (rb-tree, ключ [node+0xc] == id) — **тут, похоже,
    и остаётся отказ** (наши форматы / их маппинг).
  Внесено и подтверждено логом `caps13: raster=07000011 stencil=1ff tex=4947
  vol=256 aniso=2 prim=22cf2 dev2=11`: RasterCaps += 0x06000000,
  StencilCaps 0x1FF, TextureCaps += CUBEMAP|MIPMAP, MaxVolumeExtent=256,
  MaxAnisotropy=2. D3D10CreateDevice1(HARDWARE, 9_1) всё ещё
  hr=0x80004002; d3d9_test зелёный.
- **preview.90 (Stage 3, D3D10 FL 9_1 / d3d10level9)**: в UMD добавлены
  `D3DDDICAPS_GETD3DQUERYCOUNT/DATA` (1 -> `D3DQUERYTYPE_EVENT = 8`) и
  реальные `CreateQuery/DestroyQuery/IssueQuery/GetQueryData` (EVENT всегда
  signaled); в `D3DCAPS2` добавлен `CANSHARERESOURCE (0x80000000)`.
  `tools/d3d10l9_test.c` (d3d10_1.dll D3D10CreateDevice1 HARDWARE, FL 9_1):
  **hr=0x80004002 (E_NOINTERFACE)**, `dev=NULL`; WARP FL9_1 — 0x80070057.
  Лог UMD при этом: OpenAdapter -> `GetCaps 13,3,4,6,7` (6 теперь =1,
  7 = EVENT) -> CloseAdapter, без CreateDevice — тот же паттерн, что у dwm.
  Добавлены форматы FL9.1 в FORMATOP (A8=28, L8=50, A8L8=51, DXT1/3/5;
  теперь 11 форматов, GetCaps type=4 size=220) — не помогло, всё ещё
  E_NOINTERFACE. `d3d10level9.dll` на Win7 присутствует (System32).
  d3d9_test после изменений по-прежнему зелёный (CreateDeviceEx/Clear/
  PresentEx S_OK, done 20 presents).
- **preview.88 (Stage 3, VSync IRQ проверен)**: `Gma900Regs` дополнен
  `IMR/IER/IIR/PIPESTAT` и счётчиками `ctrl-irq-on/off` (device->CtrlIrqOn/Off).
  `tools/vsync_test.c` (D3DKMTWaitForVerticalBlankEvent ×10): **10/10 ok**,
  интервалы 15–16 мс (первый 46), суммарно **202 мс** (~60 Гц), `vsync=` вырос
  с 0 до **10**, `ctrl-irq-on/off` 3→13. Прерывание работает — `d3d9_test.exe`
  его просто не использовал (в конце теста IMR=0xffffffff/IER=0/IIR=0/PIPESTAT=0x202).
  `tools/dwm_state.c` — печатает DwmIsCompositionEnabled (через dwmapi).
- **preview.89 (пробный DWM/UxSms)**: в реестр прописаны Composition=1,
  CompositionPolicy=2, UseMachineCheck=0, Animations=0 (HKU\SID acer\...\DWM
  и HKLM\SOFTWARE\Microsoft\Windows\DWM). Последовательность
  stop/start uxsms + watchdog (stop+start в конце): uxsms перезапускается,
  dwm.exe (session 1) жив, **DwmIsCompositionEnabled = 0** (композиция не
  включилась; Basic). В логе UMD за время попытки: dwm открывает адаптер
  (OpenAdapter), `GetCaps 13,3,4,6,7`, затем CloseAdapter — до CreateDevice не
  доходит; DDI stub'ов / CreateResource / DrawPrimitive / Present от dwm нет.
  В Application Event Log ошибок dwm.exe/milcore нет. Watchdog вернул рабочий
  стол (Basic). Дальше: выяснить, почему DWM не создаёт D3D9Ex-устройство
  (DwmIsCompositionEnabled=0) — возможно нужен WDDM-1.1 признак/иное условие.
- **v0.1.0 ОПУБЛИКОВАН**: GitHub Release → https://github.com/bbwkk/intel-driver-gma900/releases/tag/v0.1.0 (prerelease, tag v0.1.0 = commit 81c13d4), ассеты: gma900-wddm-v0.1.0-win7-x86.zip (183 997 байт, sha256 9325ddef1c27cae8dcad3f0412f25ba6c87777b93b0da2e7fb81839902e656c3) и SHA256SUMS (769 байт). `gh` на хосте агента не установлен — релиз создан через GitHub REST API (POST /releases + upload assets) на Python urllib с PAT пользователя.
- **v0.1.0 финал**: install.bat/uninstall.bat переписаны (без Stage 1/code 10
  и без collect-logs/gma900-bind; signed: cert+testsigning+pnputil -i -a,
  unsigned: инструкция Device Manager + devmgmt.msc; uninstall удаляет
  System32\gma900umd.dll и называет Standard VGA Graphics Adapter);
  INF-шапка обновлена (0.1.0, gma900umd.dll, DEV_2782, DriverVer
  12/18/2026,8.15.1.0), QEMU ID (1B36:0005, 1234:1111) остаются в dev-INF и
  вырезаются в `package_release.sh`; package_release.sh пишет `dist/SHA256SUMS`
  (sha256 файлов + zip: 183 997 байт). README: бейдж Release на полный URL,
  ссылка на README.ru.md, колонка Status у PCI ID, объединены пункты про 3D.
  Тег `v0.1.0` (аннотированный) создан и запушен; `gh` на хосте нет —
  GitHub Release выложить вручную командой или через веб.
- **v0.1.0 (подготовка релиза, 1f72735)**: VERSION=0.1.0, INF DriverVer
  12/17/2026,8.15.1.0; INF: gma900umd.dll → System32 (`Gma900.Sys32 = 11`),
  AddReg `UserModeDriverName="gma900umd.dll"`, `InstalledDisplayDrivers=
  "gma900umd"`; добавлен PCI ID 8086:2782 (core/pci.h/.c + INF + тест = 4);
  provider BBWK-GMA900. Логирование opt-in: UMD пишет лог только при наличии
  `C:\Users\Public\gma900umd.debug`; KMD дампит Gma900Trace/Milestones/
  Sticky/Regs (и поток) только при `Gma900DebugTrace != 0` в ключе службы
  (читается в DriverEntry через `gma900_read_debug_flag`). `scripts/package_release.sh`
  → `dist/gma900-wddm-v0.1.0-win7-x86.zip` (184 196 байт: INSTALL.txt, LICENSE,
  gma900-diag.exe, gma900.inf, gma900.sys 76 199, gma900umd.dll 38 400,
  install.bat, uninstall.bat). Новые: README.md (EN, переписан), README.ru.md,
  ROADMAP.md, CHANGELOG.md, docs/RELEASE_v0.1.0.md, docs/INSTALL.txt.
  **Проверено на ноутбуке (release-умолчания)**: после ребута с новым .sys
  Gma900Trace/Regs не пишутся (удалённые значения не вернулись), лог UMD не
  создаётся; `d3d9_test.exe 2` → GetDeviceCaps/CreateDeviceEx/Clear/PresentEx =
  S_OK, `done 20 presents`. С debug-триггерами (gma900umd.debug +
  Gma900DebugTrace=1 + ребут) лог и Gma900Regs снова появляются. `pnputil -a`
  неподписанный пакет отклоняет (нет Authenticode-каталога) — установка
  «Have Disk» из Диспетчера устройств; подписанная тестовая сборка — pnputil.
  Тег v0.1.0 и GitHub Release НЕ создавались (ждём команды пользователя).
- **preview.87 РЕЗУЛЬТАТ (подтверждено на ноутбуке, запуск в Session 1 от
  ACER через s1_run.cmd)**: `d3d9_test.exe 2` -> `GetDeviceCaps hr=0`
  (PS=0xffff0200 VS=0xfffe0200 MaxTex=2048x2048), `CheckDeviceType hr=0`,
  `CreateDeviceEx hr=0`, `Clear hr=0`, `PresentEx hr=0`, **`done 20 presents`**
  без краша. В `gma900umd.log`: CreateResource (backbuffer 624x442 fmt=22
  usage=1 + vertex/index buffers), SetViewport/SetRange/SetScissorRect/
  SetRenderState/SetPixelShaderConst/SetTextureStageState, `stub pfnSetClipPlane`
  (теперь не NULL), SetRenderTarget/SetDepthStencil, Clear/Flush/Present,
  DestroyResource, DestroyDevice. KMD-милстоуны: create-alloc=9, open-alloc=10,
  present=500, submit=511, **get-scanline=7787** (D3D9Ex активно опрашивает
  PIPEB_DSL), control-interrupt=6; **`vsync=` в Gma900Regs не растёт (1)**,
  sticky `vsync=0x1` (прерывание включено).
  **Session-1 раннер**: PS 2.0 на Win7 — нет `Get-Content -Raw` и нет `*>`;
  рабочий вариант: `[IO.File]::ReadAllText(...).Trim()` + `cmd /c $c > out 2>&1`,
  установлен в Startup ACER (`s1_runner.bat`), команды пишутся в
  `C:\Users\Public\s1_run.cmd` (через `> s1_run.cmd echo <cmd>`), результат —
  `s1_out.txt`/`s1_done`, d3d9_test дублирует в `d3d9test.txt`.
  `ProviderName` в реестре обновлён на `BBWK-GMA900`; `gma900.sys` 74 929 байт
  (preview.87, курсор I-beam + CompanyName).
- **preview.87 (Stage 3A, десятый шаг — заполнены все 121 слота
  D3DDDI_DEVICEFUNCS)**: `umd/gen_stubs.py` генерирует `umd/umd_stubs_gen.h`
  (точные stdcall-сигнатуры из WDK d3dumddi.h, `umd_fill_stubs()`), CreateDevice
  вызывает `umd_fill_stubs()` до переопределения реальных функций; stub'ы
  пишут `DDI stub <name>` (не более 2 раз) в лог. + `D3DDDICAPS_GETD3DQUERYDATA`
  (7): DataSize==0 → S_OK. Курсор (KMD): Monochrome AND=1/XOR=1 → чёрный +
  1-пиксельный белый контур вокруг; CompanyName "BBWK-GMA900" в version.rc
  ядра и UMD (новый `$BUILD/umd/version.rc`), `ProviderString="BBWK-GMA900"`.
  **Раннер Session 1 (Startup\s1_runner.bat) был на PS 2.0, где нет
  `Get-Content -Raw`** → `$c` пустой, команда не запускалась (s1_out 0 байт,
  s1_done ok). Исправленный (PS2: `[IO.File]::ReadAllText(...).Trim()`)
  положен в Startup ACER + ребут.
- **preview.86 (Stage 3A, девятый шаг)**: PrimitiveMiscCaps = **0x00022CF2**
  (литерал 0x2000, который проверяет d3d9 0x7541bf71, + 0x20000, без 0x4).
  ВАЖНО: `C:\Users\Public\s1_run.cmd`-раннер (session.bat на десктопе acer)
  запускает команды **от SYSTEM в Session 1** (`whoami` = nt authority\system,
  `USERNAME=ACER-PC$`), поэтому в нём Direct3DCreate9Ex = 0x8876086A даже с
  preview.85 (проверено) — для проверки UMD/D3D9Ex нужен запуск от ACER
  (ручной запуск d3d9_test.exe с десктопа работал 19:10: hr=0, GetDeviceCaps
  0x8876086A, но это было ДО 0x2000). `tools/run_in_session.exe` (WTSQueryUserToken)
  по-прежнему вешает HTTP-агент 8765 (ребут через 8766 спасает).
  Diagnostic: d3d9_test печатает GetAdapterDisplayModeEx / mode counts /
  D3DKMTGetDisplayModeList; kmt_test — то же отдельно.
- **preview.85 (Stage 3A, восьмой шаг)**: в D3DCAPS9 добавлен
  `D3DPMISCCAPS_SEPARATEALPHABLEND (0x2000)` → PrimitiveMiscCaps = `0x00002CF2`
  (бит 0x4 не ставить: d3d9-валидатор 0x7541bfbf его запрещает). Причина:
  последний блокер HAL в d3d9.dll — валидатор 0x7541be9f (из CEnum::CEnum
  0x7541c98a), проверка `0x7541bf71: test [esi+0x20],0x2000; je 0x75461f5b`
  → 0 (HAL off). В `d3d9_test.c` CheckDeviceType теперь
  (HAL, X8R8G8B8 display, A8R8G8B8 backbuffer).
  После preview.84: GetAdapterDisplayModeEx hr=0 (1280x800 fmt=22 rr=60
  scanline=1 rot=1), GetAdapterModeCount(X8R8G8B8)=3, FORMATOP-проверка
  пройдена; GetDeviceCaps/CreateDeviceEx всё ещё 0x8876086A из-за 0x2000.
- **preview.84 (Stage 3A, седьмой шаг — снята блокировка HAL)**: в
  `k_format_ops` у `D3DDDIFMT_A8R8G8B8` убраны `FORMATOP_DISPLAYMODE (0x400)`
  и `FORMATOP_3DACCELERATION (0x800)` (теперь `0x0018e119`); `X8R8G8B8` остаётся
  `0x0018ed19` (0x400|0x800), R5G6B5 `0x00006d19`, D24S8/D16 `0x000000c0`.
  Причина: d3d9.dll (проверка 0x7541ba8c → 0x7545cede → 0x7545cfca, строка
  `***Driver disabled because it reported an alpha format with
  D3DFORMAT_OP_3DACCELERATION`) запрещает 0x800 (и 0x800 без 0x400) на
  альфа-форматах A8R8G8B8(21)/A1R5G5B5(25). Остальные проверки CEnum::CEnum
  наш D3DCAPS9 уже проходил.
  Диагностика preview.83 подтвердила: `D3DKMTGetDisplayModeList` в ядре
  возвращает `count=3` (1280x800/1024x768/800x600, fmt=21, rr=60, scanline=1,
  orient=1) — `vidpn.c`/`gma900.sys` трогать не нужно.
- **preview.83 (Stage 3A, шестой шаг, диагностика VidPN-режимов)**: на ноутбуке
  (preview.82) Direct3DCreate9Ex S_OK, GetAdapterIdentifier='gma900umd.dll', но
  GetDeviceCaps/CreateDeviceEx = 0x8876086A; `GetAdapterModeCount(X8R8G8B8)=0`.
  Лог UMD: GetCaps 13,3,6,34,13,3,6,34,4 → CloseAdapter (все проходят).
  d3d9.dll (ImageBase 0x75410000): LHGetDriverInfo (0x7541aa30, обёртка
  0x7541a892, вызывается из CEnum::CEnum на 0x7541a38b/0x7541a44c) после
  второго прохода вызывает `0x7541b9d2(modeListPtr, count)` (0x7541a4ae) и
  при 0 → 0x7545c8c0 → 0x7545c7fa (отказ HAL). Список режимов:
  `0x754199a2` (D3DKMTGetDisplayModeList через указатель *0x755b920c),
  фильтр в цикле 0x75419c27: `DisplayOrientation(+0x1c) == [CEnum+0xe10]`
  (0xe10 — ориентация из EnumDisplaySettingsA через 0x754197e8), конвертация
  формата 0x7541978d (A8R8G8B8(21)→X8R8G8B8(22), X8R8G8B8→себя, R5G6B5
  без изменений и т.д.), поля ширины/высоты/формата/scanline/refresh.
  **Ключевое**: в KMD-маркерах `Gma900SrcModes=1` (после последнего
  EnumVidPn — единственный режим), `Gma900EnumCalls=0xd`,
  `Gma900EnumPivotType=3`. `D3DKMTOpenAdapterFromHdc` из сессии 0 →
  0xC000000D (там нет WDDM-дисплея).
  В preview.83 добавлены диагностики в `tools/d3d9_test.c`:
  `GetAdapterDisplayModeEx`, `GetAdapterModeCount` для X8R8G8B8/A8R8G8B8/
  R5G6B5, прямой `D3DKMTOpenAdapterFromHdc`+`D3DKMTGetDisplayModeList`
  (ModeCount + первые 5 записей D3DKMT_DISPLAYMODE); `tools/kmt_test.c` —
  то же отдельным exe. Код драйвера/UMD не менялся.
- **preview.82 (Stage 3A, пятый шаг UMD)**: D3DCAPS9 добит: DevCaps=0xBBFF0
  (HWTRANSFORMANDLIGHT|CANBLTSYSTONONLOCAL), VertexProcessingCaps=0x17B,
  MaxActiveLights=8, MaxUserClipPlanes=6, MaxVertexBlendMatrices=4,
  MaxPointSize=64, MaxV/PShaderInstructionsExecuted=65535,
  NumberOfAdaptersInGroup=1, PresentationIntervals=ONE|IMMEDIATE,
  Caps2=0x60020000, Caps3=0x3A0, CursorCaps=1, ZCmpCaps/AlphaCmpCaps/
  StencilCaps=0xFF, ShadeCaps=0x84208, LineCaps=0x1F, FVFCaps=0x180008,
  DeclTypes=0x3FF, StretchRectFilterCaps=0x03000300; FORMATOP +=
  MEMBEROFGROUP_ARGB (0x80000) у X8R8G8B8/A8R8G8B8; DDRAW zeroes the whole
  buffer. d3d9_test peчатает GetAdapterModeCount(X8R8G8B8) и
  CheckDeviceType(HAL, ...).
  **Состояние до этого (preview.81, запуск пользователем)**: Direct3DCreate9Ex
  S_OK, GetAdapterIdentifier driver='gma900umd.dll', но GetDeviceCaps =
  0x8876086A (PS/VS/MaxTex=0) и CreateDeviceEx = 0x8876086A. В логе UMD
  GetCaps: 13, 3, 6, 34, затем 13, 3, 6, 34, 4 → CloseAdapter (type=4
  проходит, unsupported типов нет) — т.е. d3d9.dll бракует HAL на валидации
  D3DCAPS9, а не на форматах.
- **preview.81 (Stage 3A, четвёртый шаг UMD)**: `D3DDDICAPS_GETFORMATDATA` теперь
  копирует **весь массив** 5 `FORMATOP` (pInfo == NULL, DataSize=100 — WDK 7.1),
  к цветным форматам добавлены `FORMATOP_3DACCELERATION (0x800)` и
  `FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET (0x100)`; `GETGAMMARAMPCAPS (34)`
  → `DDIGAMMACAPS{0}` + S_OK. `d3d9_test.c`: реальное видимое окно STATIC
  + PeekMessage, вывод дублируется в `C:\Users\Public\d3d9test.txt`.
  До этого (preview.80, запуск пользователем в Session 1): `Direct3DCreate9Ex`
  **S_OK**, `GetAdapterIdentifier` = `gma900umd.dll`; `GetDeviceCaps` давал
  0x8876086A из-за GETFORMATDATA→E_INVALIDARG и отсутствия 3DACCELERATION,
  `CreateDeviceEx` 0x8876086C (GetDesktopWindow вместо окна).
- **preview.80 (Stage 3A, третий шаг UMD)**: D3DDDICAPS_GETFORMATCOUNT/DATA
  (5 форматов: X8R8G8B8, A8R8G8B8, R5G6B5, D24S8, D16 с FORMATOP_*),
  полный D3DCAPS9 (DevCaps/DevCaps2/PrimitiveMiscCaps/RasterCaps/
  Src+DestBlendCaps/TextureCaps/Filter/Address/OpCaps, VS 0xFFFE0200,
  PS 0xFFFF0200, PS20/VS20Caps), hRTDevice сохраняется до перезаписи
  hDevice и передаётся во ВСЕ runtime-callback'и, лог в
  `C:\Users\Public\gma900umd.log` + OutputDebugStringA; KMD
  DxgkDdiQueryAdapterInfo отвечает на DXGKQAITYPE_UMDRIVERPRIVATE (0).
  На ноутбуке UserModeDriverName = одна строка `gma900umd.dll` +
  InstalledDisplayDrivers=`gma900umd`. **ПОСЛЕ ЗАГРУЗКИ dxgkrnl РЕАЛЬНО
  ГРУЗИТ UMD**: в логе `gma900umd.dll loaded`, `OpenAdapter called`
  (interface=9 version=2003), `GetCaps type=13` (D3DCAPS9), `type=3`
  (GETFORMATCOUNT), `type=4` (GETFORMATDATA), CloseAdapter. **Сессия**:
  dsh_agent живёт в Session 0 — там Direct3DCreate9Ex всегда 0x8876086A;
  `tools/run_in_session.exe <sess> "<cmd>"` (WTSQueryUserToken +
  CreateProcessAsUser) роняет/подвешивает HTTP-агент после вызова (нужно
  доработать/перезагружать). acer залогинен в console Session 1 (автологин).
  Тест `d3d9_test.exe` в Session 1 ещё не прогнан успешно (schtasks /ru
  ACER /it даёт "Вход в систему не произведен", run_in_session подвешивает
  агента); новых minidump'ов нет.
- **preview.79 (Stage 3A, второй шаг UMD)**: в `gma900umd.c` — реальные
  CreateResource/OpenResource/DestroyResource через `pfnAllocateCb`/
  `pfnDeallocateCb` (приватные данные 'UMLA', SegmentId по умолчанию —
  сист. память выделяет dxgkrnl; KMD видит `GMA900_UMD_ALLOC_PRIV`),
  Lock/Unlock через `pfnLockCb`/`pfnUnlockCb`, Present через `pfnPresentCb`
  (контекст создаётся в CreateDevice через `pfnCreateContextCb`),
  GetPitch, SetRenderTarget, SetDisplayMode (`pfnSetDisplayModeCb`),
  программные Clear/ColorFill/Blt (32bpp через залоченные буферы).
  `tools/d3d9_test.c` — Direct3DCreate9Ex+CreateDeviceEx+Clear+PresentEx.
  **Регистрация UMD**: `UserModeDriverName` (class key 0000) выставлен в
  REG_MULTI_SZ `gma900umd.dll\0cdd.dll` (через reg add; в INF пока cdd.dll).
  После перезагрузки: рабочий стол жив (1280×800; `control-interrupt=6`,
  `vsync=2` — ОС теперь дёргает VSync-путь, но счётчик не растёт), НО
  `Direct3DCreate9Ex` вернул **0x8876086A (D3DERR_NOTAVAILABLE)**, а
  `gma900umd.log` после запуска теста не создан — **dxgkrnl наш UMD не
  загружает** (OpenAdapter от ОС не вызывался). Причина неизвестна; копать
  dxgkrnl (UserModeDriverName/загрузка UMD) в следующем шаге.
- **preview.78 (Stage 3A, UMD bring-up)**: собственный
  32-bit D3D9Ex UMD `umd/gma900umd.c` -> `gma900umd.dll` (сборка в
  build_and_test.sh через `-idirafter .toolchain/umdinc`, там же лежат
  извлечённые WDK-заголовки `d3dumddi.h d3dukmdt.h d3dkmddi.h d3dkmthk.h
  d3d9types.h d3d9caps.h dxgiddi.h`; d3dumddi.h требует include d3d9types.h
  и D3D_UMD_INTERFACE_VERSION=0x2003 по умолчанию). Экспорт `OpenAdapter`
  недекорированный (проверено objdump -p). Реализовано (скелет):
  OpenAdapter/CloseAdapter/GetCaps (GETD3D9CAPS/format/query/DDRAW),
  CreateDevice (заполняет D3DDDI_DEVICEFUNCS: state/draw/resource/clear/
  present/flush/lock..., все пишут первую тройку вызовов в
  `C:\Windows\Temp\gma900umd.log`), DestroyDevice. CreateResource/
  OpenResource/Lock/GetInfo/шейдеры пока E_NOTIMPL — софтверный растеризатор
  следующий шаг. `ums_smoke.exe` (tools/umd_smoke.c) проверяет
  LoadLibrary+GetProcAddress+OpenAdapter+GetCaps+CreateDevice на ноутбуке —
  прошло. INF: gma900umd.dll добавлен в SourceDisksFiles/CopyFiles, НО
  `UserModeDriverName` пока = cdd.dll (Stage 1 не ломаем; переключать на
  UMD надо отдельным шагом после рендера). Ноутбук работает на .sys preview.77
  (код .78 по ядру не менялся).
- **preview.77**: страховка ISR (W1C всех статусов PIPESTAT +
  IIR + posting read даже вне VBlank; return TRUE), ControlInterrupt через
  DxgkCbSynchronizeExecution и сброс старого IIR перед размаской,
  `device->IrqCount`; `GMA900_UMD_ALLOC_PRIV` ('UMLA': Width/Height/Pitch/
  Format/Usage) в CreateAllocation (type=5), `DxgkDdiRender` (копия pCommand
  в DMA-буфер + перенос patch-list), Present `Flags.Flip (0x4)` → DSPxADDR,
  FlipCaps.FlipOnVsyncMmIo (DRIVERCAPS+0x34 = 2). После загрузки: рабочий стол
  1280×800 стабилен, `vsync=0` (ОС всё ещё не запрашивает VSync).
- **preview.76**: `GetScanLine` (PIPEB_DSL), аппаратный VSync
  (ControlInterrupt/DxgkDdiInterruptRoutine, CRTC_VSYNC notify), маскирование
  IRQ в hw_start/hw_stop, трейс-поток раз в 5 с и только при изменениях;
  CommitVidPn: PFIT только если отличается, паузы через KeDelayExecutionThread.
  После загрузки: режим сохранился 1280×800 (`PIPESRC_B=04ff031f`, `PFIT_CTL=8`,
  `DSPBSTRIDE=1400`); **`vsync=0`**, в milestone нет `control-interrupt` /
  `get-scanline` — ОС (базовый GDI-стол, без DWM/Aero) пока не запрашивает
  VSync/сканлайн; реализация готова к моменту, когда запросит (Aero/D3D).
- **preview.74**: очередь pending — SPSC-кольцо (head/tail),
  subrect'ы Blt пересекаются с DstRect и сортируются по Y-полосам/внутри полосы
  по X; sfence после WC-записей; курсор: таблица monochrome AND/XOR, mfence,
  arming-write CURxBASE и при выключении; memmove reverse — с последнего DWORD;
  **режимы**: Enum отдаёт 3 source/target режима (1280x800, 1024x768, 800x600),
  CommitVidPn читает pinned source mode → PIPESRC_B = ((w-1)<<16)|(h-1),
  PFIT_CONTROL=0 для родного 1280x800 / saved (0x80002668) для масштабируемых;
  hw_start сохраняет panel 1280x800 (htotal 1408, vtotal 816) и PFIT.
  Sticky: `panel-wh=0x5000320 panel-total=0x5800330 pfit-bios=0x80002668
  enum-modes=0x3500320 commit-wh=0x4000300 commit-pfit=0x80002668`
  (ОС после загрузки закоммитила 1024x768; 1280x800 доступен в списке режимов).
- **preview.73**: быстрые rep-копии, аппаратный курсор, снимок pipe B/PFIT/LVDS. **Картинка есть**; режим 1024×768 скейлится PFIT'ом из
  родного 1280×800 (HTOTAL_B/VTOTAL_B = 1280×800; PIPESRC_B = 1024×768;
  PFIT_ENABLE=1) — родной режим включается заменой PIPESRC/плоскости без
  трогания DPLL/LVDS.
- **preview.69**: диагностика (allocs/maps); preview.67 —
  защита pDstSubRects, дамп `parg`/`alist`, окно BAR2 32 MiB, `Visible` байтом,
  `Flags` на +0x11C. Чёрный экран = shadow не мапится (см. §3 п.38).
- **preview.66**: sticky-диагностика + снимок регистров дисплея; BSOD при
  Present (см. §4); миндампа нет.
- **preview.65**: Stage 1.5 — реальный вывод пикселей.
  GTT (BAR3) + stolen-резерв 8 MiB, `BuildPagingBuffer` MAP/UNMAP,
  Present-пакет → `DxgkDdiPatch` (blit через GMADR/WC), программирование
  `DSPxCNTR/STRIDE/SIZE/BASE` + `VGACNTRL.bit31`, милстоуны DDI.
  Трейс: `Gma900Trace` + `Gma900Milestones` (REG_SZ в ключе gma900, поток
  раз в 1 с) и минидамп через `DxgkDdiCollectDbgInfo`
  (текст `#N S/V name=0x... irql=...`). Маркеры Gma900Stage/Gma900Hxx в hot
  DDI больше не обновляются.
- Предыдущий результат (preview.61): BSOD `0x116`, Arg2 = gma900+0x3810 =
  DxgkDdiCollectDbgInfo; причина — незавершённые fence (см. §3).
- Последний «живой» прогресс (preview.58): дошли до **`DxgkDdiPresent`** —
  ОС вызывает его в петле; после `OpenAllocation` был `BuildPagingBuffer`
  (`MAP_APERTURE_SEGMENT=5`), `DescribeAllocation`, `SetVidPnSourceAddress`,
  `SetVidPnSourceVisibility`, затем `Present`.
- Следующий шаг — **preview.62** (план в §5): убрать реестр из горячих DDI,
  кольцевой трейс в NonPagedPool + `CollectDbgInfo`, fence-цепочка
  (`SynchronizeExecution` → `NotifyInterrupt` + `QueueDpc`, `DpcRoutine` →
  `NotifyDpc`), `PreemptCommand`, `CreateContext`, `QueryAdapterInfo`,
  `BuildPagingBuffer`/`Present` = MI_NOOP + сдвиг `pDmaBuffer`.

---

## 2. Verified Facts

### 2.1 WDK 7.1 x86 — раскладки (проверено на живой системе/маркерах)

`DRIVER_INITIALIZATION_DATA` (из `wddm_compat.h`, 193 поля, сверено с
`_dispmprt.h` WDK 7.1): `Version = 0x2005` (WIN7). Копия DDI-таблицы в
`hDevExt` лежит с **+0x1F8** (QueryAdapterInfo = 0x44 → `hDevExt+0x23C`;
check `6BF56` в dxgkrnl); слоты далее: CreateDevice `0x240`, …, CommitVidPn
`0x2A0`, … (0x1F8 + смещение поля в DRIVER_INITIALIZATION_DATA).

`DXGKRNL_INTERFACE` — 0x60 байт; поля (x86):
`Size 0x00, Version 0x04, DeviceHandle 0x08, EvalAcpi 0x0C, GetDeviceInformation
0x10, IndicateChildStatus 0x14, MapMemory 0x18, QueueDpc 0x1C, QueryServices
0x20, ReadDeviceSpace 0x24, SynchronizeExecution 0x28, UnmapMemory 0x2C,
WriteDeviceSpace 0x30, IsDevicePresent 0x34, GetHandleData 0x38,
GetHandleParent 0x3C, EnumHandleChildren 0x40, NotifyInterrupt 0x44,
NotifyDpc 0x48, QueryVidPnInterface 0x4C, QueryMonitorInterface 0x50,
GetCaptureAddress 0x54, LogEtwEvent 0x58, ExcludeAdapterAccess 0x5C`.
**Указатель dxgkrnl на эту структуру после StartDevice становится невалидным**
→ драйвер копирует её в `GMA900_DEVICE` (preview.44).

Прочие аргументы DDI (x86):
- `DXGKARG_ISSUPPORTEDVIDPN`: hDesiredVidPn 0x00, IsVidPnSupported (BOOLEAN) 0x04.
- `DXGKARG_ENUMVIDPNCOFUNCMODALITY`: hConstrainingVidPn 0x00, EnumPivotType
  0x04 (1=VIDPNSOURCE, 2=VIDPNTARGET, 3=SCALING, 4=ROTATION, 5=NOPIVOT),
  EnumPivot.VidPnSourceId 0x08, VidPnTargetId 0x0C.
- `DXGKARG_CREATEDEVICE`: hDevice 0x00 (in/out; **возвращаем hAdapter**),
  union 0x04: в WDDM 1.0/1.1 это **`DXGK_DEVICEINFO* pInfo`** (указатель!),
  не Flags — наблюдалось `0x8f0de130`. `DXGK_DEVICEINFO` = 24 байта:
  `DmaBufferSize, DmaBufferSegmentSet, DmaBufferPrivateDataSize,
  AllocationListSize, PatchLocationListSize, Flags` (все 4-байтовые).
  Нулевые размеры → устройство уничтожается сразу после CreateDevice.
- `DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA`: Type 0x00, pCreate*Data 0x04,
  pAllocationPrivateDriverData 0x08, AllocationPrivateDriverDataSize 0x0C,
  pResourcePrivateDriverData 0x10, ResourcePrivateDriverDataSize 0x14.
  Типы: 1=SHAREDPRIMARYSURFACE, 2=SHADOWSURFACE, 3=STAGINGSURFACE, 4=GDISURFACE.
  **Оба размера == 0 → dxgkrnl (FUN_00039888) возвращает 0xC000000D**.
  Второй вызов приходит с уже выделенным буфером.
- `DXGKARG_CREATEALLOCATION`: pPrivateDriverData 0x00, PrivateDriverDataSize
  0x04, NumAllocations 0x08, pAllocationInfo 0x0C, hResource 0x10, Flags 0x14.
- `DXGK_ALLOCATIONINFO` (sizeof **0x3C**): pPrivateDriverData 0x00, size 0x04,
  Alignment 0x08, Size 0x0C, PitchAlignedSize 0x10, HintedBank 0x14,
  PreferredSegment 0x18, SupportedReadSegmentSet 0x1C,
  SupportedWriteSegmentSet 0x20, EvictionSegmentSet 0x24,
  MaximumRenamingListLength 0x28, hAllocation 0x2C, Flags 0x30,
  pAllocationUsageHint 0x34, AllocationPriority 0x38.
  **Сегменты 1-based**: `pSegmentDescriptor[0]` = SegmentId 1; бит 0 маски =
  сегмент 1; `PreferredSegment.SegmentId0 = 1` (0 = «не указан»).
- `DXGKARG_OPENALLOCATION`: NumAllocations 0x00, pOpenAllocation 0x04,
  pPrivateDriverData 0x08, PrivateDriverSize 0x0C, Flags 0x10.
  `DXGK_OPENALLOCATIONINFO` (0x10): hAllocation 0x00 (D3DKMT handle!),
  pPrivateDriverData 0x04, size 0x08, hDeviceSpecificAllocation (out) 0x0C.
  **hAllocation нельзя разыменовывать** — переводить через
  `DxgkCbGetHandleData({hObject, Type=DXGK_HANDLE_ALLOCATION(1), Flags=0})`.
- `DXGKARG_DESCRIBEALLOCATION`: hAllocation 0x00, Width 0x04, Height 0x08,
  Format 0x0C, MultisampleMethod 0x10 (8 байт), RefreshRate 0x18,
  PrivateDriverFormatAttribute 0x20.
- `DXGKARG_DESTROYALLOCATION`: NumAllocations 0x00, pAllocationList 0x04,
  hResource 0x08, Flags 0x0C.
- `DXGKARG_BUILDPAGINGBUFFER`: pDmaBuffer 0x00, DmaSize 0x04,
  pDmaBufferPrivateData 0x08, DmaBufferPrivateDataSize 0x0C, Operation 0x10,
  MultipassOffset 0x14, union 0x18. Операции: 0 TRANSFER, 1 FILL,
  2 DISCARD_CONTENT, 3 READ_PHYSICAL, 4 WRITE_PHYSICAL,
  5 MAP_APERTURE_SEGMENT, 6 UNMAP_APERTURE_SEGMENT, 7 SPECIAL_LOCK_TRANSFER.
  Возврат NOT_SUPPORTED → dxgmms1 bugcheck **0x10E** (subcode 0xB).
  **`pDmaBuffer` нужно сдвигать** на длину записанных команд.
- `DXGKARG_PRESENT`: pDmaBuffer 0x00, DmaSize 0x04, pDmaBufferPrivateData 0x08,
  его размер 0x0C, pAllocationList 0x10, pPatchLocationListOut 0x14,
  PatchLocationListOutSize 0x18, MultipassOffset 0x1C, Color 0x20,
  DstRect 0x24, SrcRect 0x34, SubRectCnt 0x44, pDstSubRects 0x48,
  FlipInterval 0x4C, Flags 0x50, DmaBufferSegmentId 0x54,
  DmaBufferPhysicalAddress 0x58. Возврат NOT_SUPPORTED → бесконечная петля
  `Present` и зависание на «Starting Windows».
- `DXGKARG_PATCH` (x86): hDevice/hContext 0x00, DmaBufferSegmentId 0x04,
  DmaBufferPhysicalAddress 0x08 (8), pDmaBuffer 0x10, DmaBufferSize 0x14,
  SubmissionStartOffset 0x18, SubmissionEndOffset 0x1C,
  pDmaBufferPrivateData 0x20, PrivateDataSize 0x24, PrivStart 0x28, PrivEnd 0x2C,
  pAllocationList 0x30, AllocationListSize 0x34, pPatchLocationList 0x38,
  PatchLocationListSize 0x3C, PatchLocationListSubmissionStart 0x40,
  PatchLocationListSubmissionLength 0x44, SubmissionFenceId 0x48, Flags 0x4C,
  EngineOrdinal 0x50.  Первый аргумент DDI — hAdapter (device), у Present —
  hContext (наш контекст).
- `DXGK_ALLOCATIONLIST` (0x10): hDeviceSpecificAllocation 0x00 (наш
  GMA900_ALLOC*), flags|SegmentId 0x04 (SegmentId — биты 1..5), PhysicalAddress
  0x08 (8) — смещение в aperture-сегменте.  В Present на Win7 это поле —
  union с `DXGK_PRESENTALLOCATIONINFO` (hDevAlloc, VA, PA, SegmentId; в нашем
  Present используется только pDmaBuffer, так что форма не важна).
- `DXGKARG_BUILDPAGINGBUFFER` union с 0x18: MapApertureSegment —
  hDevice 0x18, hAllocation 0x1C (наш GMA900_ALLOC*), SegmentId 0x20,
  OffsetInPages 0x24, NumberOfPages 0x28, pMdl 0x2C, Flags 0x30,
  MdlOffset 0x34.  UnmapApertureSegment — hDevice 0x18, hAllocation 0x1C,
  SegmentId 0x20, OffsetInPages 0x24, NumberOfPages 0x28, DummyPage 0x30 (8).
- `DXGKARG_SETVIDPNSOURCEADDRESS` (x86): VidPnSourceId 0x00,
  PrimarySegment 0x04, PrimaryAddress 0x08 (8), hAllocation 0x10,
  ContextCount 0x14, Context[9] 0x18..0x3B, Flags 0x3C.
  `DXGKARG_SETVIDPNSOURCEVISIBILITY`: VidPnSourceId 0, Visible 4.
- `DXGKARG_SUBMITCOMMAND`: hDevice/hContext 0x00, DmaBufferSegmentId 0x04,
  DmaBufferPhysicalAddress 0x08, DmaBufferSize 0x10, …,
  **SubmissionFenceId 0x2C**, VidPnSourceId 0x30, FlipInterval 0x34, Flags 0x38,
  EngineOrdinal 0x3C, DmaBufferVirtualAddress 0x40. IRQL = DISPATCH_LEVEL.
- `DXGKARG_QUERYCURRENTFENCE`: CurrentFence 0x00, NodeOrdinal 0x04,
  EngineOrdinal 0x08.
- `DXGKARGCB_NOTIFY_INTERRUPT_DATA` (0x4C байт на x86; union **8-байтово
  выровнен** из-за `CrtcVsync.PhysicalAddress` = PHYSICAL_ADDRESS/LARGE_INTEGER
  → после InterruptType идёт 4 байта padding!): InterruptType 0x00
  (1=DMA_COMPLETED, 2=DMA_PREEMPTED, 3=CRTC_VSYNC, 4=DMA_FAULTED),
  **union 0x08**, Flags 0x48.
  DmaCompleted {SubmissionFenceId 0x08, NodeOrdinal 0x0C, EngineOrdinal 0x10};
  DmaPreempted {PreemptionFenceId 0x08, LastCompletedFenceId 0x0C,
  NodeOrdinal 0x10, EngineOrdinal 0x14}.
  **Не собирать это как плоский массив `ULONG notify[18]` со смещением 4** —
  preview.62 записал fence в +0x04, dxgkrnl читал 0 из +0x08 → TDR (0x116)
  сохранялся (см. §3, п.24).
- `DXGKARG_COLLECTDBGINFO`: Reason 0x00, pBuffer 0x04, BufferSize 0x08,
  pExtension 0x0C.
- `DXGKARG_CREATECONTEXT`: hContext 0x00, NodeOrdinal 0x04, EngineAffinity 0x08,
  Flags 0x0C, pPrivateDriverData 0x10, PrivateDriverDataSize 0x14,
  ContextInfo 0x18. `DXGK_CONTEXTINFO` (7 UINT): DmaBufferSize,
  DmaBufferSegmentSet, DmaBufferPrivateDataSize, AllocationListSize,
  PatchLocationListSize, DmaBufferAllocationGroup.
- `DXGKARG_DESTROYCONTEXT`: hContext (4 байта).
- `DXGK_DRIVERCAPS`: HighestAcceptableAddress 0x00 (8 bytes — для 915GM
  только 32-бит: LowPart=0xFFFFFFFF, HighPart=0), MaxAllocationListSlotId
  0x08 (не 0: 0xFFFF), ApertureSegmentCommitLimit 0x0C, MaxPointerWidth 0x10,
  MaxPointerHeight 0x14, PointerCaps 0x18, InterruptMessageNumber 0x1C,
  NumberOfSwizzlingRanges 0x20, MaxOverlays 0x24, … .
  **WDDMVersion на Win7 dxgkrnl читается по смещению 0x148** (проверено:
  0x1000 = WDDMv1 работает, 0x2000 → dxgkrnl ищет WDDMv2-интерфейсы →
  `0xC0000182`); в заголовке WDK 7.1 поле стоит на 0x44 — структура
  времени выполнения больше заголовочной.
- `DXGK_SEGMENTDESCRIPTOR` (0x24): BaseAddress 0x00, CpuTranslatedAddress 0x08,
  Size 0x10, NbOfBanks 0x14, pBankRangeTable 0x18, CommitLimit 0x1C,
  Flags 0x20. Флаги: Aperture 1, Agp 2, CpuVisible 4, UseBanking 8,
  CacheCoherent 0x10, PitchAlignment 0x20, PopulatedFromSystemMemory 0x40.
- `DXGK_QUERYSEGMENTOUT`: NbSegment 0x00, pSegmentDescriptor 0x04,
  PagingBufferSegmentId 0x08, PagingBufferSize 0x0C,
  PagingBufferPrivateDataSize 0x10.

### 2.2 Порядок вызовов DDI при загрузке Win7 x86 (наблюдалось)

`StartDevice` → `QueryAdapterInfo(DRIVERCAPS=1)`, `QueryAdapterInfo(QUERYSEGMENT=2)`
→ `QueryChildRelations` / `QueryChildStatus` / `QueryDeviceDescriptor` →
цикл `IsSupportedVidPn` + `EnumVidPnCofuncModality` (pivot 1/2/3/4/5; до
preview.49 крутился ~50 раундов без commit) → (pin modes) → `CreateDevice` →
`GetStandardAllocationDriverData(SHADOWSURFACE 1024×768)` ×2 →
`CreateAllocation` → `OpenAllocation` → `BuildPagingBuffer(MAP_APERTURE_SEGMENT=5)`
→ `DescribeAllocation` → `SetVidPnSourceAddress` → `SetVidPnSourceVisibility`
→ `DescribeAllocation` → `GetStandardAllocationDriverData(SHAREDPRIMARYSURFACE)` ×2
→ `CreateAllocation` → `OpenAllocation` → … → `DxgkDdiPresent` (в петле, если
not supported) → `Patch`/`SubmitCommand` → … → `SetPowerState`,
`QueryChildStatus` (опрос).

Наблюдаемые значения: BIOS-режим `1024×768` (payload маркера 0x4000300),
в топологии 1 путь, source/target mode set = 1 режим.

### 2.3 GMA 900 / 915GM — железо

- PCI: mobile 8086:2592 (Acer subsys 008F1025), desktop 2582, E7221 258A;
  DEV_2792 (function 1) намеренно не привязывается.
- BAR0 MMIO 512 KiB; BAR1 I/O 8 B; BAR2 GMADR 128/256 MiB (по MSAC);
  BAR3 GTT 256 KiB = 65536 PTE×4 = 256 MiB GPU-адресного пространства.
- Stolen: `GGC` (Dev0 0x52) размер 1/8 МБ; `BSM` (Dev2 0x5C) база stolen;
  `MSAC` 0x62; `TOLUD` (Dev0 0x9C).
- `LVDS` на 915GM — **Pipe B**; VGA/CRT — Pipe A. Acer: 1280×800 LVDS (18-bit,
  25–112 МГц).
- Регистры дисплея Gen3: `DSPABASE 0x70184`, `DSPBBASE 0x71184` (не
  `DSPASURF` — это Gen4+), `DSPASTRIDE 0x70188`, `DSPBSTRIDE 0x71188`,
  `PIPEACONF 0x70008`, `PIPEASTAT 0x70024`, `PIPEBCONF 0x71008`,
  `PIPEBSTAT 0x71024`. Полный список — `core/regs.h` (сверен с i915).
- GTT: `PGTBL_CTL 0x02020` (база + enable), `HWS_PGA 0x02080`,
  `HWSTAM 0x02098`.
- Ring: `PRB0_TAIL 0x02030`, `PRB0_HEAD 0x02034`, `PRB0_START 0x02038`,
  `PRB0_CTL 0x0203C`; `MI_USER_INTERRUPT 0x02<<23`.
- Прерывания: `IER 0x020A0`, `IIR 0x020A4`, `IMR 0x020A8`, `ISR 0x020AC`.
- GTT PTE: `(phys & ~0xFFF) | 0x1` (valid), cached/uncached — по i915
  (`i915_ggtt.c`, `gen3_ggtt_insert_entries`).
- Errata 915GM: #14 DFGT → искажение цветов; #24 overlay hang;
  #28 LVDS↔CRT switching hang (не переключать маршрутизацию в Stage 1–2);
  #16 FBC/S2DDT + C3 → заливка/зависание; #21 LVDS power-down timing.
- Источники: `docs/reference/` (i915 v6.1 выдержки + `verify_regs.py`),
  `docs/*.pdf` в <share>/general/docs (915 datasheet #305264 и
  specification update #307167 — **карты MMIO-регистров в даташите нет**).

### 2.4 Acer Aspire 1640 / система

- Pentium M, 915GM, 1280×800 LVDS; загрузочный режим BIOS — 1024×768 (по
  снимку регистров драйвером).
- Windows 7 SP1 x86 (`6.1.7601`), в safe mode драйвер не запускается
  (служба STOPPED, 1077). В **обычном** режиме — драйвер стартует.
- IRQ: на реальном 915GM 00:02.0 IRQ есть; в VM может не быть (проверять
  `CmResourceTypeInterrupt` из TranslatedResourceList — TODO в hw_start).
- Канал управления тестами: `dsh_agent.ps1` (TCP 8765, запуск в сессии
  пользователя `acer` через HKCU\...\Run), диск Z: = <share>
  (`\\192.168.11.100\Storage\agent-workspaces`). Автологона нет: после
  перезагрузки нужен ручной вход пользователя.
- В безопасный режим заходят через F8/msconfig; `bcdedit safeboot Network`
  делает **все** перезагрузки безопасным режимом — проверять/снимать.
- `pnputil -a` в обычном режиме может показать модальное окно (блокирует
  слушатель); в safe mode проходит молча. `gma900-bind.exe` работает.

### 2.5 Прочее по OS/INF

- `UserModeDriverName = cdd.dll` — **не UMD D3D9**. Это session-space
  GDI-компонент (Canonical Display Driver, грузится win32k.sys); ключ нужен,
  чтобы dxgkrnl прошёл проверку наличия значения. С ним работает базовый
  GDI-стол; Aero/DWM и D3D требуют своего UMD (`gma900umd.dll`) — отдельный
  этап. Не путать с user-mode Direct3D-драйвером.
- INF: нужен `FeatureScore` (без него/без подписи рейтинг ниже встроенных).
  Каталог `.cat` пока не указан (нет подписи). DEV_2792 не привязывать.
- `dxgkrnl` молча терпит неполный набор DDI, но **проверяет часть слотов на
  `!= NULL`** (таблица 0x1F8, check 6BF56). Опциональные DDI, которые не
  реализуем, лучше оставлять **NULL**, а не заглушками с NOT_SUPPORTED
  (PREF: сверять с VirtualBox WDDM 1.1, что в каких слотах).

---

## 3. Pitfalls / Do Not Repeat

1. **WDDMVersion = 0x2000** → dxgkrnl ищет WDDMv2-интерфейсы (FUN_12bb1/12b93),
   получает NULL → start fail `0xC0000182`. Нужно **0x1000**.
2. **QUERYSEGMENT только в два вызова** (call1: pSegmentDescriptor==NULL →
   NbSegment=1; call2: заполнить переданный массив). Одновызовный вариант
   вешал загрузку (preview.35, откат → 36).
3. **Не обнулять mode info** (`D3DKMDT_VIDPN_SOURCE_MODE`/`TARGET_MODE`) — ОС
   сама назначает Id; `Preference` не трогать (preview.40 → BSOD 0x8E EIP=2;
   исправлено в 43).
4. **pfnAddMode освобождает mode info при успехе** — Release только при
   ошибке (preview.41).
5. **Не кэшировать `DXGKRNL_INTERFACE*`** — pointer dxgkrnl становится
   невалидным; копировать структуру в device (preview.44, иначе EIP=2).
6. **Target mode с `D3DKMDT_FREQUENCY_NOTSPECIFIED`** → `pfnAddMode` вернёт
   `STATUS_GRAPHICS_INVALID_FREQUENCY` (0xC01E030A); dxgkrnl валидатор
   требует VSync 5..500 Гц, HSync **1000..1e6 Гц** (в герцах!),
   PixelRate ≥ 1e6. Для 1024×768@60: Total 1344×806, Active 1024×768,
   VSync 60/1, **HSync 48363/1**, PixelRate 65000000 (preview.47-49).
7. **DXGK_DEVICEINFO (`pInfo`) с нулями** → dxgkrnl уничтожает device сразу
   после CreateDevice; заполнять DmaBufferSize/SegmentSet/PrivateDataSize/
   AllocationListSize/PatchLocationListSize (preview.51-52).
8. **GetStandardAllocationDriverData: оба размера private-data == 0** →
   dxgkrnl возвращает `0xC000000D` (FUN_00039888) → device destroy.
   Нужен ненулевой `AllocationPrivateDriverDataSize` (наши 20 байт — ок).
9. **OpenAllocation: hAllocation — это D3DKMT handle**, не наш указатель.
   Разыменование → **0x7E** (preview.56, gma900+0x33F0). Через
   `DxgkCbGetHandleData(DXGK_HANDLE_ALLOCATION)`; hDevice = наш hAdapter из
   CreateDevice (preview.57).
10. **BuildPagingBuffer `NOT_SUPPORTED`** → dxgmms1 **0x10E** (subcode 0xB,
    «invalid error code from BuildPagingBuffer») (preview.57).
11. **Present `NOT_SUPPORTED`** → бесконечная петля Present, «Starting
    Windows» висит (preview.58). Возвращать успех + строить команды.
12. **SubmitCommand без завершения fence** → TDR **0x116**, Arg2 →
    `DxgkDdiCollectDbgInfo`. `DxgkCbNotifyInterrupt` недостаточно:
    нужны `DxgkCbQueueDpc` (внутри SynchronizeExecution/DIRQL) и
    `DxgkCbNotifyDpc` в `DxgkDdiDpcRoutine` (превью 59-61; наш DPC пуст).
13. **PreemptCommand `NOT_SUPPORTED`** запрещён: возвращать SUCCESS и
    уведомлять `DXGK_INTERRUPT_DMA_PREEMPTED` (+QueueDpc) — иначе 0x119.
14. **ZwFlushKey в горячих DDI** (preview.61) — на PATA-HDD десятки мс/вызов,
    провоцирует TDR/зависания. В горячих путях — **никакого реестра**.
15. **IRQL через dword `fs:[0x24]`** — сомнительно (поле 1 байт; APIC HAL);
    импортировать `hal!KeGetCurrentIrql`.
16. **Маркеры в реестре теряются при BSOD** (hive не сброшен). Решение —
    кольцевой буфер в NonPagedPool + копия в `pCollectDbgInfo->pBuffer`
    (попадёт в minidump) (preview.61 → отказ от реестра).
17. **`bcdedit safeboot`** в BCD (после msconfig) → все перезагрузки в
    безопасный режим (драйвер не запускается). Проверять `bcdedit /enum`.
18. **Автологона нет**; после ребута нужен вход `acer` (слушатель стартует
    через HKCU Run). При BSOD маркеры не прочитаешь — нужны дампы.
19. **`pnputil -a` в обычном режиме** может ждать модального окна; в safe
    mode — молча; bind tool работает.
20. **VM windows7**: dxgkrnl не вызывает StartDevice (add-device→remove-device);
    причина не выяснена. KD/порт 12345 то появляется, то нет; Serial-отладка
    в QEMU ненадёжна (COM1/COM2). DebugView 4.9x на Win7 не работает;
    в сетке лежит `DbgView_Win7_4.7x-4.8x.zip` (4.71–4.81) — ещё не пробовали.
21. **WDDM 1.2 KMDOD (`DxgkInitializeDisplayOnlyDriver`) на Win7 нет** —
    только Win8+. `cdd.dll` не UMD (см. 2.5).
22. **Не выставлять `PopulatedFromSystemMemory` для BIOS stolen**; для
    CPU-visible сегмента `CpuTranslatedAddress` = физическая база BAR2/GMADR,
    `CommitLimit` = Size (и `ApertureSegmentCommitLimit` в DRIVERCAPS).
23. **`MmMapIoSpace(BAR2)` на 256 MiB** на x86 может съесть System PTE —
    маппить рабочее окно (8–16 MiB).
24. **`DXGKARGCB_NOTIFY_INTERRUPT_DATA` — union на +0x08, не +0x04** (x86):
    в union есть `CrtcVsync.PhysicalAddress` (PHYSICAL_ADDRESS — 8-байтовое
    выравнивание), поэтому после InterruptType — 4 байта padding. Плоский
    `ULONG notify[18]` с fence по +0x04 → dxgkrnl видит SubmissionFenceId=0
    из +0x08 → TDR/0x116, даже когда NotifyInterrupt+QueueDpc+NotifyDpc
    работают. Проверять все ручные структуры через `_Static_assert(offsetof)`
    (x86-only — для x64 размеры указателей другие, оборачивать `#if
    defined(__i386__)`).
25. Кольцо трейса на 128 записей мало: к моменту TDR ранние события
    (`Gma900IrqCount`, start-ok) уже вытеснены — в дампе был только хвост
    #268..#395. Сделано 256 + отдельные милстоуны (`Gma900Milestones`).
26. **`KeWaitForSingleObject` ждёт объект (PKTHREAD/PVOID), НЕ HANDLE** из
    `PsCreateSystemThread`. Передача handle → BSOD 0x7E/0x0A при StopDevice.
    Канон: `ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, NULL, KernelMode,
    &obj, NULL)` → `ZwClose(h)` → `KeWaitForSingleObject(obj, ...)` →
    `ObDereferenceObject(obj)`.
27. **Пиксели нельзя копировать в `DxgkDdiPresent`**: адреса аллокаций
    финальные только в `DxgkDdiPatch`; память аллокаций даёт
    `BuildPagingBuffer(MAP_APERTURE_SEGMENT=5)` (PMDL).
28. **Display Engine Gen3 не снупит кэш CPU**: писать в primary через WC-окно
    BAR2/GMADR (или clflush после WB-записи).
29. **Gen3 GTT PTE**: `(pfn << 12) | 0x1`, биты 1..2 = 0 (uncached); после
    записи — posting read DWORD из BAR3.
30. **Aperture: первые 8 MiB — BIOS stolen / текущий фреймбуфер**; dxgmms1
    отдаём остаток (`bar2.size - 0x800000`) с `CpuTranslatedAddress =
    bar2.base + 0x800000`; при MAP/UNMAP/SetVidPnSourceAddress прибавлять
    stolen (`stolen_pages`).
32. **`DXGKARG_PRESENT` x86 — спорные смещения**: WDK 7.1 header даёт Color
    0x20, DstRect 0x24, SrcRect 0x34, SubRectCnt 0x44, pDstSubRects 0x48,
    FlipInterval 0x4C, Flags 0x50; аудит 2026-12-17 (по дизасб. preview.66)
    утверждает сдвиг +4: Color 0x24, SubRectCnt 0x48, pDstSubRects 0x4C,
    Flags 0x54 — и это объясняет и BSOD (`pDstSubRects = 1`), и чёрный экран
    preview.65 (Flags читались как 0). В preview.67 сырые слова дампятся в
    `Gma900Sticky[parg]` — разобрать и зафиксировать.
33. **`Visible` в `SETVIDPNSOURCEVISIBILITY` — 1 байт** (BOOLEAN), читать байт.
    **`DXGKARG_PRESENT` — раскладка WDK 7.1 подтверждена сырым дампом
    (parg): Shift +4 НЕВЕРЕН** (аудит ошибся; применять его нельзя).
34. **`SETVIDPNSOURCEADDRESS.Flags` — на +0x11C** (Context[65]: 1+64).
35. **`DXGK_ALLOCATIONLIST.PhysicalAddress` у нас = 0 у обеих аллокаций**
    (p-src-addr=0, p-dst-addr=0) — разобраться (возможно, из-за отсутствия
    range-alloc в aperture или неправильного чтения).
36. **`MmMapIoSpace(BAR2)` — окном ≤32 MiB** (256 MiB на x86 может вернуть NULL
    → Present молча ничего не делает).
38. **Чёрный экран (preview.65-69): shadow-аллокация (Type 2) не мапится в
    апертуру** — её запись в списке аллокаций имеет SegmentId=0/PhysicalAddress=0;
    MAP_APERTURE получает только primary (t1) и странная t0-аллокация. Primary
    нулевой (exec-sum=0), дисплей сканирует именно его → чёрный экран.
    Дисплей при этом настроен верно: DSPBCNTR=0x99000000, BADDR=0x800000,
    BSTRIDE=0x1000, BSIZE=0x2ff03ff, PIPEBCONF=0x80000000, DPLL_B=0x98026000.
    Надо решить, как читать пиксели shadow (вариант: модель сегментов как у
    VirtualBox — CpuVisible memory segment; или MDL/system-память).
37. **`mm` BSOD без миндампа**: при BSOD 0x50/0x7E миндамп не создался
    (проверить CrashControl; сейчас в `C:\Windows\Minidump` только старые файлы).
31. **Плоскость LVDS на 915GM — Pipe B**; писать регистры активной плоскости
    (DSPxCNTR/ADDR/STRIDE/SIZE, бит 24 = выбор трубы), `DSPxADDR` — последним
    (arming write), `VGACNTRL` бит 31 = VGA_DISP_DISABLE; LVDS/ADPA/DPLL не
    трогать (erratum #28).

---

## 4. История версий (preview.44 … 61) и результаты

| Версия | Что сделано | Результат на железе |
| --- | --- | --- |
| .44 | копия `DXGKRNL_INTERFACE` в device | 0x8E нет; VidPN-петля `is-supported-vidpn`↔`vidpn-enum` (~130/134 вызовов) |
| .45 | маркеры pivot/caller в Enum/IsSupported | pivot 1 (SOURCE стр.0) и 5 (NOPIVOT) |
| .46 | EnumPaths / SrcModes / pinned-маркеры | пути=1, source modes=1, pinned нет |
| .47 | VESA 1024×768 тайминги в target (не сколько NOTSPECIFIED) | всё ещё INVALID_FREQUENCY |
| .48 | пошаговые маркеры target (S1..S6) | S5(pfnAddMode)=0xC01E030A |
| .49 | HSyncFreq = 48363/1 (Гц) | **AddMode OK**, pinned-режимы появились, петля кончилась; пошёл CreateDevice |
| .50 | `DxgkDdiCreateDevice` = SUCCESS | сразу DestroyDevice |
| .51 | запись union (pInfo) | union = 0x8f0de130 (указатель, не Flags) |
| .52 | заполнение DXGK_DEVICEINFO | пошёл `GetStandardAllocationDriverData` |
| .53 | реализация GetStandardAllocationDriverData (нулевые размеры) | всё ещё destroy |
| .54 | ненулевой private-data size | пошёл `CreateAllocation` |
| .55 | Create/Describe/Destroy Allocation | пошёл `OpenAllocation` |
| .56 | OpenAllocation: прямое разыменование hAllocation | **BSOD 0x7E** (gma900+0x33F0) |
| .57 | GetHandleData + hDevice=hAdapter | **BSOD 0x10E** (BuildPagingBuffer NOT_SUPPORTED) |
| .58 | BuildPagingBuffer=SUCCESS | пошли MAP_APERTURE_SEGMENT, SetVidPnSourceAddress/Visibility, затем **петля Present** («Starting Windows») |
| .59 | Present/Patch/SubmitCommand=SUCCESS (без fence) | **BSOD 0x116** (TDR) |
| .60 | NotifyInterrupt + QueryCurrentFence | **BSOD 0x116** (та же сигнатура: нет QueueDpc/NotifyDpc) |
| .61 | ZwFlushKey после каждого маркера | **BSOD 0x116** (медленно + маркеры всё равно не сохранялись) |
| .62 | кольцевой трейс в .bss (без реестра в горячих DDI), CollectDbgInfo копирует трейс в дамп; fence-цепочка SynchronizeExecution→NotifyInterrupt+QueueDpc, DpcRoutine→NotifyDpc; PreemptCommand SUCCESS+preempted; CreateContext/DestroyContext; QueryAdapterInfo (32-бит DMA, MaxAllocationListSlotId=0xFFFF, CpuTranslatedAddress=BAR2, CommitLimit=Size); BuildPagingBuffer/Present пишут MI_NOOP и двигают pDmaBuffer; hal!KeGetCurrentIrql; опциональные overlay-DDI = NULL; лог CmResourceTypeInterrupt | **BSOD 0x116**, но трейс из дампа показал: submitCommand(fence=1, irql=2) и dpc(irql=2) **вызваны**; трейс до `#395`. Причина — сдвиг union в `DXGKARGCB_NOTIFY_INTERRUPT_DATA` (+0x04 вместо +0x08) |
| .63 | `GMA900_ABI_NOTIFY_DATA` с явным padding (union 0x08) + _Static_assert на offsetof; PreferredSegment.SegmentId0=1; AllocationPriority=0x78000000; `ApertureSegmentCommitLimit`=размер сегмента; Size/CommitLimit сегмента из BAR2 (fallback 0x10000000) | **завис на «Starting Windows»** (сеть подключилась); BSOD 0x116 больше нет. В трейсе из реестра только `#0..#38` (дамп на StartDevice) — runtime-события не сбрасывались |
| .64 | системный поток (PsCreateSystemThread + KeDelayExecutionThread) раз в 1 с дампит кольцо в `Gma900Trace`; кольцо 256 записей, буфер текста 8192 | **завис на «Starting Windows»**; трейс показал живой цикл `present→patch→submitCommand(fence++)→dpc` (тысячи кадров) — ОС работает, экран не обновляется (Present = MI_NOOP) |
| .65 | фикс `KeWaitForSingleObject` (объект потока через `ObReferenceObjectByHandle`, не HANDLE); BAR3/GTT маппинг + stolen 8 MiB; `BuildPagingBuffer` MAP/UNMAP GTT; `Present` пишет пакет → `Patch` выполняет blit через GMADR (WC); `SetVidPnSourceAddress/Visibility` программируют плоскость (DSPxCNTR/STRIDE/SIZE/BASE), VGACNTRL бит31; милстоуны DDI | «Starting Windows» пройден, но **чёрный экран**. Милстоуны: present=796 patch=803 submit=803 dpc=803, map-aperture=3 unmap=2, set-address=3 set-visibility=5; трейс после старта — только patch/submit/dpc (ранние `disp-*`/`present-exec-*` вытеснены кольцом) |
| .66 | sticky-диагностика первых срабатываний (`Gma900Sticky`: disp-plane/base/cntr/stride/size, src-arg-*, present-flags, present-exec-*, p-al-*, p-dst-*, p-src-*, gtt-map-*), снимок регистров дисплея `Gma900Regs` (DSPA/B, VGACNTRL, PIPECONF, DPLL) раз в 1 с | **BSOD при Present** (~245 кадров; миндампа нет!). `Gma900Sticky`: gtt-map-off=0 pages=0x300 alloc=0x85a448a0; disp-plane=1 disp-base=0x800000 disp-cntr=0x99000000 disp-stride=0x1000 disp-size=0x2ff03ff; src-arg-addr=0 seg=1 alloc=0x85a448a0 flags=0 vga=0xa2c4008e; vis-first=1; present-flags=1; p-src-type=2 addr=0 pitch=0x1000; p-dst-type=1 addr=0 pitch=0x1000; present-exec-flags=1. `Gma900Regs`: DSPACNTR=0; DSPBCNTR=0x99000000; DSPBADDR=0x800000; DSPBSTRIDE=0x1000; DSPBSIZE=0x02ff03ff; VGACNTRL=0xa2c4008e; PIPEACONF=0; PIPEBCONF=0x80000000; DPLL_A=0x04800000; DPLL_B=0x98026000 |
| .67 | защита pDstSubRects (только kernel-ptr и SubRectCnt<=16); дамп сырых слов `DXGKARG_PRESENT` в `Gma900Sticky[parg]` и списка аллокаций `[alist]`; `Visible` — байт; `SETVIDPNSOURCEADDRESS.Flags` +0x11C; BAR2 маппится окном 32 MiB; bounds-check в Present; volatile posting read GTT | **загрузился без BSOD**; parg: `20:0 24:0 28:0 2c:400 30:300 34:0 38:0 3c:400 40:300 44:1 48:ffb793c0` — подтверждает раскладку WDK (Color 0x20, DstRect 0x24, SrcRect 0x34, SubRectCnt 0x44=1, pDstSubRects 0x48=яд.). `alist`: [1] shadow h=… f=0 pa=0; [2] primary h=… f=3 pa=0 |
| .68 | Present берёт адреса из нашего размещения (`al->OffsetInPages<<12`), пропуск близиса для незамапленных, пробы exec-sum | black screen; sticky: p-dst-mapped=1 (offset 0), **p-src-mapped=0**, present-src-unmapped, exec-sum=0. `maps`: primary & t0-аллокация по offset 0, shadow не мапился никогда |
| .69 | дамп всех GMA900_ALLOC и всех MAP/UNMAP в Gma900Sticky | `allocs`: shadow t2 m0; странная t0 (pitch 0x12000000, size 0); primary t1 m1 o0; `maps`: t0:o0, primary:o0 ×2; shadow нет |
| .70 | **Present заполняет `pPatchLocationListOut`** (2 записи `D3DDI_PATCHLOCATIONLIST`: src index1 patchoffset 0x70, dst index2 0x74; указатель сдвигается); пакет PRES + `SrcPatchSlot`/`DstPatchSlot`; чтение shadow через `MmGetSystemAddressForMdlSafe` | **shadow замаплен**: p-src-mapped=1, p-src-addr=0x300000, alist[1] f=2 pa=300000, maps: shadow o300. НО `patch=9` (было 681!), трейс: present→submitCommand→dpc — **DxgkDdiPatch перестал вызываться** → блит не выполнялся (exec-sum=0) |
| .72 | переменный PRES-пакет (заголовок 0x44 + все SubRect, до 512), очередь pending-пакетов (128), SrcAlloc/DstAlloc из pAllocationList, screen-to-screen blit через `.bss`-строку, ColorFill по SubRect, INSUFFICIENT_DMA_BUFFER | **картинка появилась!** (рабочий стол и окна); артефакты при перетаскивании, «шторка» 20-30 Гц |
| .73 | rep movsl/stosl в support.c и копировании/заливке; обратный порядок SubRect при src==dst; аппаратный курсор 64x64 ARGB (16 KiB contiguous, CURBCNTR/BASE/POS, SetPointerShape/Position); в Gma900Regs добавлены HTOTAL_B/HBLANK_B/VTOTAL_B/PIPESRC_B/PFIT/LVDS | собрано, установлено; `cursor-buf=0x1d816000`, `ptr-shape-flags=0x2` (Color) `ptr-shape-wh=0x400040` (64×64), `ptr-pos-seen=0x17d01fd`. Регистры: HTOTAL_B=0x057f04ff (hdisplay 1280, htotal 1408), VTOTAL_B=0x032f031f (vdisplay 800, vtotal 816), **PIPESRC_B=0x03ff02ff (width 1024, height 768)**, PFIT_CTL=0x80002668 (ENABLE), LVDS=0xc0300300 (PORT_EN|PIPE_SEL=B) — труба работает в родном 1280×800, а источник 1024×768 скейлится панельным фиттером |
| .71 | блит перенесён в **`DxgkDdiSubmitCommand`** (Present запоминает указатель пакета; Submit читает его и выполняет exec, потом magic=0); exec берёт аллокации из своего трека (t1/t4 dst, t2/t3 src); `MmGetSystemAddressForMdlSafe` на MAP (PASSIVE) сохраняется в `alloc->Va` | собрано, установлено — `present=442 patch=9 submit=450`, `p-src-addr=0x300000 mapped=1`, `src-mdl-ok=0`, `present-exec-flags=1`; `exec-sum=0` (sticky — первое значение, с первого пустого кадра — не показательно). Результат на экране — ждём |

Дампы: `<share>/general/wdbg59.txt`, `wdbg60.txt` (артефакты cdb по
minidump'ам `121726-22152-01.dmp`, `121726-22027-01.dmp` на ноутбуке),
`lapmem.dmp`/`lapmini.dmp` (старый). WinDbg (WDK 7.1, x86) установлен на
ноутбуке в `C:\Program Files\Debugging Tools for Windows (x86)\cdb.exe`.

---

## 5. Открытые вопросы и следующий шаг

1. **Fence-цепочка (P0)**: `SynchronizeExecution` (callback: NotifyInterrupt +
   QueueDpc) из SubmitCommand/PreemptCommand; `DpcRoutine` → `NotifyDpc`;
   `PreemptCommand` → SUCCESS + DMA_PREEMPTED. Только после этого TDR уйдёт.
2. **Трейс**: кольцевой буфер (8–16 КБ, NonPagedPool) + запись событий
   Submit/Preempt/DPC/Present/BuildPagingBuffer/ResetFromTimeout; копия в
   `pCollectDbgInfo->pBuffer` в CollectDbgInfo. Убрать реестр/ZwFlushKey из
   горячих DDI. IRQL — `hal!KeGetCurrentIrql`.
3. `CreateContext`/`DestroyContext` (структура контекста + `DXGK_CONTEXTINFO`).
4. `QueryAdapterInfo`: HighestAcceptableAddress 32-бит; MaxAllocationListSlotId;
   `DXGK_SEGMENTDESCRIPTOR`: CpuTranslatedAddress = физ. BAR2, CommitLimit = Size.
5. `BuildPagingBuffer`/`Present`: писать MI_NOOP (0x00000000) и двигать
   `pDmaBuffer`; Present — CopyRect/ColorFill в отображённый BAR2 (Stage 1).
6. `SetVidPnSourceAddress`: запомнить первичную аллокацию и обновлять
   DSPABASE/DSPBBASE + STRIDE (не менять маршрутизацию LVDS↔CRT — erratum #28).
7. Логировать `CmResourceTypeInterrupt` из TranslatedResourceList в hw_start.
8. Реестр: `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` —
   `TdrDelay=10`, `TdrDdiDelay=15` (для отладки); отключить Aero/темы.
9. `FeatureScore` в INF; опциональные DDI (не реализованные) — NULL.
10. Уточнить, какие слоты DDI 62–68 и опциональные (CreateOverlay и т.д.)
    должны быть NULL, сверившись с VBoxVideo.
11. Stage 2 (после живого стола): GTT (BAR3), PRB0, 2D BLT
    (XY_SRC_COPY_BLT 0x53 / XY_COLOR_BLT 0x50), HWS, прерывания/VSync,
    GDRST для ResetFromTimeout.
12. Stage 3: собственный 32-битный UMD (Aero/D3D9) — вне текущего этапа.

---

## 6. Артефакты и ссылки

- `docs/WDDM_ABI.md` — чек-лист ABI (актуально).
- `docs/reference/` — i915 v6.1 выдержки, `NOTES.md`, `verify_regs.py`.
- `<share>/general/docs/mobile-915-910-express-chipset-datasheet.pdf`,
  `mobile-915gm-pm-gms-and-910gml-express-chipset-specification-update.pdf`
  (даташит без карты MMIO; errata есть).
- `<share>/general/docs/gma900_wddm_analysis_for_agent.md` и
  `Отладка WDDM-драйвера GMA 900.md` — аудит другой LLM (2026-12-17),
  подтверждён по ключевым пунктам; в спорных местах — см. §2–3.
- `<share>/general/*.txt` — логи тестов/дампов (wdbg*.txt, com1.log и пр.);
  `<share>/general/lNN/` — staged сборки preview.NN.
- VirtualBox WDDM (Win7) — эталон: `VBoxMPWddm.cpp`, `VBoxMPLegacy.cpp`
  (DxgkCbQueueDpc / DxgkCbNotifyDpc / BuildPagingBuffer / CreateContext…).

## 7. Правила ведения файла

- После каждой итерации: обновить §1, таблицу в §4, при необходимости §2/§3/§5.
- Коммитить `docs/AGENT_MEMORY.md` вместе с кодом.
- Факты писать только проверенные (ссылка на источник: маркер, дамп, строка
  WDK-заголовка, i915); сомнительное — помечать как «не проверено».

### Фикс preview.70: patch-location list
`DxgkDdiPresent` ОБЯЗАН заполнять выходной список `pPatchLocationListOut`
(`D3DDDI_PATCHLOCATIONLIST` 0x18: AllocationIndex, SlotId:24, DriverId,
AllocationOffset, PatchOffset, SplitOffset) для каждой используемой
аллокации (`DXGK_PRESENT_SOURCE_INDEX=1` → src, `DESTINATION_INDEX=2` → dst)
и сдвигать указатель на count*0x18. Иначе dxgmms1 не мапит shadow в GTT.
После этого `DxgkDdiPatch` для present-сабмишенов больше НЕ вызывается
(трейс: present → submitCommand → dpc) — блит надо делать в
`DxgkDdiSubmitCommand` (DISPATCH_LEVEL; Va для MDL мапить заранее в MAP).

## 8. Инфраструктура ноутбука (2026-12-17, добавлено при чёрном экране)

- **Служба `DshAgentSvc`** (C:\Windows\dshsvc.exe, исходник
  `<share>/scripts/svc/dshsvc.c`, Start=Auto, LocalSystem) делает до входа
  пользователя:
  - `net use Z: \\192.168.11.100\Storage\agent-workspaces /user:sambauser ...`;
  - запускает `powershell -NoProfile -ExecutionPolicy Bypass -File Z:\scripts\dsh_agent.ps1`
    (перезапуск при выходе, раз в 3 с);
  - слушает TCP **8766**: `status`, `reboot`, `shutdown`, `agent`, `stop`
    (одна строка; `echo reboot | nc <laptop-ip> 8766`).
  Лог: `C:\Windows\Temp\dshsvc.log`. В SafeBoot-ключи (Minimal/Network)
  добавлено разрешение `DshAgentSvc=Service`.
- Служба в safe mode не стартует без ключа SafeBoot; также в safe mode
  пользовательский `HKCU\Run\DSHAgent` (8765) конфликтует с сервисным
  агентом — сервисный агент умирает/перезапускается.
- `C:\Windows\Firewall` включён на всех профилях: правила для 8766 добавлены
  netsh; `dsh_agent.ps1` (общий, <share>/scripts) теперь сам добавляет
  правило для 8765 при старте (нужно, когда агент работает как SYSTEM до входа).
- `dshsvc.exe` пересобирается: `i686-w64-mingw32-gcc -O2 -s -o dshsvc.exe
  dshsvc.c -lws2_32 -ladvapi32` (toolchain из intel_gma_900/.toolchain/bin).
  ВАЖНО: `CreateProcessW` модифицирует строку командной строки — передавать
  только копируемый буфер (литерал в .rdata → 0xC0000005).
- Автологона нет; после обычной загрузки (чёрный экран) агент теперь доступен
  (SYSTEM, сессия 0) и управление/перезагрузка — через 8766.
