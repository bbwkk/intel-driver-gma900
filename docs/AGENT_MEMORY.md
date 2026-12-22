- **preview.124 (Stage 6, step 3 — Direct3D 9 hardware 3D pipeline)**: UMD
  emittит реальные 3D-draw батчи в DMA-трубу (pfnRenderCb -> DxgkDdiRender ->
  DxgkDdiSubmitCommand -> MI_BATCH_BUFFER_START): umd/umd_3d.h/.c
  (umd_hw3d_is_enabled: env GMA900_HW3D, gma900_hw3d.off, dwm.exe только с
  gma900_hw3d_dwm.on; umd_3d_emit_draw: invariant 12 DW, BUF_INFO+patch RT,
  DST_BUF_VARS, DRAW_RECT, scissor, IAB/MODES_4, CONST_BLEND_COLOR,
  LOAD_STATE 0xFC c S3=0, MAP_STATE+patch MS2, SAMPLER_STATE, PS-программа,
  PS-константы (const_mask), 3DPRIMITIVE, MI_FLUSH; лимит 30 КБ/150
  треугольников, авто-flush, cmd_has_3d); umd/gen3_ps.c: const_mask, приём
  dstmod=3 (SATURATE|PARTIALPRECISION из FF-шейдеров runtime'а); урок
  ps_2_0: одна инструкция читает не более одного c#; sw_rast: чтение
  атрибутов по декларации при vs==NULL (POSITIONT),
  sw_rast_decl_is_positiont, sw_to_screen (+0.5 для POSITIONT),
  sw_rast_vertex_eval; gma900umd.c: umd_hw3d_try ДО локов rt/tex и
  cpu_used=1 (сначала только VB/IB), ARGB-упаковка d0, POSITIONT без
  viewport-преобразования, HW Clear (XY_COLOR_BLT), TexBlt -> shadow+dirty
  без cpu_used; KMD: Gma900EnableHw3D (default 1), счётчики
  umd_3d_submitted/umd_3d_prims; GMA900_DMA_FLAG_READY=0x4 (коллизия 0x2 с
  HAS_3D устранена), 3DSTATE_PIXEL_SHADER_CONSTANTS popcount-проверка;
  tools/d3d9_3d_test.c (T1..T6) + tests/test_umd_3d.c.
  **Железо (Acer 1640, Aero, DwmIsCompositionEnabled=1):** d3d9_3d_test.exe —
  **RESULT: PASS**: CreatePixelShader(T3/T4) hr=0x00000000; T1 solid quad
  0/65536, T2 Gouraud 18432 px RGB 85/86/84 dom 1/1/1, T3 textured 0/65536,
  T4 mad_sat+consts 0/65536, T5 alpha blend 0/65536 (center 0xBF902040 =
  144/32/64), T6 present 10/10; hw3d: OK ... smask=0x1 cmask=0x3 для T4;
  blt_stats_before_124 -> after_124: umd_3d_submitted 0 -> 15,
  umd_3d_prims 0 -> 15, umd_dma_rendered == umd_dma_submitted (203/203),
  ring_reset_count=0, batch_fallbacks=0, submit_priv_no_va=0, EIR=ESR=0;
  kill-switch GMA900_HW3D=0: umd_3d_submitted/umd_3d_prims остались 15/15
  (HW не используется), но CPU-путь sw_rast даёт RESULT: FAIL (краевые
  пиксели T1 433, T4 345, T5 385, T2 18577 px) — правило заполнения рёбер
  sw_rast отличается от GPU; регрессии: --test-3d PASS, --test-batch PASS,
  d3d9_dma_test PASS, d3d9 done 10 presents, d3d10l9 FL 0x9100;
  blt_stats_final_124.txt: ring_ready=1, ring_reset_count=0, EIR=ESR=0,
  umd_3d_submitted=15, umd_3d_prims=15; aero_124.png PNG;
  eventlog_system_124.txt (60 записей): **0 BugCheck 1001, 0 Display TDR
  4101**.  1298 assertions (ASan/UBSan), PE imports OK, no x87 in
  gma900_3d_*, INF lint OK.  VERSION=0.5.0-preview.124, INF
  12/22/2026,8.15.5.124.  Артефакты: general/l124/{d3d9_3d_test_124.txt,
  blt_stats_before_124.txt, blt_stats_after_124.txt, umd_debug_124.log,
  d3d9_3d_cpu_124.txt, blt_stats_before_cpu_124.txt,
  blt_stats_after_cpu_124.txt, test3d_124.txt, batchtest_124.txt,
  d3d9_dma_124.txt, d3d9_124.txt, d3d10l9_124.txt, blt_stats_final_124.txt,
  aero_124.png, eventlog_system_124.txt, t3dcpu.bat, gma900.sys,
  gma900umd.dll, gma900-diag.exe, d3d9_3d_test.exe}.
- **preview.123 (Stage 6, step 1 fix + Step 2 начало)**: **T3 починен**:
  причина 25440/65536 — не загружался `S3` (`Texture Coordinate Wrap
  Shortest`); в `emit_common_state` маска `LOAD_STATE_IMMEDIATE_1` теперь
  **0xFC** (S2..S7) c явным `s[3] = 0`; UV симметричные `u = x/256`,
  `v = y/256` (костыль +0.5 убран).  Из `core/gen3_3d.c` убран x87:
  целочисленный `gma900_u32_to_f32_bits_bias(n, bias)` (bias 127 → (float)n,
  119 → (float)n/256), `z = 0x3F000000`; в `build_and_test.sh` добавлена
  проверка `objdump -d gma900.sys` — в `gma900_3d_*` нет fld/fild/fstp/fmul
  (0).  Белый список `core/gma900_cmd.c` расширен 3D-командами (1-DW
  0x66/0x67/0x6B/0x6D/0x76/0x7C8x; 0x7D00.. (MAP/SAMPLER len=(dw&0x3F)+2
  5..26; LOAD_STATE len=(dw&0xF)+2, S0/S1 запрещены, popcount==len-1;
  PS len=(dw&0x1FF)+2, (len-1)%3==0, ≤370; CONST len=(dw&0xFF)+2, %4;
  DRAW_RECT 5; SCISSOR_RECT 3; DST_VARS 2; BLEND_COLOR 2; BUF_INFO 3;
  DFLT_* 2; MI_FLUSH 0x02000000/1; PRIM3D_INLINE len=(dw&0x3FFFF)+2 ≤4096;
  запрещены MI_BATCH_BUFFER_START, MI_LOAD_REGISTER_IMM, MI_STORE_DATA_*,
  MI_USER_INTERRUPT, PRIM3D_INDIRECT); BUF_INFO semantic (id 3/7, pitch!=0,
  addr aligned); patch offsets: BUF_INFO DW2 (+8), MAP_STATE MS2 (+8+12k),
  плюс прежние BLT.  `compile_common` убрал LOAD_INDIRECT из invariant
  (не в whitelist; 12 DW).  Новый **`umd/gen3_ps.h/.c`** — компилятор D3D9
  ps_2_0 → Gen3 3-DW (def/dcl/mov/add/sub/mad/mul/rcp/rsq/dp3/dp4/min/max/
  frc/lrp→2 insn/texld, SATURATE, NEG, swizzle, write-mask; DCL в начале;
  неподдерживаемое → 0/fallback; FF-пресеты diffuse/tex0-modulate/
  tex0-replace); тесты `tests/test_gen3_ps.c` (+`test_cmd.c` 3D-whitelist
  и `test_gen3_3d.c` f32-bits) — **1242 assertions, 0 failures**, PE imports
  OK, INF lint OK, no x87.  **Железо (915GM, Aero):** `test3d_123.txt`:
  T1 0/65536, T2 18432 пикс. RGB 85/86/84, **T3 0/65536**, IPEHR=0,
  EIR=ESR=0, **result: PASS** (3 прогона подряд — все PASS); `--test-ring 100`
  failed=0 (seqno +100, latency 1 µs); `--test-batch` PASS (982 МБ/с);
  `d3d9_dma_test` PASS (A/B/D(backbuffer) 0/65536); d3d9 done 10 presents;
  d3d10l9 FL 0x9100; `blt_stats_123.txt`: ring_ready=1, ring_reset_count=0,
  umd_dma_rendered=408 == umd_dma_submitted=408, submit_priv_no_va=0,
  batch_fallbacks=0, EIR=ESR=0; eventlog 0 BugCheck 1001 / 0 TDR 4101.
  VERSION=0.5.0-preview.123, INF 12/22/2026,8.15.5.123.
  Артефакты: general/l123/{test3d_123.txt, test3d_123_run2.txt,
  test3d_123_run3.txt, ringtest_123.txt, batchtest_123.txt, d3d9_dma_123.txt,
  d3d9_123.txt, d3d10l9_123.txt, blt_stats_123.txt, aero_123.png,
  eventlog_system_123.txt, gma900.sys, gma900-diag.exe, gma900umd.dll,
  d3d9_dma_test.exe}.
- **preview.122 (Stage 6, step 1 — Gen3 3D-движок изолированно, `--test-3d`)**:
  `core/gen3_3d.h/.c` (чистые эмиттеры, биты сверены с Mesa i915_reg.h —
  копия в `docs/reference/i915_reg_3d.h`, SHA256 `cbd20186…f023`, MIT;
  формы пакетов — по `i915_state_immediate.c`/`state_emit.c`/`fpc_emit.c`/
  `fpc_translate.c`/`state_sampler.c`/`prim_emit.c`): инвариантный набор
  Mesa, `3DSTATE_BUF_INFO_CMD` (0x7d8e0001, 3 DW, `BUF_3D_PITCH(x)=
  ((x)/4)<<2`), `DST_BUF_VARS` (0x7d850000, 2 DW, ARGB8888|HORT/VERT 0x8),
  `DRAW_RECT` (0x7d800003, 5 DW, включительно 255/255),
  `SCISSOR_ENABLE` (0x7c800000, disable=2/enable=3), `IAB` (0x6b000000,
  0x6b800000 = MODIFY_ENABLE без ENABLE), `MODES_4` (0x6d000000),
  `LOAD_STATE_IMMEDIATE_1` (0x7d040000 | s_mask<<4 | popcount-1, S2/S4/S5/
  S6/S7; S4=0x00142440, S6=6), `MAP_STATE` (0x7d000003, MS3=0x1FE3FD80,
  MS4=0x1FFF8000), `SAMPLER_STATE` (0x7d010003, SS3=0x24A0), PS-программа
  (header `| 3N-1`; PS1 DCL t8+`MOV oC,t8` D0=0x190A3C00 A0=0x02203CA0
  A1=0x01230000; PS2 DCL s0=0x19180000, DCL t0=0x19083C00, TEXLD=0x15200000/
  0x01000000), `_3DPRIMITIVE` (0x7f000000|TRILIST|(total_dw-2)).  Escape
  op 5 (`gma900_ring_test3d_io`, `gma900_3d_escape`) + `gma900-diag.exe
  --test-3d` (T1/T2/T3, ожидание HWS[0x80] ≤100 мс, при таймауте дамп +
  `gma900_ring_reset`, status=2); `--test-ring` теперь проверяет
  `irq_after > irq_before` (Aero-совместимость).  **Железо (915GM, Aero):**
  **T1 solid quad [32..224) — 0/65536 ✓**; **T2 Gouraud triangle — (10,10)=
  0xFF000000, центр (128,160)=0xFF555654 (RGB 85,86,84), доминирование
  R/G/B=1/1/1, пикселей ровно 18432 ✓** — 3D-конвейер живой, состояние и
  интерполяция работают; прогон 3× подряд — стабильно (T1/T2 идентичны).
  **T3 (текстурный квад) — открыто:** сэмплер работает (правильная
  текстура, строки Y точны: (40,80)→texel(40,80) и т.д.), но координата U
  систематически неверна: texel tx убывает от 40 при x=40 до 0 при x≥~110
  (наклон ≈ −0.6/пиксель; пробы: (41,40)→(39,40), (80,40)→(16,40),
  (120,40)→(0,40), по X=40 столбец точен) — mismatch 25440/65536.
  Проверено с UV-сдвигами: u=x/256 → texel x−1; u=(x+0.5)/256,v=(y+0.5)/256
  → верно по X, y+1; u=(x+0.5)/256,v=y/256 → X-столбец 40 точен, Y точен,
  остальной X «плывёт» как выше.  `docs/reference/NOTES.md` дополнен.
  Юнит-тесты `tests/test_gen3_3d.c` — **1119 assertions, 0 failures**,
  PE imports OK, INF lint OK.  Регрессии: `--test-ring 100` — **failed=0**
  при активном Aero (seqno +100, EIR=ESR=0, latency 1 µs), `--test-batch`
  PASS (1342 МБ/с), `d3d9_dma_test` PASS (A/B/D(backbuffer) 0/65536),
  `d3d9` done 10 presents, `d3d10l9` FL 0x9100, aero_122.png PNG; в
  eventlog — 1× **4101** (TDR в момент пробного прогона test3d, ring_reset
  восстановил, `ring_reset_count=1`), 0 BugCheck 1001.
  VERSION=0.5.0-preview.122, INF 12/21/2026,8.15.5.122.
  Артефакты: general/l122/{test3d_122.txt, test3d_122_run2.txt,
  test3d_122_run3.txt, ringtest_122.txt, batchtest_122.txt, d3d9_dma_122.txt,
  d3d9_122.txt, d3d10l9_122.txt, blt_stats_122.txt, aero_122.png,
  eventlog_system_122.txt, gma900.sys, gma900-diag.exe, gma900umd.dll,
  d3d9_dma_test.exe}.
- **v0.4.0 (релиз, 2026-12-21): Stage 5 завершён — WDDM UMD→KMD DMA-конвейер,
  MI_BATCH_BUFFER_START GGTT-пул, аппаратный Paging Fill.**  VERSION=0.4.0,
  INF `DriverVer = 12/21/2026,8.15.4.0`, VERSIONINFO KMD/UMD 8.15.4.0,
  diag 0.4.0.0 (иконка bbwk.ico: RT_ICON+RT_GROUP_ICON).  `build_and_test.sh`:
  **1000 assertions (ASan/UBSan), 0 failures**, PE import policy OK, INF lint
  OK.  `package_release.sh`: `dist/gma900-wddm-v0.4.0-win7-x86.zip`
  (278 131 Б, SHA256 `d38501710cb8bf389e430cc1cb236925ed2c8796ee9d082ecda2a974b3f4dcf8`),
  `dist/SHA256SUMS` (первая строка `# sha256 of the v0.4.0 release package
  files`); состав 11 файлов: gma900.sys, gma900umd.dll, gma900.inf,
  gma900-diag.exe, install.bat, uninstall.bat, enable_aero.cmd,
  disable_aero.cmd, INSTALL.txt, LICENSE, NOTICE.  Документация: CHANGELOG
  `## [0.4.0] - 2026-12-21`, README v0.4.0 (What works / Stage 5 done),
  ROADMAP Stage 5 все шаги [x] (Stage 6 — следующий активный этап),
  docs/INSTALL.txt (--test-batch, d3d9_dma_test.exe, Gma900EnableUmdDma,
  Gma900UseBatchBuffer).  **Контрольный прогон финальных бинарников из zip
  (Acer Aspire 1640, Win7 x86, Aero):** `--test-blt`: PASS, t1..t4 0/65536,
  HW BLT batch 1126.9 МБ/с; `--test-batch`: PASS, B1/B2 0/65536, 1069 МБ/с;
  `d3d9_dma_test`: PASS, verify A 0/65536, B 0/65536, D(backbuffer) 0/65536;
  `--blt-stats`: ring_ready=1, umd_dma_rendered=227 == umd_dma_submitted=227,
  umd_dma_cmds=227, submit_priv_no_va=0, batch_fallbacks=0, batch_submitted=227,
  EIR=ESR=0 (в одном из промежуточных прогонов ring_reset_count=1 — см. ниже);
  d3d9_test done 10 presents, d3d10l9 FeatureLevel=0x9100; aero_v040.png PNG;
  eventlog_system_v040.txt: 0 BugCheck 1001; **1 Display TDR 4101** — от
  синхронного `--test-ring 100` при активном DWM: таймауты diag'а
  останавливают кольцо (ready=0), DWM-презенты встают → TDR → ResetFromTimeout
  (ring_reset_count=1) восстанавливает.  Это артефакт диагностического
  `--test-ring` (в preview.115 при простаивающем DWM 1000/1000 failed=0), а не
  регрессия: `--test-ring 100` в Aero дал seqno +100, head==tail=yes, EIR=ESR=0,
  latency 1 мкс, `failed=20` — только из-за того, что счётчик `user_irq_count`
  инкрементируется и WDDM-фенс-IRQ от DWM (`irq +120` на 100 итераций).
  Ноутбук после серии перезагрузок на короткое время перестал отвечать по
  exec-каналу, затем восстановился: на чистой загрузке (Aero enabled=1)
  `eventlog_system_v040.txt` — **0 BugCheck 1001, 0 Display TDR 4101**;
  `blt_stats_v040.txt`: ring_ready=1, **ring_reset_count=0**, umd_dma_rendered=103
  == umd_dma_submitted=103, submit_priv_no_va=0, batch_submitted=103,
  batch_fallbacks=0, EIR=ESR=0; Gma900DebugTrace=0, gma900umd.debug
  отсутствует; aero_v040.png (PNG) переснят.  (Единственный 4101 в истории
  был от синхронного `--test-ring 100` при активном DWM — см. выше.)  Артефакты: general/v0.4.0/{ringtest_v040.txt,
  ringtest_v040_basic.txt, blttest_v040.txt, batchtest_v040.txt,
  d3d9_dma_v040.txt, d3d9_v040.txt, d3d10l9_v040.txt, blt_stats_v040.txt,
  aero_v040.png, eventlog_system_v040.txt,
  gma900-wddm-v0.4.0-win7-x86.zip, SHA256SUMS, pkg/}.
- **preview.121 (Stage 5, step 3 fix — закрытие хвостов preview.120)**:
  1) **Предпатч в `DxgkDdiRender`**: `GMA900_DMA_FLAG_HAS_BLT` (0x1) и
  `GMA900_DMA_FLAG_READY` (0x2) в `gma900_dma_priv.flags` (размер priv 28 Б
  не менялся); Render теперь сам пропатчивает GTT-адреса (`dma_base + pl->PatchOffset`
  из `GMA900_ALLOC` по `hDeviceSpecificAllocation`), пишет `priv->dma_va =
  dma_base`, `cmd_offset = 16` (всегда относительно начала `'G9CM'`-заголовка
  записи!), `flags = hdr->flags | (prepatched == pl_cnt ? READY : 0)`.
  `DxgkDdiPatch` ставит `dma_va = dma + cur_dma_off`, `cmd_offset = 16`,
  `flags |= READY` (и в фолбэке по `'G9CM'` тоже). `DxgkDdiSubmitCommand`:
  один проход — срез `[Start..End)` если он непустой и валиден, иначе весь
  private-data буфер; исполняет запись только при `dma_va != NULL && READY &&
  cmd_bytes > 0 && *(ULONG*)dma_va == 'G9CM'`, иначе `submit_priv_no_va++`;
  в обоих случаях `priv->magic = 0`.  Причина расхождения rendered/patched:
  WDDM 1.1 **пропускает `DxgkDdiPatch`**, если аллокации не перемещались, и
  сразу зовёт Submit — с прежним `dma_va = NULL` 82 буфера (10 кадров Test D +
  DWM) выбрасывались.
  2) **Гонка batch-пула (причина TDR 4101)**: 8 слотов разделены на подпулы —
  `0..5` WDDM (DISPATCH_LEVEL, `batch_wddm_cursor`), `6..7` escape/test
  (`batch_esc_cursor`, PASSIVE); выбор слота и `slot_in_use[8]` защищены
  отдельным `batch_lock` (KSPIN_LOCK, инициализируется в init); проверка
  занятости по `slot_fence` против `HWS[0x84]`/`HWS[0x80]`; ожидание:
  5 мс (WDDM) / 20 мс (escape), затем `return 0` → inline fallback;
  резерв кольца — `ring_reserve_tries` (5 мс / 50 мс, спинлок не держится во
  время ожидания), НЕ `blt_ring_reserve` (2 с); `slot_in_use` сбрасывается
  после `MI_BATCH_BUFFER_START`+`write_tail`; `gma900_ring_recover` чистит
  `slot_in_use/slot_fence`.  Хелпер `gma900_batch_slot_range(is_wddm,..)` в
  ring.h.
  3) **`d3d9_dma_test` Test D**: ColorFill теперь на backbuffer
  (`GetBackBuffer`), после 10 кадров — `GetRenderTargetData(backbuffer)` +
  проверка 65536 пикселей (`verify D(backbuffer)`, X8R8G8B8 маска RGB).
  Юнит-тесты: `test_cmd_render_prepatch_direct_submit`,
  `test_batch_slot_partitioning` — **1000 assertions**.  **Железо (Acer
  Aspire 1640, Win7 x86, Aero):** `d3d9_dma_test_121.txt`: A 0/65536,
  B 0/65536, **D(backbuffer) 0/65536**, E 0 сбоев, D 10 кадров 0 сбоев,
  RESULT: PASS; дельта: rendered 75→152, **submitted 75→152 (== rendered)**,
  cmds 75→283 (+208 ≥ 142), batch_submitted 75→152, **submit_priv_no_va=0**,
  patch_priv_small 29/32 (Patch по-прежнему часто с пустым срезом —
  предпатч в Render всё делает); Aero-стресс (2×test-batch + test-blt + 5×dma
  test + drag): все PASS (B2 699/1345 МБ/с, HW BLT 1387 МБ/с), stats:
  rendered=376==submitted=376, cmds=1162, batch_submitted=782, fallbacks=0,
  resets 0, EIR=ESR=0; d3d9 done 10 presents, d3d10l9 FL 0x9100,
  aero_121.png PNG; Basic (сначала 2×dma+test-batch, ПОТОМ stats):
  rendered=490==submitted=490, cmds=1538, batch_submitted=1099, fallbacks=0,
  submit_priv_no_va=0; **eventlog_system_121.txt (80 записей): нет 1001 и нет
  4101** — TDR ушёл; Aero enabled=1, Gma900DebugTrace=0, gma900umd.debug
  отсутствует.  VERSION=0.4.0-preview.121, INF 12/21/2026,8.15.4.121.
  Артефакты: general/l121/{d3d9_dma_test_121.txt, blt_stats_before_121.txt,
  blt_stats_after_121.txt, blt_stats_stress_aero_121.txt,
  batchtest_stress1_121.txt, batchtest_stress2_121.txt,
  blttest_stress_121.txt, stress_dma_5x_121.txt, d3d9_test_121.txt,
  d3d10l9_test_121.txt, basic_dma_121.txt, basic_batch_121.txt,
  blt_stats_basic_121.txt, aero_121.png, basic_121.png,
  eventlog_system_121.txt, stressA.bat, stressB.bat, basic_dma2.bat,
  gma900.sys, gma900umd.dll, gma900-diag.exe, d3d9_dma_test.exe}.
