// FilterAquariumOtomatis — Filter akuarium otomatis pakai sensor kekeruhan
// (ESP32 + sensor kekeruhan DFRobot SEN0189 + LCD I2C + relay + pompa mini 5V)
// ---------------------------------------------------------------------------
// Sensor kekeruhan dicelupkan ke air akuarium. Modul SEN0189 menembakkan
// cahaya inframerah ke air: air jernih meneruskan cahaya sehingga output
// modul tinggi (sekitar 4,2 V), air keruh menghamburkan cahaya sehingga
// output turun. ESP32 membaca tegangan itu lewat ADC 12-bit, merata-rata
// 10 sampel, lalu mengonversinya jadi angka NTU (Nephelometric Turbidity
// Unit) dengan rumus polinomial DFRobot. Hasilnya tampil di LCD 16x2 I2C
// tiap detik.
//
// Kalau kekeruhan melewati 50 NTU, relay aktif LOW menyalakan pompa filter
// 5 V sampai air kembali jernih (kekeruhan di bawah 35 NTU — hysteresis
// supaya pompa tidak hidup-mati terus). LED merah menyala saat pompa jalan,
// LED hijau menyala saat air jernih. Pompa dijaga dengan durasi minimum
// 30 detik sekali nyala dan jeda minimum 60 detik antar nyala.
//
// PERHATIAN WIRING: output modul kekeruhan 0-4,5 V MELEBIHI batas ADC
// ESP32 (3,3 V). Karena itu output modul TIDAK langsung ke GPIO34,
// melainkan lewat pembagi tegangan 10k + 22k (rasio 0,6875): 4,5 V jadi
// 3,09 V — aman. Jangan hubungkan output modul langsung ke pin ADC.
//
// Kalibrasi (lakukan sekali, di air 25 C):
//   1. Air jernih: celup probe ke air keran yang jernih, catat tegangan
//      modul dari Serial Monitor. Isi nilai itu (dalam mV) ke
//      KERUH_TEGANGAN_JERNIH_MV — normalnya sekitar 4200 mV. Rumus DFRobot
//      mengasumsikan air jernih membaca 4,2 V; kalau modulmu membaca
//      jauh dari itu, sesuaikan nilai ini.
//   2. Ambang pompa (50 NTU nyala / 35 NTU mati) bisa diubah di
//      POMPA_NYALA_NTU / POMPA_MATI_NTU — ambang desain proyek ini, bukan
//      batas biologis. Air di atas 50 NTU sudah tampak keruh jelas oleh
//      mata.
//
// Wiring (lihat schematic.png):
//   Modul kekeruhan SEN0189  A   -> pembagi 10k+22k -> GPIO34 (ADC1)
//   Modul kekeruhan SEN0189  VCC -> 5V (VIN), GND -> GND
//   LCD 16x2 I2C (0x27) SDA -> GPIO21, SCL -> GPIO22, VCC -> 5V, GND -> GND
//   LED merah (seri resistor 220 ohm)  anoda -> GPIO33, katoda -> GND
//   LED hijau (seri resistor 220 ohm)  anoda -> GPIO32, katoda -> GND
//   Relay pompa aktif LOW  IN -> GPIO26, VCC -> 5V, GND -> GND;
//     COM -> 5V, NO -> pompa mini 5V (+); pompa (-) -> GND
//   ESP32 dicatu USB 5V.
//
// Library yang dipakai:
//   LiquidCrystal_I2C 1.1.2 (lihat folder libraries/)
//   UniversalTelegramBot 1.3.0 + ArduinoJson 6.21.5 (hanya bila
//   USE_TELEGRAM = true)
// ---------------------------------------------------------------------------

#include <LiquidCrystal_I2C.h>
#include <Wire.h>

// Telegram (opsional): ubah ke 1 bila mau notifikasi ke HP — isi dulu
// WIFI_SSID, WIFI_SANDI, BOT_TOKEN, dan CHAT_ID di bawah. Default 0.
#define USE_TELEGRAM 0

#if USE_TELEGRAM
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
#endif

// ------------------------- Konfigurasi -------------------------------------
// Pin sensor dan aktuator.
constexpr uint8_t PIN_KEKERUHAN_ANALOG = 34;  // A modul kekeruhan (lewat pembagi)
constexpr uint8_t PIN_RELAY_POMPA      = 26;  // relay aktif LOW
constexpr uint8_t PIN_LED_MERAH        = 33;  // LED merah pompa jalan, aktif HIGH
constexpr uint8_t PIN_LED_HIJAU        = 32;  // LED hijau air jernih, aktif HIGH

// Pin I2C LCD (pin default Wire ESP32).
constexpr uint8_t PIN_LCD_SDA = 21;
constexpr uint8_t PIN_LCD_SCL = 22;

