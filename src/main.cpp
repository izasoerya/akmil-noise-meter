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

// ====== RTOS TASKS ======

// Task 1: Sensor (Updated untuk menggunakan decibel)
void sensorTask(void *pvParameters)
{
  Serial.println("Sensor Task dimulai.");
  String lastStatus = "";
  for (;;)
  {
    int soundValue = analogRead(SENSOR_PIN);
    float decibelValue = convertToDecibel(soundValue);
    String newStatus = "DIEM";
    if (decibelValue > SOUND_THRESHOLD)
    {
      newStatus = "BERISIK";
      digitalWrite(21, HIGH);
    }
    else
    {
      newStatus = "DIEM";
      digitalWrite(21, LOW);
    }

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