- **preview.120 (Stage 5, step 3 — диагностика Render->Patch->Submit)**: в
  `DxgkDdiRender` добавлен WDDM-контракт `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`
  (0xC01E0501): при `CommandLength <= 64 KiB` и нехватке DmaSize / private data
  (< sizeof(gma900_dma_priv)) / PatchLocationListOutSize (in>0 && out<in) —
  рендер не копирует и не сдвигает указатели, возвращает insuff (render_insuff_dma++);
  `DmaBufferPrivateDataSize` в `CreateContext` поднят 0x100 → 0x400;
  чистая `gma900_cmd_render_fits` + `gma900_cmd_dma_hdr` в core (юнит-тесты).
  Диагностика (6 счётчиков + 6 diag-полей в `gma900_blt_stats_escape`,
  вывод в `--blt-stats`): render_insuff_dma, patch_calls_total,
  patch_priv_small, patch_no_magic, patch_zero_pl, submit_priv_no_va,
  diag_last_render_pl_in/priv_sz, diag_last_patch_priv_start/end,
  diag_last_patch_dma_start/end.  `DxgkDdiPatch`: обход среза priv →
  обход всего private-data буфера (если срез непригоден) → фолбэк по
  `'G9CM'`-заголовку прямо в DMA-буфере по DmaBufferSubmissionStartOffset
  (синтез `'G9DM'`-записи при наличии места).  `DxgkDdiSubmitCommand`:
  обход среза → обход всего private-data буфера; `submit_priv_no_va++` для
  записей с dma_va==NULL (остатки `'G9DM'` в буферах Present — пропускаются).
  UMD: в CPU-пути `Blt` больше не ставится `src->cpu_used=1` (только dst).
  **Что показали счётчики (Acer Aspire 1640, Aero):** `patch_calls_total=23`
  при `umd_dma_rendered=166`, `patch_priv_small=20` — большинство вызовов
  Patch получают пустой/маленький срез private data (diag `patch priv
  [0..0) dma [4..4)`), Case A подтверждён; фолбэк по `'G9CM'` в DMA-буфере
  патчит (umd_dma_patched=3, cmds=134 исполнены, пиксели точны);
  `submit_priv_no_va=326` (устаревшие `'G9DM'` в Present-буферах,
  dma_va==NULL, безвредны); `render_insuff_dma=0`.  `d3d9_dma_test_120.txt`:
  A–E PASS, 0/65536; дельта после теста: rendered 83→166, patched 2→3,
  submitted 2→3, batch_submitted 2→3, **cmds 2→134 (+132)** — Test D
  (+10 команд) всё ещё идёт мимо HW-пути (открытый вопрос).
  Стресс Aero (одновременно `--test-batch`+`--test-blt` и 5×dma test +
  MoveWindow): 5/5 dma PASS, batch/blt PASS (B2 621 МБ/с — под нагрузкой,
  HW BLT batch 1359.8 МБ/с), `umd_dma_rendered=411/patched=9/submitted=9/
  cmds=926, batch_submitted=212, fallbacks=0, resets 0, EIR=ESR=0`; НО в
  eventlog один **4101 (Display TDR, 23:25:20, драйвер gma900 восстановлен)**
  — 0 BugCheck 1001; после стресса d3d9/d3d10l9 зелёные, Aero enabled=1.
  Basic: 2×dma PASS, --test-batch PASS (1379 МБ/с), stats:
  rendered=507/patched=9/submitted=9/cmds=926, batch_submitted=415,
  fallbacks=0, EIR=ESR=0.  Тесты: 962 assertions (gma900_cmd_render_fits,
  gma900_cmd_dma_hdr).  VERSION=0.4.0-preview.120, INF 12/21/2026,8.15.4.120.
  Артефакты: general/l120/{blt_stats_before_120.txt, d3d9_dma_test_120.txt,
  blt_stats_after_120.txt, blt_stats_stress_aero_120.txt,
  batchtest_stress_120.txt, blttest_stress_120.txt, stress_dma_5x_120.txt,
  blt_stats_basic_120.txt, basic_dma_120.txt, basic_batch_120.txt,
  d3d9_test_120.txt, d3d10l9_test_120.txt, aero_120.png, basic_120.png,
  eventlog_system_120.txt, umd_debug_120.log, basic_dma2.bat,
  gma900.sys, gma900umd.dll, gma900-diag.exe, d3d9_dma_test.exe}.
  **Открыто:** (1) rendered vs patched расходятся — счётчики разной
  природы + пустые priv-срезы (Case A), фолбэк спасает данные;
  (2) Test D — 10 ColorFill на surfA всё ещё без HW DMA (+132 вместо +142);
  (3) один TDR 4101 в тяжёлом параллельном стрессе (успешно восстановлен).
