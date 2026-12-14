# CyanogenMod 7.2 (Android 2.3.7) Port for Samsung Galaxy S3 Duos (GT-I9300I)

Порт **CyanogenMod 7.2 (Android 2.3.7 Gingerbread)** для **Samsung Galaxy S3 Duos (`GT-I9300I` / `s3ve3g`)** на базе стокового ядра Samsung `3.4.0-6392433` (Qualcomm MSM8226, Adreno 305, экран 720×1280).

## Содержимое репозитория

* `hal_sources/` — исходные коды нативных HAL-модулей, системного инициализатора и бинарных патчей:
  * `sys_init.c` — статический root-инициализатор: включает все 4 ядра CPU в режиме `performance`, монтирует `/efs`, `/firmware`, `/persist` и внутреннюю память (`/data/media/0` → `/mnt/sdcard`).
  * `gralloc.c` — кастомный графический HAL (`gralloc.default.so`) для фреймбуфера MDSS и ION-оверлеев с поддержкой сна/пробуждения.
  * `sensors_mpu.c` — нативный HAL акселерометра (`sensors.default.so`) для датчика `MPU6500` (`/dev/input/event5`, автоповорот экрана).
  * `term_shell.c` — автономный C-шелл с встроенными утилитами (`ls`, `cat`, `rm`, `mkdir`, `sysinfo`, `mountsd`).
  * `patch_fatvolid.py` — патчер `libandroid_runtime.so` (`getFatVolumeId` для работы `MediaProvider` на разделе `ext4`).
* `system_cm7_gt-i9300i.tar.gz.part_*` — полный очищенный образ каталога `/system` порта без пользовательских данных (разбит на части по 20 МБ).

## Распаковка архива `system`

Чтобы собрать и распаковать полный каталог `/system` на Linux/macOS:

```sh
cat system_cm7_gt-i9300i.tar.gz.part_* > system_cm7_gt-i9300i.tar.gz
tar -xzf system_cm7_gt-i9300i.tar.gz
```

## Статус компонентов

* **Работает:** загрузка системы, тачскрин, дисплей `720×1280`, 4 ядра CPU (`1.4 ГГц`), внутренняя память (`/sdcard`), `MediaProvider` (Музыка / Галерея), автоповорот экрана, режим сна и пробуждения (при отключённом USB-кабеле).
* **В разработке:** вывод звука через кодек `WCD9302` (`msm8226tapansnd` / SLIMbus) и беспроводной Wi-Fi (`WCN3620` / `pronto_wlan.ko`).

## Сборка нативных модулей

Для компиляции требуется Android NDK (`armv7a-linux-androideabi21-clang`):

```sh
NDK_CLANG=/opt/android-ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi21-clang

\$NDK_CLANG -static -nostdlib -fno-builtin -fno-stack-protector -Wl,-e,_start -O2 -o sys_init hal_sources/sys_init.c
\$NDK_CLANG -static -nostdlib -fno-builtin -fno-stack-protector -Wl,-e,_start -O2 -o term_shell hal_sources/term_shell.c
\$NDK_CLANG -shared -fPIC -O2 -o gralloc.default.so hal_sources/gralloc.c
\$NDK_CLANG -shared -fPIC -O2 -o sensors.default.so hal_sources/sensors_mpu.c
```

## Лицензия

Проект распространяется под лицензией **GNU General Public License v3.0** (см. файл `LICENSE`). Системные компоненты Android и CyanogenMod внутри архива `system` сохраняют свои оригинальные лицензии (Apache 2.0 / GPLv2).
