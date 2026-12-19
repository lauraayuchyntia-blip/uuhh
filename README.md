# Varmintz Remake (Python + Kivy)

Game baru bergaya Varmintz (bukan port dari game aslinya). 6 level, 3 nyawa, skor tertinggi tersimpan.

## Cara main
- Geser jari di mana saja untuk bergerak (joystick melayang). PC: panah/WASD.
- TRAP (tombol merah / Spasi): pasang jebakan, varmint yang kena membeku 5 detik.
- Ambil boots di sudut: varmint jadi biru dan bisa diinjak (skor berantai).
- Habiskan semua wortel untuk lanjut level. Tombol II / P = jeda.

## Jalankan di PC
    pip install kivy
    python main.py

## Bangun APK (Linux/WSL)
    pip install buildozer cython
    buildozer android debug
    # hasil: bin/*.apk  -> pindahkan ke HP lalu install

## Coba tanpa build
Install Pydroid 3 di Android, pasang paket `kivy` dari menu Pip, buka `main.py`, tekan Run.
(Tidak diuji di sini.)

## Tes
    python tests/test_game.py
    python tests/test_kivy_smoke.py
    python make_sounds.py   # membuat ulang efek suara

## Build lewat GitHub Actions (tanpa PC Linux)
1. Buat repo GitHub, unggah isi folder ini, buka tab Actions > "Build APK" > Run workflow.
2. Setelah selesai, unduh artifact `varmintz-apk` (isinya file .apk) lalu install di HP.

## Ekstrak installer asli lewat GitHub Actions (Wine)
1. Pakai repo PRIVATE. Letakkan `varmintz_setup.exe` di `installer/`.
2. Actions > "Extract Varmintz installer (Wine)" > Run workflow.
3. Unduh artifact `varmintz-installed` (folder game + listing.txt).