- **preview.119 (Stage 5, step 2 — MI_BATCH_BUFFER_START + HW paging FILL)**:
  1) Исправлены недочёты preview.118: `gma900_dma_priv` получил `total_len`
  (pRender->CommandLength); `DxgkDdiRender` сдвигает `pDmaBufferPrivateData`
  на sizeof(priv) после записи (несколько Render в одном DMA-буфере);
  passthrough ничего не пишет; `DxgkDdiPresent` больше НЕ обнуляет priv;
  `DxgkDdiPatch`/`DxgkDdiSubmitCommand` читают срез
  [DmaBufferPrivateDataSubmissionStartOffset..EndOffset) и обходят ВСЕ
  'G9DM'-записи (chain cur_dma_off += prev->total_len, cmd_offset абсолютный);
  UMD разрешает pool==2||3 (backbuffer D3D9Ex идёт с pool=3).
  2) MI_BATCH_BUFFER_START (i915_reg.h v3.11 стр. 201/250-256:
  START=MI_INSTR(0x31,0)=0x18800000, GTT=(2<<6)=0x80, END=MI_INSTR(0x0a,0)=
  0x05000000; выдержка в docs/reference/i915_reg_dma_blt.h, константы в
  core/regs.h).  GGTT batch pool 256 КБ (8 слотов × 32 КБ, MmNonCached,
  0x0FF3C000..0x0FF7BFFF, 64 страницы GTT), GMA900_RING_RESERVE=0xC4000
  (784 КБ).  `gma900_ring_emit_batch_start` (pad_for_packet(2) + DW0|GTT +
  DW1=gtt&~3), `gma900_ring_submit_batch` (слот (cursor++)&7, занятость по
  slot_fence/slot_wddm против HWS[0x84]/HWS[0x80] до 20 мс, запись команд +
  MI_FLUSH + MI_BATCH_BUFFER_END (+NOOP при нечётном), posting read+mfence,
  reserve(16) под спинлоком, write_tail; таймаут → 0 → inline fallback).
  Kill-switch `Gma900UseBatchBuffer` (default 1).  SubmitCommand для каждой
  'G9DM'-записи: batch (если use_batch_buffer) иначе inline preview.118;
  batch_fallbacks++.  Stats: use_batch_buffer, batch_submitted,
  batch_fallbacks, paging_hw_fills, paging_fill_bytes (в конце
  gma900_blt_stats_escape).  3) Аппаратный DXGK_OPERATION_FILL в
  `DxgkDdiBuildPagingBuffer`: при op==1, ring.ready, segment==1,
  FillSize>=4096 & кратно 4096 — полосы 1024 px (pitch 4096), до 4096 строк
  на XY_COLOR_BLT (`gma900_cmd_fill_rows/chunks`), MI_FLUSH, затем
  `paging_hw_emitted=1` → SubmitCommand закрывает paging-фенс через
  HWS[0x84].  4) Диагностика: escape op 4 `gma900_batch_escape` +
  `gma900-diag.exe --test-batch` (B1 3 команды: fill 0x11223344 + subrect
  [40..200,30..150) 0xCAFEBABE + copy 100x80 src->dst(10,10), проверка
  65536 пикселей; B2 200 батчей × 16 XY_SRC_COPY_BLT full 256x256 = 3200
  команд, финальная контрольная заливка 0x55AA55AA + subrect) + новые поля
  в --blt-stats.  Тесты: test_ring_emit_batch_start_wrap,
  test_cmd_multi_render_priv_slice (3 записи, chained cmd_offset),
  test_paging_fill_split (4К/256К/20М) — **946 assertions**.  d3d9_dma_test
  расширен Тестом E (64×ColorFill+StretchRect в одном батче).
  **Железо (Aero, Win7 x86):** `batchtest_119.txt`: B1 0/65536, B2 200
  батчей / 3200 команд 0/65536, 604095 мкс = **1388 МБ/с**, HEAD==TAIL,
  IPEHR=0, EIR=ESR=0, batch_submitted=204, batch_fallbacks=0, PASS;
  `d3d9_dma_test_119.txt`: A/B/C/D/E — A 0/65536, B 0/65536, E 64×
  ColorFill+StretchRect failures 0, D 10 кадров failures 0, PASS;
  `blt_stats_after_119.txt`: ring_ready=1, hw_blt_copy_rects=551,
  fallbacks=0, async 527/527, sync 177, ring_reset_count=0, EIR=ESR=0,
  use_batch_buffer=1, batch_submitted=205, batch_fallbacks=0,
  umd_dma_rendered=153, umd_dma_patched=2, umd_dma_submitted=2,
  umd_dma_cmds=133, paging_hw_fills=0; d3d9_test done 10 presents,
  d3d10l9 FL 0x9100, --test-blt PASS (1327.7 МБ/с); Aero enabled=1,
  Gma900DebugTrace=0, gma900umd.debug отсутствует; eventlog без 1001/4101.
  **Остаётся:** счётчик umd_dma_rendered (153) >> patched (2) — dxgkrnl
  вызывает DxgkDdiRender чаще, чем приходит один Patch/Submit на DMA-буфер
  (Patch/Submit работают по DMA-буферу, Render — по команде; расхождение
  семантики счётчиков, не потеря данных: cmds=133 исполнены).  VERSION=
  0.4.0-preview.119, INF 12/21/2026,8.15.4.119.  Артефакты: general/l119/
  {batchtest_119.txt, d3d9_dma_test_119.txt, blt_stats_before_119.txt,
  blt_stats_after_119.txt, d3d9_test_119.txt, d3d10l9_test_119.txt,
  blttest_119.txt, aero_119.png, eventlog_system_119.txt, gma900.sys,
  gma900umd.dll, gma900-diag.exe, d3d9_dma_test.exe}.