// Alamat dan ukuran LCD.
constexpr uint8_t LCD_ALAMAT = 0x27;
constexpr uint8_t LCD_KOLOM  = 16;
constexpr uint8_t LCD_BARIS  = 2;

// ADC ESP32: resolusi 12 bit, referensi 3,3 V (3300 mV).
constexpr uint16_t ADC_MAKS             = 4095;
constexpr float    ADC_TEGANGAN_REF_MV  = 3300.0f;

// Pembagi tegangan output modul -> ADC: R1 = 10k (sisi modul),
// R2 = 22k (sisi GND). Rasio = R2 / (R1 + R2) = 0,6875.
constexpr float PEMBAGI_R1_KOHM = 10.0f;
constexpr float PEMBAGI_R2_KOHM = 22.0f;

// Kalibrasi kekeruhan (lihat cara kalibrasi di header). Satuan mV.
// Tegangan modul saat probe di air jernih, 25 C (normal sekitar 4200 mV).
constexpr float KERUH_TEGANGAN_JERNIH_MV = 4200.0f;

// Rumus DFRobot (grafik tegangan vs NTU, valid 2,5-4,2 V):
//   NTU = -1120,4 x V kuadrat + 5742,3 x V - 4352,9
// Di bawah 2,5 V air sangat keruh — dibaca 3000 NTU (batas atas rumus).
constexpr float NTU_TEGANGAN_MIN_V   = 2.5f;
constexpr float NTU_BATAS_ATAS       = 3000.0f;
constexpr float NTU_KOEF_KUADRAT     = -1120.4f;
constexpr float NTU_KOEF_LINIER      = 5742.3f;
constexpr float NTU_KONSTANTA        = -4352.9f;

// Ambang pompa dengan hysteresis (NTU). Nyala di atas 50, mati di bawah 35.
constexpr float POMPA_NYALA_NTU = 50.0f;
constexpr float POMPA_MATI_NTU  = 35.0f;

// Proteksi pompa: sekali nyala minimal 30 detik, jeda minimum 60 detik
// antar nyala supaya pompa tidak hidup-mati terus.
constexpr uint32_t POMPA_DURASI_MIN_MS = 30000;
constexpr uint32_t POMPA_JEDA_MIN_MS   = 60000;

// Sampling dan interval ukur.
constexpr uint8_t  JUMLAH_SAMPEL   = 10;    // sampel yang dirata-rata
constexpr uint32_t INTERVAL_UKUR_MS = 1000; // ukur + tampil tiap 1 detik

// Telegram (opsional). Isi dulu bila USE_TELEGRAM diubah ke 1.
#if USE_TELEGRAM
const char* WIFI_SSID  = "ISI_NAMA_WIFI";
const char* WIFI_SANDI = "ISI_SANDI_WIFI";
const char* BOT_TOKEN  = "ISI_TOKEN_BOT_TELEGRAM";
const char* CHAT_ID    = "ISI_CHAT_ID_TELEGRAM";
WiFiClientSecure klienTelegram;
UniversalTelegramBot botTelegram(BOT_TOKEN, klienTelegram);
#endif

// ------------------------- State -------------------------------------------
LiquidCrystal_I2C lcd(LCD_ALAMAT, LCD_KOLOM, LCD_BARIS);
bool     pompaNyala      = false;
uint32_t pompaMulaiMs    = 0;  // kapan pompa terakhir dinyalakan
uint32_t pompaMatiMs     = 0;  // kapan pompa terakhir dimatikan
uint32_t ukurTerakhirMs  = 0;
float    ntuTerakhir     = 0.0f;

// ------------------------- Fungsi ------------------------------------------
// Baca tegangan output modul kekeruhan (mV) — sudah dikoreksi pembagi.
float bacaTeganganModulMv() {
  uint32_t jumlahAdc = 0;
  for (uint8_t i = 0; i < JUMLAH_SAMPEL; i++) {
    jumlahAdc += analogRead(PIN_KEKERUHAN_ANALOG);
    delay(10);
  }
  float rataAdc = (float)jumlahAdc / JUMLAH_SAMPEL;
  float teganganAdcMv = rataAdc * ADC_TEGANGAN_REF_MV / ADC_MAKS;
  // Kembalikan ke tegangan asli modul: bagi dengan rasio pembagi.
  float rasioPembagi = PEMBAGI_R2_KOHM / (PEMBAGI_R1_KOHM + PEMBAGI_R2_KOHM);
  return teganganAdcMv / rasioPembagi;
}

