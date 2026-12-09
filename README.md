# Filter Aquarium Otomatis — ESP32 + Sensor Kekeruhan + Pompa Mini 5V

Air akuariummu keruh tanpa sadar? Ikanmu stres. Alat kecil ini mencelupkan
sensor kekeruhan ke air akuarium dan membaca kekeruhannya dalam NTU —
kalau air melewati 50 NTU, relay menyalakan pompa filter 5 V sendiri
sampai air kembali jernih (di bawah 35 NTU), tanpa kamu sentuh.

> 🎥 **Video demo (YouTube Shorts):** https://www.youtube.com/shorts/BRt76DLBl1g

## Cara kerja

Sensor kekeruhan DFRobot SEN0189 menembakkan cahaya inframerah ke air:
air jernih meneruskan cahaya sehingga output modul tinggi (sekitar 4,2 V),
air keruh menghamburkan cahaya sehingga output turun (50 NTU sekitar
4,10 V; 500 NTU sekitar 3,27 V).

ESP32 membaca tegangan itu lewat ADC 12-bit, merata-rata 10 sampel supaya
angka stabil, lalu mengonversinya jadi angka NTU dengan rumus polinomial
DFRobot (valid 2,5–4,2 V):

```
NTU = -1120,4 x V kuadrat + 5742,3 x V - 4352,9
```

Hasilnya tampil di LCD 16x2 I2C tiap detik.

Di atas 50 NTU, relay aktif LOW menyalakan pompa filter 5 V dan LED merah
menyala. Di bawah 35 NTU (hysteresis), pompa mati dan LED hijau menyala.
Pompa dijaga dengan durasi minimum 30 detik sekali nyala dan jeda minimum
60 detik antar nyala, supaya tidak hidup-mati terus.

**Perhatian:** output modul kekeruhan 0–4,5 V melebihi batas ADC ESP32
(3,3 V). Karena itu output modul TIDAK langsung ke GPIO34, melainkan
lewat pembagi tegangan 10k + 22k (rasio 0,6875): 4,5 V jadi 3,09 V — aman.
Tanpa pembagi, ADC ESP32 bisa rusak.

## Wiring

| Komponen | Pin modul | ESP32 / lain |
|---|---|---|
| Modul kekeruhan SEN0189 | A | Pembagi 10k+22k → GPIO34 (ADC1) |
| Modul kekeruhan SEN0189 | VCC | 5V (VIN) |
| Modul kekeruhan SEN0189 | GND | GND |
| Resistor R1 | 10k | Seri di jalur A (sisi modul) |
| Resistor R2 | 22k | Titik tengah A → GND |
| LCD 16x2 I2C (0x27) | SDA | GPIO21 |
| LCD 16x2 I2C (0x27) | SCL | GPIO22 |
| LCD 16x2 I2C (0x27) | VCC | 5V (VIN) |
| LCD 16x2 I2C (0x27) | GND | GND |
| LED merah + resistor 220 Ω | anoda | GPIO33 |
| LED merah | katoda | GND |
| LED hijau + resistor 220 Ω | anoda | GPIO32 |
| LED hijau | katoda | GND |
| Relay pompa aktif LOW | IN | GPIO26 |
| Relay pompa | VCC | 5V (VIN) |
| Relay pompa | GND | GND |
| Relay pompa | COM | 5V (VIN) |
| Relay pompa | NO | Pompa mini 5V (+) |
| Pompa mini 5V | − | GND |
| ESP32 | USB | Adaptor USB 5V |

Skema lengkap: [`schematic.png`](schematic.png)

## Konfigurasi

Semua pengaturan ada di bagian atas sketch
[`FilterAquariumOtomatis/FilterAquariumOtomatis.ino`](FilterAquariumOtomatis/FilterAquariumOtomatis.ino):

- `KERUH_TEGANGAN_JERNIH_MV = 4200 mV` — tegangan modul saat probe di air
  jernih, 25 °C (WAJIB dikalibrasi: tiap modul berbeda; baca tegangan dari
  Serial Monitor lalu isi nilainya)
- `POMPA_NYALA_NTU = 50,0` — di atas ini pompa nyala
- `POMPA_MATI_NTU = 35,0` — di bawah ini pompa mati (hysteresis)
- `POMPA_DURASI_MIN_MS = 30000`, `POMPA_JEDA_MIN_MS = 60000` — proteksi
  pompa (durasi minimum sekali nyala, jeda minimum antar nyala)
- `JUMLAH_SAMPEL = 10`, `INTERVAL_UKUR_MS = 1000` — rata-rata dan
  interval tampil di LCD
- `USE_TELEGRAM = 0` — ubah ke 1 (dan isi WIFI_SSID, WIFI_SANDI,
  BOT_TOKEN, CHAT_ID) bila mau notifikasi Telegram saat pompa berubah
  status

## Kalibrasi

Lakukan sekali sebelum dipakai, di air 25 °C:

1. Celup probe ke air keran yang jernih, catat tegangan modul dari Serial
   Monitor. Isi nilai itu (dalam mV) ke `KERUH_TEGANGAN_JERNIH_MV`
   (normalnya sekitar 4200 mV).
2. Uji ambang: keruhkan air sedikit demi sedikit (mis. sedikit tanah),
   periksa angka NTU di LCD dan pastikan pompa nyala di atas 50 NTU.

## Verifikasi compile

Sketch terverifikasi compile dengan Arduino CLI 1.6.0, ESP32 core 4.0.0:

- Sketch memakai **325.021 byte (24%)** dari program storage
- Variabel global memakai **24.720 byte (7%)** dari dynamic memory
- Library: LiquidCrystal_I2C 1.1.2 (lihat folder `libraries/`)

## Library yang dipakai

- LiquidCrystal_I2C 1.1.2 — lihat `libraries/LiquidCrystal_I2C.zip`
- UniversalTelegramBot 1.3.0 + ArduinoJson 6.21.5 — hanya bila
  `USE_TELEGRAM` diubah ke 1