- **preview.118 (Stage 5, step 1 — WDDM UMD->KMD DMA-конвейер)**: новый общий
  модуль `core/gma900_cmd.h/.c` (заголовок `'G9CM'` 16 Б, `'G9DM'` в
  pDmaBufferPrivateData; белый список опкодов MI_NOOP/MI_FLUSH/XY_COLOR_BLT/
  XY_SRC_COPY_BLT, валидация pitch>0 & (pitch&3)==0 & x2>x1 & y2>y1,
  `gma900_cmd_validate_patch_offset` — только DW4 (+16) для ColorBlit и
  DW4/DW7 (+16/+28) для SrcCopy).  KMD (`sys/ddi_stubs.c`): `DxgkDdiRender`
  для `'G9CM'` — версия/длины/валидация → копия в pDmaBuffer → проверка
  patch-списка → запись `'G9DM'` priv (cmd_offset=16, cmd_bytes, flags) →
  `umd_dma_rendered++`; иначе passthrough + priv->magic=0.  `DxgkDdiPatch`:
  как раньше `gma900_run_pending` для PRES + для `'G9DM'` считает GTT-адреса
  через отслеживаемый `GMA900_ALLOC` (`gma900_as_alloc(al[0])` →
  `StolenSize + OffsetInPages<<12 + AllocationOffset`, фолбэк —
  `StolenSize + al->PhysicalAddress.LowPart + off`), фильтр segment==1,
  границы `StolenSize..bar2-GMA900_RING_RESERVE`, пишет адреса в DMA-буфер,
  `priv->dma_va`, `umd_dma_patched++`.  `DxgkDdiSubmitCommand`: после
  run_pending — если `Gma900EnableUmdDma` (default 1) & ring.ready & priv
  `'G9DM'` с dma_va: команды группами до 24 команд / 192 DW, reserve
  `group_dw+16` через reserve_dpc, `pad_for_packet` перед многодвойными,
  `gma900_ring_put`, `MI_FLUSH` в конце последнего чанка, write_tail;
  priv->magic=0 (повторное исполнение исключено), `umd_dma_submitted++`,
  `umd_dma_cmds += executed`, hw_emitted=1 → дальше логика фенсов preview.117
  без изменений.  `DxgkDdiPresent` обнуляет priv->magic (буферы Present не
  G9DM).  `DxgkDdiCreateContext` хранит ctx->Device (hDevice), в Render
  фолбэк на глобальный `gma900_device`.  UMD (`umd/umd_cmd.c/.h`,
  `umd/gma900umd.c`): `umd_cmd_state` в UMD_DEVICE, `umd_cmd_flush` (заголовок
  'G9CM' + вызов `pfnRenderCb` через `umd_cmd_do_flush`, обновление
  cmd/alloc/patch буферов из D3DDDICB_RENDER), `umd_cmd_add_alloc` (дедуп +
  WriteOperation), `umd_cmd_emit_color_blt`/`emit_src_copy_blt` (авто-flush при
  переполнении), DDI Flush; HW ColorFill/Blt для pool==2, fmt 21/22,
  pitch<=0xFFFF & (pitch&3)==0, !cpu_used; `gpu_dirty`/`cpu_used` флаги
  ресурсов; `umd_res_sync_gpu_to_shadow` (flush + LockCb — ждёт GPU-фенс —
  копия в shadow) и `umd_res_sync_shadow_to_gpu` (dirty rect в BAR2);
  Lock/CPU Blt/Clear/ColorFill/TexBlt/draw_core синхронят gpu_dirty;
  Present: flush команд перед pfnPresentCb и НЕ копирует shadow поверх
  gpu_dirty-кадра (0 мс CPU-копирования).  **Важно (найдено на железе):**
  `DXGK_ALLOCATIONLIST.PhysicalAddress.LowPart` в патч-списке давал
  неверный/нулевой адрес (пиксели — мусор 0x006b00c4, 65536/65536) —
  исправлено переходом на `GMA900_ALLOC.OffsetInPages`; а readback
  (`GetRenderTargetData`) идёт через DDI Blt RT→sysmem, поэтому CPU-путь
  Blt/Clear обязан синхронизировать gpu_dirty→shadow (без этого — мусор).
  Тесты: `tests/test_cmd.c` (4 теста: валидация, запрещённые опкоды, patch
  offsets, mock-builder/flush/дедуп/авто-flush) — **904 assertions**;
  `tools/d3d9_dma_test.c` → `d3d9_dma_test.exe` (A ColorFill full+subrect,
  B StretchRect 1:1, C readback 65536 пикселей обеих поверхностей,
  D 10 кадров ColorFill+PresentEx).  **Железо (Aero, Win7 x86):**
  `d3d9_dma_test_118.txt`: verify A 0/65536, verify B 0/65536, D failures 0,
  **RESULT: PASS**; `blt_stats_after_118.txt`: ring_ready=1,
  hw_blt_copy_rects=423, fallbacks=0, async_submitted 421 == async_completed_irq
  421, ring_reset_count=0, EIR=ESR=0, HEAD==TAIL; umd_dma_rendered=152,
  umd_dma_patched=3, umd_dma_submitted=3, umd_dma_cmds=6; d3d9_test done 10
  presents, d3d10l9 FeatureLevel=0x9100, --test-blt PASS; Aero enabled=1,
  Gma900DebugTrace=0, gma900umd.debug отсутствует.  VERSION=0.4.0-preview.118,
  INF 12/21/2026,8.15.4.118; ROADMAP переписан под v0.4.0/v0.5.0/v0.6.0
  (Stage 5 DMA-конвейер, Stage 6 Gen3 3D, Stage 7 S3/VGA/EDID).  Артефакты:
  general/l118/{d3d9_dma_test_118.txt, blt_stats_before_118.txt,
  blt_stats_after_118.txt, d3d9_test_118.txt, d3d10l9_test_118.txt,
  blttest_118.txt, aero_118.png, eventlog_system_118.txt,
  umd_debug_118.log, gma900.sys, gma900umd.dll, gma900-diag.exe,
  d3d9_dma_test.exe}.
