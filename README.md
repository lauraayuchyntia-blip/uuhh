# Varmintz Native Static Recompiler + GLES3 Android Scaffold

Proyek ini adalah *scaffold* **native C++17 + OpenGL ES 3.0 (`NativeActivity`)** yang ringan (tanpa WebView, tanpa Wine, tanpa Box86) untuk menjalankan bytecode Lingo Varmintz langsung di CPU ARM Android (`arm64-v8a` / `armeabi-v7a`, Android 10 / API 29+).

## Yang sudah jalan & terverifikasi
- **`tools/lingo_recomp.py`**: parser Afterburner `XFIR`/`ABMP`/`FGEI` (zlib) yang mengekstrak `Lnam` (1.190 simbol), 58 script `Lscr`, dan tabel handler langsung dari `rac-code.cct` **tanpa menyentuh/mem-bypass `Xtras/ValidateKeyXtra.x32`**.
- **`app/src/main/cpp/generated/`**: header C++17 statis hasil ekstraksi (`lingo_symbols.h`, `varmintz_bytecode.h`).
- **`app/src/main/cpp/lingo_vm.cpp`**: VM Lingo stack-based C++17 minimal (tagged-union `std::variant`, tanpa RTTI, static `c++_static`).
- **`app/src/main/cpp/gles3_renderer.cpp`**: renderer OpenGL ES 3.0 ringan (aspect-fit 640×480, ramah PowerVR GE8320).
- **`.github/workflows/build-apk.yml`**: build APK otomatis lewat GitHub Actions.

## Yang masih perlu ditambahkan untuk game penuh
1. Verifikasi offset lengkap record handler `Lscr` Director 8.5.1 dan implementasi seluruh opcode Lingo yang dipakai Varmintz di `lingo_vm.cpp` (termasuk `literals`, `locals`, `globals`, dan `call`).
2. Decoder `BITD` (bitmap/RLE) + `ALFA` + `snd ` (PCM/IMA-ADPCM) + `STXT` dari `rac-art.cct`, `rac-enem.cct`, `rac-obst.cct`, `rac-snd.cct`, dan `rac-world.cct`.
3. Parser timeline `VWSC` (Score) di `varmintz.dcr` untuk menghubungkan sprite channel ke tekstur GLES3 dan audio OpenSL ES / AAudio.
4. Catatan: `Xtras/ValidateKeyXtra.x32` adalah plugin Windows native pengecek lisensi sehingga **tidak didukung dan tidak di-bypass** di proyek ini.

## Cara build APK (GitHub Actions)
1. Upload/extract isi zip ini ke repo GitHub kamu.
2. Buka tab **Actions** → pilih **Build Native Android APK** → klik **Run workflow**.
3. Download artifact **`varmintz-native-debug-apk`** (`app-debug.apk`).

## Regenerasi header C++ dari archive lokal
```bash
python3 tools/lingo_recomp.py /path/to/varmintz-installed.zip .
```
