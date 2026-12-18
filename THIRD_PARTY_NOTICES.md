# Third-party notices

The device lists the same components under Settings > General > About > Licences (`main/apps/settings/general.cpp`); keep the two in step.

## Platform

### ESP-IDF

- Version 5.5.3, https://github.com/espressif/esp-idf
- Copyright 2015-2025 Espressif Systems (Shanghai) CO LTD
- Apache License 2.0. The framework bundles other components (FreeRTOS, lwIP, mbedTLS and more) under their own licences, which are in its source tree.
- Not in this repository: the firmware is built against it and links it. The simulator does not use it.

## Audio

These are Espressif components that the build downloads from the ESP Component Registry (`main/idf_component.yml`, versions pinned in `dependencies.lock`). None of their code is in this repository; the firmware links them, and the simulator does not use them.

### esp_codec_dev

- Version 1.3.6, https://components.espressif.com/components/espressif/esp_codec_dev
- Copyright Espressif Systems (Shanghai) CO LTD
- Apache License 2.0
- The register drivers of the ES8311 speaker DAC and the ES7210 microphone ADC.

### esp_audio_codec

- Version 2.4.1, https://components.espressif.com/components/espressif/esp_audio_codec
- Copyright (c) 2025 Espressif Systems (Shanghai) CO., LTD
- Espressif Modified MIT License: use, copying and redistribution are permitted only with Espressif Systems products, which this board's ESP32-S3 is. Distributed as prebuilt libraries.
- The MP3 decoder of the music player, and the Opus encoder and decoder of the assistant's voice link. The Opus codec inside it is by the Xiph.Org Foundation and contributors, under the three-clause BSD licence.

### esp_audio_effects

- Version 1.2.1, https://components.espressif.com/components/espressif/esp_audio_effects
- Copyright (c) 2025 Espressif Systems (Shanghai) CO., LTD
- Espressif Modified MIT License, as above. Distributed as prebuilt libraries.
- The sample-rate converter that brings music and speech to the mixer's 48 kHz.

### ESP-SR

- Version 2.3.1, https://github.com/espressif/esp-sr
- Copyright (c) 2018 Espressif Systems (Shanghai) PTE LTD
- Espressif MIT License. Distributed as prebuilt libraries and model files.
- The audio front end (AFE) with its echo canceller, and WakeNet with its model `wn9s_nihaoxiaozhi` (the wake word "你好小智"), flashed to the `model` partition. Its dependencies esp-dsp 1.7.0 (Apache License 2.0) and dl_fft 0.8.0 (Espressif) are downloaded with it.

## Data

### Open-Meteo

- https://open-meteo.com
- Weather data by Open-Meteo.com, under the Creative Commons Attribution 4.0 International licence (CC BY 4.0).
- The Weather app and the StandBy weather widget show its forecast, air-quality and geocoding results, fetched at run time; the Weather screen names the source under the forecast. No data is in this repository except recorded replies used by the tests (`tests/fixtures/`).

### AMap (高德地图)

- https://lbs.amap.com
- Place search (`restapi.amap.com/v3/assistant/inputtips`), under the AMap open platform terms, with the user's own Web service key.
- Weather settings and the Weather app's place search list its results, fetched at run time, when a key is set. No data is in this repository except recorded replies used by the tests (`tests/fixtures/amap_*.json`).

## Fonts

### Inter

- Version 4.001, https://github.com/rsms/inter
- Copyright (c) 2016 The Inter Project Authors
- SIL Open Font License 1.1: `assets/fonts/OFL-Inter.txt`
- In this repository: `assets/fonts/Inter-Regular.ttf`, `Inter-Medium.ttf`, `Inter-Bold.ttf`, `InterDisplay-SemiBold.ttf` and `InterDisplay-Bold.ttf`, unmodified, and the bitmaps `tools/gen_fonts.py` rasterises from them into `main/gfx/assets/font_inter_*.cpp` and `sdk/examples/2048/gen_art.py` into `sdk/examples/2048/art.h` (digits of `InterDisplay-Bold.ttf`).

### Noto Sans CJK SC