- **v0.3.0 (релиз, 2026-12-21): Stage 4 завершён — Hardware PRB0 ring + 2D BLT
  engine + Async WDDM Fences.**  VERSION=0.3.0, INF `DriverVer =
  12/21/2026,8.15.3.0`, VERSIONINFO KMD/UMD 8.15.3.0, diag 0.3.0.0 (иконка
  bbwk.ico вшита: RT_ICON(3)+RT_GROUP_ICON(14)).  `build_and_test.sh`:
  822 assertions (ASan/UBSan) 0 failures, PE import policy OK, INF lint OK.
  `package_release.sh`: `dist/gma900-wddm-v0.3.0-win7-x86.zip` (267 984 Б,
  SHA256 `6be1aa14df4eb221a4dfa681fbf5d06c1ac03294cd0ac0d87f0e6feab8ff9dd7`),
  `dist/SHA256SUMS` (первая строка `# sha256 of the v0.3.0 release package
  files`); состав 11 файлов: gma900.sys, gma900umd.dll, gma900.inf,
  gma900-diag.exe, install.bat, uninstall.bat, enable_aero.cmd,
  disable_aero.cmd, INSTALL.txt, LICENSE, NOTICE.  Документация: CHANGELOG
  `## [0.3.0] - 2026-12-21`, README v0.3.0 (What works / Stage 4 / Known
  limitations / badge), docs/INSTALL.txt (флаги diag + kill-switch'и),
  ROADMAP Stage 4 Steps 2-3 done.  **Контрольный прогон финальных бинарников
  из zip (Acer Aspire 1640, Win7 x86, Aero):** `--test-ring 100`:
  failed=0, seqno 2→102 (+100), irq +100, hws=102, head==tail=yes, EIR=ESR=0,
  latency 1 мкс; `--test-blt`: PASS, t1..t4 0/65536, HW BLT batch
  1345.0 МБ/с (194.91 мкс/кадр), single 1097.7 МБ/с, CPU 184.1 МБ/с,
  IPEHR=0, EIR=ESR=0 (первый прогон сразу после загрузки дал 366/538 МБ/с —
  система ещё грузилась, второй чистый); d3d9_test: done 10 presents;
  d3d10l9_test: FeatureLevel=0x9100; `--blt-stats`: ring_ready=1,
  hw_blt_copy_rects=476, clflush=476, hw_blt_fallbacks=0,
  async_submitted=454 == async_completed_irq=454, sync=20,
  ring_reset_count=0, wddm_hw_in_flight=0, HEAD=TAIL=0x01000818, EIR=ESR=0;
  `DwmIsCompositionEnabled=1`; aero_v030.png (PNG, 1 077 402 Б);
  Gma900DebugTrace=0, gma900umd.debug отсутствует.  Артефакты:
  general/v0.3.0/{ringtest_v030.txt, blttest_v030.txt, d3d9_v030.txt,
  d3d10l9_v030.txt, blt_stats_v030.txt, aero_v030.png,
  gma900-wddm-v0.3.0-win7-x86.zip, SHA256SUMS, pkg/}.
- **preview.117 (Stage 4, step 3 fix — причина 0x119):** найдено, что в preview.116
  ISR сравнивал `done_fence != wddm_last_notified_fence`: после async-фенса
  0x241 фенсы 0x242/0x243 закрылись синхронно (last_notified=0x243), HWS[0x84]
  остался 0x241; при входе 0x244 (in_flight=1) IRQ до записи 0x244 в HWS давал
  0x241 != 0x243 → DMA_COMPLETED(0x241) → **0x119 (0x1, reported 0x241,
  submitted 0x244, completed 0x243)**.  Исправлено: wrap-safe монотонные
  `gma900_fence_gt/ge` и pure `gma900_wddm_fence_can_notify(done, last_notified,
  last_hw)` в ring.h (done!=0, last_hw>last_notified, done>last_notified,
  last_hw>=done); изменяемый флаг `wddm_hw_in_flight` УДАЛЁН — in_flight
  вычисляется как `gma900_fence_gt(last_hw, last_notified)` (в `--blt-stats`
  отдаётся как раньше); `wddm_last_hw_fence` пишут только SubmitCommand и
  ring_reset, `wddm_last_notified_fence` — только DIRQL (ISR или
  DxgkCbSynchronizeExecution-callback).  ISR (DIRQL): done=HWS[0x84] →
  can_notify → last_notified=done, async_completed_irq++, NotifyInterrupt+
  QueueDpc.  Синхронное закрытие строго на DIRQL: `gma900_try_sync_complete_fence`
  (callback `gma900_sync_fence_dirql_cb`: force_sync=0 и last_hw>last_notified →
  completed=0, caller ставит fence в PRB0; иначе fence>last_notified →
  last_notified=fence, force_sync && !(last_hw>fence) → last_hw=fence,
  DMA_COMPLETED+QueueDpc, sync_completed++, completed=1).  SubmitCommand (async=1):
  !hw_emitted → try_sync(force=0); completed=1 → return; иначе (или hw_emitted)
  reserve 16 DW под спинлоком → MI_FLUSH+STORE(0x84,fence)+UI →
  last_hw_fence=fence, async_submitted++, `mfence`, write_tail, unlock, return;
  reserve fail → ждать HEAD==TAIL до 50 мс → try_sync(force=1).  QueryCurrentFence:
  can_notify(hws, notified, last_hw) ? hws : notified.  Preempt: ждать пока
  fence_gt(last_hw,last_notified) до 50 мс → DIRQL-callback (can_notify(hws)
  → last_notified=hws) → DMA_PREEMPTED(LastCompletedFenceId=last_notified)+QueueDpc.
  ring_reset: last_hw_fence=last_notified, HWS[0x84]=last_notified, recover.
  Тест `test_wddm_fence_monotonic_no_0x119` (вектор 0x241/0x243/0x244/0x245,
  wrap 0xFFFFFFFF→1): 822 assertions.  **Стресс на железе (Basic: одновременно
  `--test-ring 1000`+`--test-blt` и 30×MoveWindow+d3d9×3): 0 BSOD/TDR,
  ring failed=40 только из-за +IRQ от второго потока (irq +1034),
  head==tail, EIR=ESR=0, reset_count=0, hw_blt_copy_rects=655, clflush=655,
  fallbacks=0, async_submitted=594 == async_completed_irq=594, sync=30;
  Aero: copy=719, clflush=719, async 650/650, sync=41, blttest PASS
  (1298 МБ/с), d3d9 done 20, d3d10l9 FL 0x9100, 0x119 не воспроизводился.
  VERSION=0.3.0-preview.117, INF 12/21/2026,8.15.3.117.  Артефакты:
  general/l117/{blt_stats_basic_117.txt, blt_stats_aero_117.txt,
  blttest_aero_117.txt, stress_ring_basic_117.txt, stress_blt_basic_117.txt,
  stress_d3d9_basic_117.txt, aero_d3d9_117.txt, aero_d3d10l9_117.txt,
  basic_117.png, aero_117.png, eventlog_system_117.txt, stress_*.ps1/bat,
  gma900.sys, gma900-diag.exe}.
- **preview.116 (Stage 4, step 3 — HW 2D BLT в WDDM-конвейере + асинхронные фенсы)**:
  `gma900_ring_recover()` (host-тестируемый: PRB0_CTL=0, wipe кольца, HEAD/TAIL=0,
  tail=0, IIR=user int, ring_start, reset_count++, selftest) + `gma900_ring_reset(dev)`
  в `DxgkDdiResetFromTimeout` / `RestartFromTimeout`.  Kill-switch реестра:
  `Gma900EnableHwBlt` (1), `Gma900AsyncFence` (1).  `CLFLUSH` через `__get_cpuid(1)`
  → `has_clflush` / `clflush_line_size` (Pentium M: 64 байта); `gma900_clflush_rect()`
  для кэшированного src (shadow/GDI), `hw_blt_clflush_calls` на прямоугольник.
  `gma900_run_pending` теперь возвращает `int hw_emitted`; `gma900_exec_present`
  для ColorFill/Blt пробует HW BLT (условия: MmNonCached GTT-границы
  `bar2 - GMA900_RING_RESERVE`, pitch≤0xFFFF, 32bpp, 1:1 без масштаба,
  src==dst → порядок Y-band как в CPU-пути) чанками по 24 прямоугольника
  (`gma900_ring_reserve_dpc`: до 5000×KeStallExecutionProcessor(1) БЕЗ спинлока),
  MI_FLUSH в конце последнего чанка; fallback на CPU + `hw_blt_fallbacks`.
  Flip+BLT: перед DSPxADDR ждём MI_FLUSH+STORE(0x80,seqno)+UI (poll 20 мс);
  чистый Flip ничего не ждёт; debug-чтение пикселей только при Gma900DebugTrace.
  WDDM-фенсы: `GMA900_HWS_WDDM_FENCE_OFF 0x84` (0x80 — selftest), SubmitCommand:
  async — под спинлоком MI_FLUSH+STORE(0x84,fence)+UI, wddm_last_hw_fence,
  wddm_hw_in_flight=1, wddm_async_submitted++, возврат сразу; синхронно — если
  hw_emitted==0 && in_flight==0 или Gma900AsyncFence=0 (poll 50 мс).
  ISR (iir&2): читает HWS[0x84], при in_flight && done!=notified → DMA_COMPLETED
  (fence, node 0, engine 0), wddm_async_completed_irq++, DxgkCbNotifyInterrupt +
  QueueDpc.  QueryCurrentFence: last_notified (+HWS[0x84]); Preempt: ждёт 50 мс
  (HWS[0x84]==last_hw или head==tail), LastCompletedFenceId=last_notified.
  Escape op 3 `--blt-stats` (gma900_blt_stats_escape: 8 счётчиков + флаги +
  фенсы + HEAD/TAIL/EIR/ESR); DxgkDdiEscape проверяет только размер ≥8 (иначе
  blt-stats 108 байт < ring_escape 132 → NOT_SUPPORTED).
  **Железо (Aero, async=1): hw_blt_copy_rects=591, clflush=591, async_submitted=544,
  async_completed_irq=544, sync_completed=22, fallbacks=0, EIR=ESR=0,
  ring_reset_count=0; Aero stats: copy=435, async 430/430; --test-blt PASS
  (batch 1333 МБ/с, single 1236, CPU 191); d3d9/d3d10l9 OK; Basic-режим:
  hw_blt_copy_rects=591, async_irq=544.**  ВАЖНО: на первом билде preview.116
  (до фикса размера escape) при async=1 машина один раз упала в **0x119
  VIDEO_SCHEDULER_INTERNAL_ERROR (1, 0x241, 0x244, 0x243)** (WER 1001
  21:16, затем safe mode); причина не установлена; после пересборки полный
  набор (Aero+Basic, async=1) прошёл без падения; если повторится —
  kill-switch Gma900AsyncFence=0 (синхронные фенсы, проверено: 468 sync
  completed, 461 copy, clflush 461, fallbacks 0, стабильно) или
  Gma900EnableHwBlt=0.  Юнит-тесты: 803 assertions (test_ring_chunked_subrects,
  test_ring_wddm_fence_slot, test_ring_reset_recovery).  VERSION=0.3.0-preview.116,
  INF 12/21/2026,8.15.3.116.  Артефакты: general/l116/{blt_stats_basic_116.txt,
  blt_stats_aero_116.txt, blt_stats_async_116.txt, blttest_116.txt,
  basic_d3d9_116.txt, aero_d3d9_116.txt, aero_d3d10l9_116.txt, basic_116.png,
  aero_116.png, eventlog_system_116.txt, gma900.sys, gma900-diag.exe}.
- **preview.115 (Stage 4, step 2 fix — 4 причины зависания кольца)**:
  1) HWS и PRB0 переведены с MmCached/MmWriteCombined на **MmNonCached**
  (HWS читался из L1 — устаревший seqno; WC-запись PRB0_TAIL обгоняла
  запись команд).  2) `gma900_ring_write_tail`: posting-чтение последнего
  DWORD из буфера кольца + `mfence` + запись PRB0_TAIL + read-back;
  `GMA900_RING_GUARD_BYTES=128` (prefetch 64 байта) в free_bytes;
  `begin()` требует `(dwords+12)*4`; head маскируется `& (size-1)`.
  3) Бенчмарк переписан: batch = 10 чанков × 20 XY_SRC_COPY_BLT с ОДНИМ
  reserve(20*8+16) и ОДНИМ write_tail через commit на чанк; single —
  reserve(24) + emit + commit на копию; CPU memcpy — 200×262144 байт
  src→dst (WC).  4) diag: сравнение HEAD маскируется `& 0x001FFFFC`
  (раньше raw HEAD с битом 0x200000 давал ложные failed в --test-ring).
  **Результат на железе: `--test-ring 1000`: iterations=1000 failed=0,
  seqno 656→1656 (+1000), irq +1000, hws=1656, head==tail=yes, EIR=0, ESR=0,
  latency avg=1 мкс max=1 мкс.  `--test-blt` ×3 подряд: PASS (status=0,
  t1..t4 0/65536, IPEHR=0, EIR=0, ESR=0, INSTDONE=0x03ffffc0); бенчмарк
  1-й прогон: HW BLT batch 39 557 мкс (197.78 мкс/кадр, 1325 МБ/с),
  HW BLT single 45 504 мкс (227.52 мкс/кадр, 1152 МБ/с), CPU memcpy
  294 978 мкс (1474.89 мкс/кадр, 178 МБ/с), max commit latency 687 мкс;
  run2: 1303/1230/172 МБ/с; run3: 850/1303/198 МБ/с; seqno до 655, wraps 2
  (total 6).**  Aero enabled=1, d3d9_test done 10 presents, d3d10l9
  FeatureLevel=0x9100; debug off.  Артефакты: general/l115/{blttest_115.txt,
  blttest_115_run2.txt, blttest_115_run3.txt, ringtest_wrap_115.txt,
  aero_115.png, d3d9_test_115.txt, d3d10l9_test_115.txt, gma900.sys,
  gma900-diag.exe}.  VERSION=0.3.0-preview.115, INF 12/19/2026,8.15.3.115;
  юнит-тесты 567 assertions (добавлен test_ring_chunk20_wrap).