// Ubah tegangan modul (mV) jadi angka NTU dengan rumus DFRobot.
float teganganKeNtu(float teganganMv) {
  float volt = teganganMv / 1000.0f;
  // Di atas tegangan air jernih: air sudah jernih, baca 0 NTU.
  if (volt >= KERUH_TEGANGAN_JERNIH_MV / 1000.0f) {
    return 0.0f;
  }
  // Di bawah 2,5 V rumus tidak valid — air sangat keruh.
  if (volt < NTU_TEGANGAN_MIN_V) {
    return NTU_BATAS_ATAS;
  }
  float ntu = NTU_KOEF_KUADRAT * volt * volt
            + NTU_KOEF_LINIER * volt
            + NTU_KONSTANTA;
  if (ntu < 0.0f) {
    ntu = 0.0f;
  }
  return ntu;
}

// Nyalakan atau matikan pompa (relay aktif LOW) + LED indikator.
void setPompa(bool nyala) {
  digitalWrite(PIN_RELAY_POMPA, nyala ? LOW : HIGH);
  digitalWrite(PIN_LED_MERAH, nyala ? HIGH : LOW);
  digitalWrite(PIN_LED_HIJAU, nyala ? LOW : HIGH);
  pompaNyala = nyala;
  if (nyala) {
    pompaMulaiMs = millis();
  } else {
    pompaMatiMs = millis();
  }
}

// Putuskan pompa berdasarkan NTU, dengan hysteresis + proteksi durasi.
void kendalikanPompa(float ntu) {
  uint32_t sekarang = millis();
  if (!pompaNyala && ntu > POMPA_NYALA_NTU) {
    // Jeda minimum sejak pompa terakhir mati.
    if (sekarang - pompaMatiMs < POMPA_JEDA_MIN_MS && pompaMatiMs != 0) {
      return;
    }
    setPompa(true);
    Serial.print("Pompa NYALA — kekeruhan ");
    Serial.print(ntu, 1);
    Serial.println(" NTU");
#if USE_TELEGRAM
    kirimTelegram(ntu, true);
#endif
  } else if (pompaNyala && ntu < POMPA_MATI_NTU) {
    // Durasi minimum sekali nyala harus terpenuhi dulu.
    if (sekarang - pompaMulaiMs < POMPA_DURASI_MIN_MS) {
      return;
    }
    setPompa(false);
    Serial.print("Pompa MATI — air jernih, kekeruhan ");
    Serial.print(ntu, 1);
    Serial.println(" NTU");
#if USE_TELEGRAM
    kirimTelegram(ntu, false);
#endif
  }
}

#if USE_TELEGRAM
// Kirim notifikasi Telegram hanya saat pompa berubah status.
void kirimTelegram(float ntu, bool pompaBaruNyala) {
  String pesan = pompaBaruNyala
      ? "Air aquarium keruh: " + String(ntu, 1)
        + " NTU — pompa filter nyala."
      : "Air aquarium jernih lagi: " + String(ntu, 1)
        + " NTU — pompa filter mati.";
  botTelegram.sendMessage(CHAT_ID, pesan, "");
}
#endif

// Tampilkan NTU + status pompa di LCD.
void tampilkanLcd(float ntu) {
  lcd.setCursor(0, 0);
  lcd.print("Keruh: ");
  lcd.print(ntu, 1);
  lcd.print(" NTU   ");
  lcd.setCursor(0, 1);
  lcd.print(pompaNyala ? "Pompa: NYALA   " : "Pompa: mati    ");
}

// ------------------------- Setup & loop ------------------------------------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_RELAY_POMPA, OUTPUT);
  pinMode(PIN_LED_MERAH, OUTPUT);
  pinMode(PIN_LED_HIJAU, OUTPUT);
  analogReadResolution(12);
  setPompa(false);

  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Filter Aquarium");
  lcd.setCursor(0, 1);
  lcd.print("Siap mengukur..");
  delay(1500);
  lcd.clear();

#if USE_TELEGRAM
  klienTelegram.setInsecure();
  WiFi.begin(WIFI_SSID, WIFI_SANDI);
  Serial.print("Menghubungkan WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println(" terhubung.");
#endif

  Serial.println("Filter aquarium otomatis siap.");
  Serial.println("Tegangan modul (mV) | NTU | Pompa");
}

void loop() {
  uint32_t sekarang = millis();
  if (sekarang - ukurTerakhirMs < INTERVAL_UKUR_MS) {
    return;
  }
  ukurTerakhirMs = sekarang;

  float teganganMv = bacaTeganganModulMv();
  ntuTerakhir = teganganKeNtu(teganganMv);
  kendalikanPompa(ntuTerakhir);
  tampilkanLcd(ntuTerakhir);

  Serial.print(teganganMv, 0);
  Serial.print(" mV | ");
  Serial.print(ntuTerakhir, 1);
  Serial.print(" NTU | Pompa ");
  Serial.println(pompaNyala ? "NYALA" : "mati");
}