- Version 2.004, https://github.com/notofonts/noto-cjk
- Copyright 2014-2021 Adobe (http://www.adobe.com/)
- SIL Open Font License 1.1: `assets/fonts/OFL-NotoSansCJK.txt`
- The font files are not in this repository; `tools/gen_fonts.py` reads them from the system (Ubuntu package `fonts-noto-cjk`). The bitmaps it rasterises from the Regular and Bold weights are in `main/gfx/assets/font_noto_sans_sc_*.cpp`.

## Icons

### Framework7 Icons

- Version 5.0.5, https://github.com/framework7io/framework7-icons
- Copyright (c) 2016 Vladimir Kharlampidi
- MIT License: `assets/icons/LICENSE`
- In this repository: the SVG files in `assets/icons/`, unmodified, and the bitmaps `tools/gen_icons.py` rasterises from them into `main/gfx/assets/icons.cpp` and `sdk/examples/2048/gen_art.py` into `sdk/examples/2048/art.h` (`arrow_counterclockwise.svg`).

## Photos

### Built-in pictures

- Eight public-domain works (Hokusai, Hiroshige, Ohara Koson, Dürer, the Flammarion engraving, Haeckel, NASA's Earthrise), taken from Wikimedia Commons. Titles, authors, years, source pages and licence statements: `assets/photos/SOURCES.md`.
- In this repository: downscaled copies in `assets/photos/`, and the 1-bit pictures `tools/gen_photos.py` makes from them in `main/gfx/assets/photos.cpp`.

### stb_image

- Version 2.34, https://github.com/nothings/stb
- Sean Barrett and contributors; public domain (Unlicense) or MIT at the user's choice: `third_party/stb/LICENSE`
- In this repository: `third_party/stb/stb_image.h`, unmodified. Decodes PNG and the JPEGs TJpgDec does not read (progressive). Compiled only in `main/svc/photos_decode.cpp`.

### TJpgDec

- Release 0.03, http://elm-chan.org/fsw/tjpgd/ (archive `arc/tjpgd3.zip`)
- Copyright (C) 2021, ChaN, all right reserved. Free software with no restriction on use; redistributions of source code must retain the copyright notice, which is the header of `third_party/tjpgd/tjpgd.c`.
- In this repository: `third_party/tjpgd/tjpgd.c` and `tjpgd.h`, unmodified, and the library's configuration file `tjpgdcnf.h` with three values changed: `JD_SZBUF` 2048 (was 512), `JD_FORMAT` 2 (greyscale output, was 0), `JD_FASTDECODE` 2 (table-driven Huffman decoding, was 0). Decodes baseline JPEG, scaling by 1/2, 1/4 or 1/8 while it decodes.

## Installed apps

### WAMR

- WebAssembly Micro Runtime, release WAMR-2.4.6 (commit `0fa421193212b3fb45c7f59ec53662cc2851fcc7`), https://github.com/bytecodealliance/wasm-micro-runtime
- Copyright (C) 2019 Intel Corporation and the WAMR contributors
- Apache License 2.0 with LLVM Exception, in `third_party/wamr/LICENSE`
- In this repository: the part of `third_party/wamr/` that `tools/vendor_wamr.sh` copies (the fast interpreter, the common runtime, the EMS allocator, the shared utilities, the Linux and ESP-IDF platform layers, the native-call bridges), unmodified. Runs installed apps (`main/wasm/`). On the board the ESP-IDF layer's thread functions are replaced by `main/platform/esp32/wamr_thread.c`, because its `os_self_thread` asserts on a task that is not a pthread.

### micro-ecc

- Release v1.1 (commit `24c60e243580c7868f4334a1ba3123481fe1aa48`, the one ESP-IDF's bootloader uses), https://github.com/kmackay/micro-ecc
- Copyright (c) 2014, Kenneth MacKay
- BSD 2-Clause License, in `third_party/micro-ecc/LICENSE.txt`
- In this repository: the files of `third_party/micro-ecc/` that `tools/vendor_uecc.sh` copies, unmodified, built with `main/core/uecc_config.h` (the P-256 curve only). Checks the signature on the app store's catalog (`main/core/p256.cpp`).