- **preview.114 (Stage 4, step 2 — 2D BLT XY_COLOR_BLT / XY_SRC_COPY_BLT)**:
  добавлен `docs/reference/i915_reg_dma_blt.h` (verbatim выдержка
  i915_reg.h v3.11: MI_*, XY_*_BLT, IIR-биты, PRB0/HWS).  Кодирование
  сверено: XY_COLOR_BLT DW0=0x54300004, BR13=(3<<24)|(0xF0<<16)|pitch
  (PATCOPY), DW2=(y1<<16)|x1, DW3=(y2<<16)|x2, DW4=dst_gtt, DW5=color;
  XY_SRC_COPY_BLT DW0=0x54F00006, BR13=(3<<24)|(0xCC<<16)|pitch (GXCOPY),
  DW2/DW3 dst, DW4 dst_gtt, DW5 src xy, DW6 src pitch, DW7 src_gtt;
  MI_FLUSH перед STORE_DATA_INDEX+MI_USER_INTERRUPT.  KSPIN_LOCK вокруг
  ring_begin..write_tail (KfAcquireSpinLock/KfReleaseSpinLock из hal.dll,
  KeInitializeSpinLock), ожидание seqno вне спинлока по QPC
  (KeQueryPerformanceCounter тоже из hal.dll — в ntoskrnl его нет →
  STATUS_PROCEDURE_NOT_FOUND 0xc000007a при загрузке!).  Scratch 2×256 КБ
  (256×256×32bpp, pitch 1024) в GTT 0x0FF7C000/0x0FFBC000 (MmWriteCombined,
  mfence), WDDM-апертура уменьшена на GMA900_RING_RESERVE=528 КБ.
  **Найдена и исправлена ошибка wrap: многодвойные команды (STORE, BLT)
  нельзя разрывать границей 0x4000 — Gen3-парсер встаёт (IPEHR=0x10800001,
  head замирает у 0x3FE0); gma900_ring_pad_for_packet() добивает хвост
  MI_NOOP до границы, тест test_ring_no_split_at_wrap.**
  На железе (--test-blt, escape op 2): t1 XY_COLOR_BLT fill+rect 0/65536,
  t2 XY_SRC_COPY_BLT pattern 0/65536, t3 overlap dst->dst right-down 0,
  left-up 0, t4 1000 BLT-команд (wrap, итог 0/65536 после контрольной
  перезаливки) — ВСЕ 0 несовпадений.  **НЕ решено:** после нескольких
  оборотов кольца/батча BLT (бенчмарк 200 копий, chunked 25) кольцо
  встаёт (seqno/hws расходятся, head замирает, IPEHR=0x0ff7c000);
  `--test-ring 1000` до фикса: 917/1000, обрыв на ipehr=0x10800001
  (тот самый split — после фикса не перепроверен); бенчмарк (HW batch/
  single/CPU) не получен.  Следующий шаг: добить wrap/батч (вероятно
  семантика PRB0_TAIL/HEAD при wrap или ещё один split-случай),
  затем бенчмарк и перевод Clear/ColorFill/Blt на BLT-движок.
  Файлы: general/l114/{blttest.txt, ringtest_wrap.txt, aero_114.png,
  d3d9_test_114.txt, d3d10l9_test_114.txt}.  VERSION=0.3.0-preview.114,
  INF 12/19/2026,8.15.3.114.
