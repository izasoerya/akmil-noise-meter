/*
 * Program Monitoring Suara dengan ESP32 dan Dot Matrix
 * Dibuat dengan arsitektur FreeRTOS untuk optimalisasi.
 * - Library Display: MD_Parola
 * - Notifikasi: WhatsApp (CallMeBot) atau Telegram (dapat dipilih)
 * - LOGIKA BARU: Display hanya aktif saat 'BERISIK' dan animasi berjalan sampai selesai.
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <MD_Parola.h>
#include <MD_MAX72xx.h>
#include <SPI.h>
#include <math.h>
#include <TFT_eSPI.h>

// ====== Konfigurasi WiFi ======
const char *ssid = "Subhanallah";
const char *password = "muhammadnabiyullah";

// ====== Konfigurasi Notifikasi (PILIH SATU) ======
#define USE_WHATSAPP 1
#define USE_TELEGRAM 2
#define NOTIFICATION_SERVICE USE_TELEGRAM // <--- UBAH DI SINI UNTUK MEMILIH (USE_WHATSAPP atau USE_TELEGRAM)

#if NOTIFICATION_SERVICE == USE_WHATSAPP
// ====== Konfigurasi WhatsApp (CallMeBot) ======
const String PHONE_NUMBER = "+62895391044431"; // format: +62
const String APIKEY = "1234567";
#elif NOTIFICATION_SERVICE == USE_TELEGRAM
// ====== Konfigurasi Telegram Bot ======
const String BOT_TOKEN = "7729711315:AAFYK5tA8I4Rje052_kQKz0eFLP2XoZMZac"; // Ganti dengan Token Bot Anda
const String CHAT_ID = "1222027671";                                       // Ganti dengan Chat ID Anda
#endif

// ====== Konfigurasi Sensor ======
const int SENSOR_PIN = A5;
const int SOUND_THRESHOLD = 72; // Ambang batas dalam dB
const int ADC_THRESHOLD = 2500; // Ambang batas ADC untuk fallback (0-4095 untuk ESP32)

// ====== Fungsi Konversi ke Decibel ======
float convertToDecibel(int adcValue)
{
  // Konversi ADC (0-4095) ke voltage (0-3.3V)
  float voltage = (float)adcValue * 3.3f / 4095.0f;

  // Hindari log(0) dengan minimum voltage
  if (voltage < 0.01f)
    voltage = 0.01f;

  // Menggunakan formula logaritmik untuk simulasi decibel
  // Formula: dB = 20 * log10(V/Vref) + offset
  float decibel = 20.0f * log10f((fabs(voltage) - 0.83) / 0.01f) + 30.0f;

  // Clamp nilai antara 30-100 dB
  if (decibel < 30.0f)
    decibel = 30.0f;
  if (decibel > 100.0f)
    decibel = 100.0f;

  return decibel;
}

// ====== Konfigurasi MAX7219 ======
#define HARDWARE_TYPE MD_MAX72XX::FC16_HW
#define MAX_DEVICES 4
#define CLK_PIN 15
#define DATA_PIN 13
#define CS_PIN 27

MD_Parola matrix = MD_Parola(HARDWARE_TYPE, DATA_PIN, CLK_PIN, CS_PIN, MAX_DEVICES);

// ====== Konfigurasi TFT Display ======
TFT_eSPI tft = TFT_eSPI(); // Invoke library

// ====== Variabel Global & RTOS Handles ======
String currentStatus = "DIEM";
int latestSoundValue = 0;
float latestDecibelValue = 30.0;

SemaphoreHandle_t sharedStatusMutex;
SemaphoreHandle_t statusChangeSemaphore;
portMUX_TYPE displayMux = portMUX_INITIALIZER_UNLOCKED;

// ====== Fungsi-Fungsi Notifikasi ======

#if NOTIFICATION_SERVICE == USE_WHATSAPP
void sendWhatsappMessage(String status, int adcValue, float decibelValue)
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("Tidak ada koneksi WiFi, notifikasi WhatsApp dibatalkan.");
    return;
  }
  String message = "Status Suara: " + status + " (" + String(decibelValue, 1) + " dB | ADC: " + String(adcValue) + ")";
  message.replace(" ", "%20");
  String url = "http://api.callmebot.com/whatsapp.php?phone=" + PHONE_NUMBER + "&text=" + message + "&apikey=" + APIKEY;

  HTTPClient http;
  http.begin(url);
  Serial.printf("[WhatsApp Task] Mengirim pesan: %s (%.1f dB)\n", status.c_str(), decibelValue);
  int httpResponseCode = http.GET();
  if (httpResponseCode > 0)
  {
    Serial.printf("[WhatsApp Task] Pesan terkirim, response: %d\n", httpResponseCode);
  }
  else
  {
    Serial.printf("[WhatsApp Task] Gagal mengirim pesan, error: %s\n", http.errorToString(httpResponseCode).c_str());
  }
  http.end();
}
#endif

#if NOTIFICATION_SERVICE == USE_TELEGRAM
void sendTelegramMessage(String status, int adcValue, float decibelValue)
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("Tidak ada koneksi WiFi, notifikasi Telegram dibatalkan.");
    return;
  }
  String message = "Status Suara: " + status + " (" + String(decibelValue, 1) + " dB | ADC: " + String(adcValue) + ")";
  message.replace(" ", "%20");
  String url = "https://api.telegram.org/bot" + BOT_TOKEN + "/sendMessage?chat_id=" + CHAT_ID + "&text=" + message;

  HTTPClient http;
  http.begin(url);
  Serial.printf("[Telegram Task] Mengirim pesan: %s (%.1f dB)\n", status.c_str(), decibelValue);
  int httpResponseCode = http.GET();
  if (httpResponseCode > 0)
  {
    Serial.printf("[Telegram Task] Pesan terkirim, response: %d\n", httpResponseCode);
  }
  else
  {
    Serial.printf("[Telegram Task] Gagal mengirim pesan, error: %s\n", http.errorToString(httpResponseCode).c_str());
  }
  http.end();
}
#endif

// Fungsi Master Notifikasi (Abstraction Layer)
void sendNotification(String status, int adcValue, float decibelValue)
{
#if NOTIFICATION_SERVICE == USE_WHATSAPP
  sendWhatsappMessage(status, adcValue, decibelValue);
#elif NOTIFICATION_SERVICE == USE_TELEGRAM
  sendTelegramMessage(status, adcValue, decibelValue);
#else
  Serial.println("Peringatan: Tidak ada layanan notifikasi yang dipilih atau valid.");
#endif
}

// ====== Fungsi-Fungsi Lainnya (Tidak Ada Perubahan) ======
void setupWifi()
{
  Serial.print("Connecting to WiFi");
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
}

void displayMessage(const char *msg)
{
  taskENTER_CRITICAL(&displayMux);
  matrix.displayText(msg, PA_CENTER, 70, 1000, PA_SCROLL_LEFT, PA_SCROLL_LEFT);
  taskEXIT_CRITICAL(&displayMux);
}

void clearDisplay()
{
  taskENTER_CRITICAL(&displayMux);
  matrix.displayClear();
  matrix.displayReset();
  taskEXIT_CRITICAL(&displayMux);
}

// ====== Fungsi TFT Display ======
void initTFT()
{
  tft.init();
  tft.setRotation(1); // Landscape mode
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);

  // Header
  tft.setCursor(10, 10);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.println("NOISE MONITOR");

  // Static labels
  tft.setCursor(10, 40);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.println("Decibel:");

  tft.setCursor(10, 70);
  tft.println("Status:");

  tft.setCursor(10, 100);
  tft.println("ADC:");
}

void updateTFTDisplay(float decibel, String status, int adcValue)
{
  // Update decibel value
  tft.setCursor(120, 40);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(3);
  tft.fillRect(120, 40, 200, 25, TFT_BLACK); // Clear previous value
  tft.printf("%.1f dB", decibel);

  // Update status with color coding
  tft.setCursor(120, 70);
  tft.setTextSize(2);
  tft.fillRect(120, 70, 200, 20, TFT_BLACK); // Clear previous value
  if (status == "BERISIK")
  {
    tft.setTextColor(TFT_RED, TFT_BLACK);
  }
  else
  {
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
  }
  tft.print(status);

  // Update ADC value
  tft.setCursor(120, 100);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.fillRect(120, 100, 200, 20, TFT_BLACK); // Clear previous value
  tft.printf("%d", adcValue);

  // Draw decibel level bar
  int barWidth = (int)((decibel - 30.0) * 240.0 / 70.0); // Scale 30-100dB to 0-240px
  if (barWidth < 0)
    barWidth = 0;
  if (barWidth > 240)
    barWidth = 240;

  // Background bar
  tft.fillRect(10, 130, 240, 20, TFT_DARKGREY);

  // Level bar with color gradient
  if (decibel < 50)
  {
    tft.fillRect(10, 130, barWidth, 20, TFT_GREEN);
  }
  else if (decibel < 70)
  {
    tft.fillRect(10, 130, barWidth, 20, TFT_YELLOW);
  }
  else
  {
    tft.fillRect(10, 130, barWidth, 20, TFT_RED);
  }

  // Threshold line
  int thresholdPos = (int)((SOUND_THRESHOLD - 30.0) * 240.0 / 70.0);
  tft.drawFastVLine(10 + thresholdPos, 125, 30, TFT_WHITE);
}

// ====== RTOS TASKS ======

// Task 1: Sensor (Updated dengan latching mechanism dan TFT display)
void sensorTask(void *pvParameters)
{
  Serial.println("Sensor Task dimulai.");
  String lastStatus = "";
  unsigned long berisikStartTime = 0;
  const unsigned long LATCH_DURATION = 3000; // 3 detik dalam milliseconds
  bool isLatched = false;

  for (;;)
  {
    int soundValue = analogRead(SENSOR_PIN);
    float decibelValue = convertToDecibel(soundValue);
    String newStatus = "DIEM";

    // Cek apakah suara melebihi threshold
    if (decibelValue > SOUND_THRESHOLD)
    {
      newStatus = "BERISIK";
      berisikStartTime = millis(); // Reset timer saat ada suara keras
      isLatched = true;
      digitalWrite(21, HIGH);
      Serial.printf("[Sensor Task] Suara keras terdeteksi: %.1f dB\n", decibelValue);
    }
    else
    {
      // Cek apakah masih dalam periode latch
      if (isLatched && (millis() - berisikStartTime < LATCH_DURATION))
      {
        newStatus = "BERISIK"; // Tetap BERISIK selama periode latch
        digitalWrite(21, HIGH);
        Serial.printf("[Sensor Task] Masih dalam latch period: %.1f dB (sisa: %lu ms)\n",
                      decibelValue, LATCH_DURATION - (millis() - berisikStartTime));
      }
      else
      {
        newStatus = "DIEM";
        isLatched = false;
        digitalWrite(21, LOW);
        if (lastStatus == "BERISIK")
        {
          Serial.printf("[Sensor Task] Latch period selesai: %.1f dB\n", decibelValue);
        }
      }
    }

    // Update TFT display setiap kali ada pembacaan
    updateTFTDisplay(decibelValue, newStatus, soundValue);

    if (newStatus != lastStatus)
    {
      if (xSemaphoreTake(sharedStatusMutex, portMAX_DELAY) == pdTRUE)
      {
        currentStatus = newStatus;
        latestSoundValue = soundValue;
        latestDecibelValue = decibelValue;
        xSemaphoreGive(sharedStatusMutex);
        Serial.printf("[Sensor Task] Status berubah -> %s (%.1f dB | ADC: %d)\n", newStatus.c_str(), decibelValue, soundValue);
        xSemaphoreGive(statusChangeSemaphore);
      }
      lastStatus = newStatus;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// Task 2: Display (Tidak ada perubahan)
void displayTask(void *pvParameters)
{
  Serial.println("Display Task dimulai.");
  bool isDisplayActive = false;

  for (;;)
  {
    String statusFromSensor;
    bool animationFinished = false;

    if (xSemaphoreTake(sharedStatusMutex, portMAX_DELAY) == pdTRUE)
    {
      statusFromSensor = currentStatus;
      xSemaphoreGive(sharedStatusMutex);
    }

    if (isDisplayActive)
    {
      taskENTER_CRITICAL(&displayMux);
      animationFinished = matrix.displayAnimate();
      taskEXIT_CRITICAL(&displayMux);
    }

    if (statusFromSensor == "BERISIK")
    {
      if (!isDisplayActive)
      {
        Serial.println("[Display Task] Status BERISIK, memulai animasi.");
        displayMessage("BERISIK");
        isDisplayActive = true;
      }
      else if (isDisplayActive && animationFinished)
      {
        Serial.println("[Display Task] Melanjutkan animasi BERISIK.");
        displayMessage("BERISIK");
      }
    }
    else
    { // statusFromSensor == "DIEM"
      if (isDisplayActive && animationFinished)
      {
        Serial.println("[Display Task] Status DIEM, membersihkan layar.");
        clearDisplay();
        isDisplayActive = false;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// Task 3: Notifikasi (Updated untuk menggunakan decibel)
void notificationTask(void *pvParameters)
{
  Serial.println("Notification Task dimulai.");
  for (;;)
  {
    if (xSemaphoreTake(statusChangeSemaphore, portMAX_DELAY) == pdTRUE)
    {
      String statusToSend;
      int valueToSend;
      float decibelToSend;
      if (xSemaphoreTake(sharedStatusMutex, portMAX_DELAY) == pdTRUE)
      {
        statusToSend = currentStatus;
        valueToSend = latestSoundValue;
        decibelToSend = latestDecibelValue;
        xSemaphoreGive(sharedStatusMutex);
      }
      // MEMANGGIL FUNGSI MASTER DENGAN DECIBEL
      sendNotification(statusToSend, valueToSend, decibelToSend);
    }
  }
}

// ====== SETUP ======
void setup()
{
  Serial.begin(115200);
  delay(1000);
  pinMode(21, OUTPUT);

  // Initialize TFT Display
  initTFT();
  Serial.println("TFT Display initialized");

  matrix.begin();
  matrix.setIntensity(5);
  matrix.displayClear();

  displayMessage("STARTING");
  while (!matrix.displayAnimate())
  {
    delay(10);
  }

  setupWifi();

  sharedStatusMutex = xSemaphoreCreateMutex();
  statusChangeSemaphore = xSemaphoreCreateBinary();

  if (sharedStatusMutex == NULL || statusChangeSemaphore == NULL)
  {
    Serial.println("Gagal membuat semaphore/mutex!");
    while (1)
      ;
  }

  xTaskCreatePinnedToCore(sensorTask, "SensorTask", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(displayTask, "DisplayTask", 4096, NULL, 1, NULL, 1);
  xTaskCreatePinnedToCore(notificationTask, "NotificationTask", 8192, NULL, 1, NULL, 1);
}

// ====== LOOP ======
void loop()
{
  // Dibiarkan kosong, semua dikerjakan oleh RTOS.
}