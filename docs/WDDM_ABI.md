# Проверка ABI WDDM 1.1 перед снятием «предохранителя»

## Зачем это нужно

`sys/wddm_compat.h` содержит реконструкцию структур WDDM 1.1 (`DRIVER_INITIALIZATION_DATA`,
`DXGKRNL_INTERFACE`, `DXGK_DEVICE_INFO`, `DXGK_CHILD_DESCRIPTOR`, `DXGK_CHILD_STATUS`).
Заголовок `d3dkmddi.h` является частью WDK, не распространяется вместе с проектом и
отсутствует в MinGW-w64, поэтому в Linux-песочнице его не с чем сверить.

Ошибка в раскладке этих структур означает, что `dxgkrnl` вызовет не тот указатель на
функцию — это BSOD на этапе инициализации видео. Поэтому по умолчанию драйвер собран с
`GMA900_WDDM_ABI_CONFIRMED=0`: он компилируется и линкуется, но `DriverEntry` **не вызывает**
`DxgkInitialize` и возвращает `STATUS_NOT_IMPLEMENTED` (драйвер не загружается, BSOD
невозможен).

## Что именно нужно сверить

Для каждого пункта: собрать маленький exe/dll с реальными заголовками WDK и распечатать
`sizeof`/`offsetof`, затем сравнить с ожидаемым в `sys/wddm_compat.h`.

| Структура | Поля, критичные для нас | Ожидание (x86) |
| --- | --- | --- |
| `DRIVER_INITIALIZATION_DATA` | `Version` = `DXGKDDI_INTERFACE_VERSION_WIN7` (0x2005); порядок `DxgkDdiAddDevice`, `StartDevice`, `StopDevice`, `RemoveDevice`, `DispatchIoRequest`, `InterruptRoutine`, `DpcRoutine`, `ResetDevice`, `Unload`, `QueryChildRelations`, `QueryChildStatus`, `QueryDeviceDescriptor`, ... | `Version` по смещению 0, далее массив указателей |
| `DXGKRNL_INTERFACE` | `Size`, `Version`, `DeviceHandle`, `DxgkCbAcquirePostDisplayOwnership`, `DxgkCbGetDeviceInformation` | порядок колбэков сверить построчно |
| `DXGK_DEVICE_INFO` | `TranslatedResourcesList`, `VendorId`, `DeviceId`, `SubSystemId`, `SubSystemVendorId`, `RevisionId` | смещения полей |
| `DXGK_CHILD_DESCRIPTOR` | `ChildDeviceType`, `ChildCapabilities`, `AcpiUid`, `ChildUid` | размер элемента массива |
| `DXGK_CHILD_STATUS` | `Type`, `ChildUid`, `HotPlug.Connected` | размер объединения |

Дополнительно проверить:

- [ ] `DXGKDDI_INTERFACE_VERSION_WIN7 == 0x2005` (в публичной документации Microsoft
      «WDDM DDI interface versions»; в репозитории значение зафиксировано в
      `sys/wddm_compat.h`).
- [ ] `DRIVER_INITIALIZATION_DATA.Version` должен быть именно 0x2005, а не 0x1053/0x1052
      (Vista/SP1) — иначе `DxgkInitialize` вернёт `STATUS_INVALID_PARAMETER`.
- [ ] Полный список DDI, которые `dxgkrnl` вызывает у WDDM 1.1-драйвера, шире, чем
      зарегистрированный в Stage 1 набор. Для «настоящего» драйвера нужно добавить
      `DxgkDdiCreateDevice`, `DxgkDdiCreateAllocation`, `DxgkDdiPresent`, `DxgkDdiRender`,
      `DxgkDdiBuildPagingBuffer`, `DxgkDdiSetPowerState` и др. (Stage 2/3). Незаполненные
      (NULL) слоты `dxgkrnl` вправе считать «не поддерживается», но набор обязательных
      DDIs зависит от версии интерфейса — сверить с WDK.
- [ ] `MmMapIoSpace` и `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG` действительно
      импортируются из `ntoskrnl.exe` под теми именами, что в `sys/imports/*.def`
      (проверяется `objdump -p gma900.sys`).

## Как снять предохранитель

1. Установить WDK (для Win7 — WDK 7.1; подойдёт и WDK 8.1 с target Win7).
2. Собрать драйвер с реальными заголовками:

   ```sh
   CROSS_CC_X86=/path/to/wdk/bin/x86/amd64/cl.exe ...   # либо mingw + WDK include
   ./scripts/build_and_test.sh
   # вручную:
   i686-w64-mingw32-gcc -DGMA900_USE_WDK=1 -DGMA900_WDDM_ABI_CONFIRMED=1 \
       -I"$WDK/inc" -I"$WDK/inc/ddk" ...
   ```

   При `GMA900_USE_WDK=1` `sys/wddm_compat.h` не определяет ничего своего, а включает
   официальные `<d3dkmddi.h>` / `<d3dkmdt.h>`.
3. Убедиться, что прототипы `vidpn.c` совпадают с WDK (в compat-режиме аргументы VidPN
   объявлены как `const VOID *`). При сборке с WDK компилятор проверит это сам.
4. Подписать `gma900.sys` тестовым сертификатом, включить `TESTSIGNING ON`, загрузиться и
   снять лог `DbgPrint` через DbgView.
5. Только после успешной загрузки без BSOD зафиксировать в `STATE.md`, что ABI подтверждён.

## Если сомнения остались

Безопасная альтернатива — не снимать предохранитель, а реализовать Stage 1 как
**KMDOD** (`DxgkInitializeDisplayOnlyDriver`) для Windows 8+, где структуры проще и
проверяемы. Для Windows 7 этот путь недоступен: KMDOD появился только в Windows 8
(см. раздел 2 ТЗ).