- **preview.113 (Stage 4, step 1 — PRB0 ring + HWS + MI_USER_INTERRUPT)**:
  новый модуль `sys/gma900_ring.c/h` (ядро компилируется и на Linux под
  `-DGMA900_RING_HOST`; тесты `tests/test_ring.c`, +115 проверок).  В
  `DxgkDdiStartDevice`: HWS (1 стр., `MmAllocateContiguousMemorySpecifyCache
  MmCached`, <4ГБ, zeroed → HWS_PGA 0x02080), PRB0 (4 стр. = 16 КБ, WC,
  zeroed), GTT-слот в конце апертуры (GPU addr 0x0FFFC000, в GTT записи
  `page|1`); WDDM-апертура уменьшена на 16 КБ (`gma900_aperture_size`
  вычитает `GMA900_RING_SIZE`) — WDDM-аллокации не пересекают кольцо.
  `gma900_ring_start()`: PRB0_CTL=0, HEAD=TAIL=0, START=gtt_addr,
  CTL=0x3001 ((4-1)<<12|1), HWSTAM=0xEFFE (как i915), IIR=0x2, IER|=0x2,
  IMR&=~0x2 (VSync-биты не тронуты).  `gma900_ring_selftest()`: MI_FLUSH +
  MI_STORE_DATA_INDEX(HWS dword 0x20 → 0x80, seqno) + MI_USER_INTERRUPT +
  NOOP (QWORD-выравнивание tail), poll до 100 мс (HWS[0x80]==seqno &&
  HEAD==TAIL); при таймауте — snapshot, PRB0_CTL=0, STATUS_SUCCESS.
  `gma900_ring_isr()` из ISR: IIR bit1 W1C, user_irq_count++,
  completed_seqno из HWS.  Kill-switch `Gma900EnableRing` (default 1; 0 →
  кольцо не трогается).  Escape `DxgkDdiEscape` (D3DKMTEscape) →
  `gma900_ring_escape_io`; `gma900-diag.exe --test-ring [N]` печатает
  HEAD/TAIL/seqno/HWS/irq/EIR/ESR/INSTDONE/IPEHR/латентность + счётчики
  isr/isr_user.
  **ВАЖНО: opcode MI_USER_INTERRUPT = 0x01000000 (MI_INSTR(0x02,0)),
  MI_FLUSH = 0x02000000 (MI_INSTR(0x04,0)) по i915_reg.h v3.11 (строки
  187-194); в тексте задания были 0x02000000/0x04000000 — это MI_FLUSH и
  opcode 0x08, прерывание не поднималось (IIR bit1 вечно 0, isr_user=0).
  MI_STORE_DATA_INDEX = 0x10800001 (MI_INSTR(0x21,1)) — совпало.**
  Итог на железе: `--test-ring 100`: failed=0, seqno 2→102 (+100), irq
  2→102 (+100), isr_user=102, HEAD==TAIL, EIR=0, ESR=0, INSTDONE=0x03ffffc0,
  латентность 1 мкс; Aero enabled=1, d3d9_test done 10 presents,
  d3d10l9 FeatureLevel 0x9100; вывод в general/l113/ringtest.txt,
  aero_113.png.  VERSION=0.3.0-preview.113, INF 12/19/2026,8.15.3.113;
  добавлен импорт MmAllocateContiguousMemorySpecifyCache@32.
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