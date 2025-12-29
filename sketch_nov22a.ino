#include <WiFi.h>
#include <HTTPClient.h>
#include <driver/i2s.h>
#include "FS.h"
#include "SD.h"
#include "SPI.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "time.h"
// لتعطيل Brownout
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"

// WiFi
const char* ssid = "wifi name";
const char* password = "password";
// سيرفر الصوت
const char* audioUrl = "https://web-production-79485.up.railway.app/get-audio-stream";

// I2S Pins
#define I2S_DOUT 33
#define I2S_BCLK 26
#define I2S_LRC  27
// SD Card
#define SD_CS 5
// OLED
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDR 0x3C

// زر التبديل بين الأوضاع
#define MODE_BUTTON_PIN 4

// إعداد NTP ( تقريباً للأردن)
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 3 * 3600;
const int   daylightOffset_sec = 0;

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// حالات المساعد
bool isTalking = false;
bool isSleepy  = false;
unsigned long lastActiveTime = 0;

// وضع الشاشة:
// 0 = عيون ذكية (خمول/نوم)
// 1 = نص Smart Assistant
// 2 = ساعة/تاريخ
int  displayMode = 0;
bool lastModeButtonState = HIGH;

// تايمر الريكويست التلقائي
unsigned long lastRequestTime = 0;
const unsigned long requestInterval = 5000; // 5 ثواني


void setupI2S() {
  i2s_config_t i2s_config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = 10000,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 8,
    .dma_buf_len = 64,
    .use_apll = false
  };
  i2s_pin_config_t pin_config = {
    .bck_io_num   = I2S_BCLK,
    .ws_io_num    = I2S_LRC,
    .data_out_num = I2S_DOUT,
    .data_in_num  = I2S_PIN_NO_CHANGE
  };
  i2s_driver_install(I2S_NUM_0, &i2s_config, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &pin_config);
}

void sendSilence(int durationMs) {
  uint8_t silence[64] = {0};
  size_t bytes_written;
  unsigned long start = millis();
  while (millis() - start < (unsigned long)durationMs) {
    i2s_write(I2S_NUM_0, silence, sizeof(silence), &bytes_written, portMAX_DELAY);
  }
}

//  أشكال العيون 

void drawEyesBlockIdle() {
  display.clearDisplay();

  int eyeW = 40;
  int eyeH = 28;
  int gap  = 8;
  int y    = 18;

  int leftX  = (SCREEN_WIDTH/2) - eyeW - gap/2;
  int rightX = (SCREEN_WIDTH/2) + gap/2;

  int radius = 8;

  display.fillRoundRect(leftX,  y, eyeW, eyeH, radius, SSD1306_WHITE);
  display.fillRoundRect(rightX, y, eyeW, eyeH, radius, SSD1306_WHITE);

  display.display();
}

void blinkBlockEyes() {
  int eyeW = 40;
  int eyeH = 28;
  int gap  = 8;
  int y    = 18;

  int leftX  = (SCREEN_WIDTH/2) - eyeW - gap/2;
  int rightX = (SCREEN_WIDTH/2) + gap/2;
  int radius = 8;

  for (int step = 0; step <= 4; step++) {
    display.clearDisplay();

    display.fillRoundRect(leftX,  y, eyeW, eyeH, radius, SSD1306_WHITE);
    display.fillRoundRect(rightX, y, eyeW, eyeH, radius, SSD1306_WHITE);

    int coverH = (eyeH * step) / 4;
    display.fillRect(leftX,  y, eyeW, coverH, SSD1306_BLACK);
    display.fillRect(rightX, y, eyeW, coverH, SSD1306_BLACK);

    display.display();
    delay(40);
  }

  display.clearDisplay();
  int midY = y + eyeH/2;
  display.drawLine(leftX,  midY, leftX  + eyeW, midY, SSD1306_WHITE);
  display.drawLine(rightX, midY, rightX + eyeW, midY, SSD1306_WHITE);
  display.display();

  delay(120);

  drawEyesBlockIdle();
}

void drawEyesBlockSleepStart() {
  display.clearDisplay();

  int eyeW = 40;
  int eyeH = 20;
  int gap  = 8;
  int y = 24;

  int leftX  = (SCREEN_WIDTH/2) - eyeW - gap/2;
  int rightX = (SCREEN_WIDTH/2) + gap/2;
  int radius = 6;

  display.fillRoundRect(leftX,  y, eyeW, eyeH, radius, SSD1306_WHITE);
  display.fillRoundRect(rightX, y, eyeW, eyeH, radius, SSD1306_WHITE);

  display.fillRect(leftX,  y, eyeW, 6, SSD1306_BLACK);
  display.fillRect(rightX, y, eyeW, 6, SSD1306_BLACK);

  display.display();
}

void drawEyesBlockSleepLoop() {
  static int zOffset = 0;
  static int dir = 1;

  display.clearDisplay();

  int eyeW = 40;
  int eyeH = 20;
  int gap  = 8;
  int y = 30;
  int leftX  = (SCREEN_WIDTH/2) - eyeW - gap/2;
  int rightX = (SCREEN_WIDTH/2) + gap/2;

  int midY = y + eyeH/2;
  display.drawLine(leftX,  midY, leftX  + eyeW, midY, SSD1306_WHITE);
  display.drawLine(rightX, midY, rightX + eyeW, midY, SSD1306_WHITE);

  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  int baseX = SCREEN_WIDTH - 30;
  int baseY = 8 + zOffset;
  display.setCursor(baseX, baseY);
  display.print("Z");
  display.setCursor(baseX+6, baseY+3);
  display.print("Z");
  display.setCursor(baseX+12, baseY+6);
  display.print("Z");

  display.display();

  zOffset += dir;
  if (zOffset > 8) dir = -1;
  if (zOffset < 0) dir = 1;

  delay(120);
}

// شاشة الوقت والتاريخ
void drawClockScreen() {
  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate < 500) return;
  lastUpdate = millis();

  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 24);
    display.print("Time sync error");
    display.display();
    return;
  }

  char timeStr[16];
  char dateStr[16];
  strftime(timeStr, sizeof(timeStr), "%H:%M:%S", &timeinfo);
  strftime(dateStr, sizeof(dateStr), "%d/%m/%Y", &timeinfo);

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(2);
  display.setCursor(10, 16);
  display.print(timeStr);

  display.setTextSize(1);
  display.setCursor(22, 44);
  display.print(dateStr);

  display.display();
}

// شاشة النص "Smart Assistant"
void drawTalkingText() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);

  const char* title = "Smart Assistant";

  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds(title, 0, 0, &x1, &y1, &w, &h);

  int x = (SCREEN_WIDTH  - w) / 2;
  int y = (SCREEN_HEIGHT - h) / 2;

  display.setCursor(x, y);
  display.print(title);
  display.display();
}

//  أزرار

void handleModeButton() {
  bool buttonState = digitalRead(MODE_BUTTON_PIN);
  if (lastModeButtonState == HIGH && buttonState == LOW) {
    displayMode++;
    if (displayMode > 2) displayMode = 0;

    display.clearDisplay();
    display.display();
    delay(80);
    lastActiveTime = millis();
    isSleepy = false;
  }
  lastModeButtonState = buttonState;
}

//  الصوت

void downloadAndPlay() {
  isSleepy = false;
  lastActiveTime = millis();

  HTTPClient http;
  http.begin(audioUrl);
  http.addHeader("ngrok-skip-browser-warning", "true");
  http.setTimeout(10000);

  int httpCode = http.GET();
  if (httpCode == 200) {
    Serial.println("Downloading audio to SD...");

    File file = SD.open("/audio.raw", FILE_WRITE);
    if (!file) {
      Serial.println("Failed to open file for writing");
      http.end();
      return;
    }

    WiFiClient *stream = http.getStreamPtr();
    uint8_t buff[1024];
    int totalBytes = 0;

    while (http.connected() && (stream->available() > 0 || stream->peek() != -1)) {
      int available = stream->available();
      if (available > 0) {
        int len = stream->readBytes(buff, ((available > (int)sizeof(buff)) ? sizeof(buff) : available));
        file.write(buff, len);
        totalBytes += len;
      } else {
        delay(1);
      }
    }
    file.close();
    Serial.printf("Downloaded %d bytes to SD.\n", totalBytes);

    if (totalBytes > 0) {
      playFromSD("/audio.raw");
    }
  } else {
    Serial.printf("Audio HTTP Error: %d\n", httpCode);
  }
  http.end();
}

void playFromSD(const char* path) {
  Serial.println("Playing from SD...");
  File file = SD.open(path);
  if (!file) {
    Serial.println("Failed to open file for reading");
    return;
  }

  isTalking = true;
  isSleepy = false;          // اصحى من النوم عند بداية الكلام
  lastActiveTime = millis(); // عدّ الخمول يبدأ من الآن

  uint8_t buff[1024];
  size_t bytes_written;

  while (file.available()) {
    int len = file.read(buff, sizeof(buff));
    i2s_write(I2S_NUM_0, buff, len, &bytes_written, portMAX_DELAY);
  }
  file.close();

  uint8_t silence[512] = {0};
  i2s_write(I2S_NUM_0, silence, sizeof(silence), &bytes_written, portMAX_DELAY);

  Serial.println("Playback Finished");

  isTalking = false;
  lastActiveTime = millis();   // عند انتهاء الصوت نحدّث وقت النشاط
}



void setup() {
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

  Serial.begin(115200);

  WiFi.begin(ssid, password);
  Serial.print("Connecting WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected");

  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);

  if (!SD.begin(SD_CS, SPI, 4000000)) {
    Serial.println("SD Card Mount Failed");
    return;
  }
  Serial.println("SD Card Mounted");

  setupI2S();

  Wire.begin(21, 22);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("SSD1306 allocation failed");
    for(;;);
  }
  display.clearDisplay();
  display.display();

  pinMode(MODE_BUTTON_PIN, INPUT_PULLUP);

  drawEyesBlockIdle();
  lastActiveTime = millis();
  randomSeed(esp_random());
}

// LOOP

void loop() {
  handleModeButton();
  sendSilence(30);

  unsigned long now = millis();

  if (!isTalking && WiFi.status() == WL_CONNECTED) {
    if (now - lastRequestTime >= requestInterval) {
      lastRequestTime = now;
      downloadAndPlay();
    }
  }

  if (displayMode == 0) {
    // مود العيون الذكية
    if (!isTalking) {
      static unsigned long lastIdleBlink = 0;
      static bool sleepingNow = false;

      // فعّل النوم فقط بعد 60 ثانية خمول، ولا تعيد تفعيلها لو هي أصلاً true
      if (!isSleepy && (now - lastActiveTime > 60000)) {
        isSleepy = true;
        sleepingNow = false;   // بداية أنيميشن النوم من جديد
      }

      if (isSleepy) {
        if (!sleepingNow) {
          drawEyesBlockSleepStart();
          delay(600);
          sleepingNow = true;
        }
        drawEyesBlockSleepLoop();
      } else {
        if (now - lastIdleBlink > 9000) {
          lastIdleBlink = now;
          blinkBlockEyes();
        } else {
          drawEyesBlockIdle();
        }
        sleepingNow = false;
      }
    }
    // إذا isTalking = true، لا نغيّر الشاشة، تبقى على آخر شكل

  } else if (displayMode == 1) {
    // مود النص "Smart Assistant"
    drawTalkingText();

  } else {
    // مود الساعة/التاريخ
    drawClockScreen();
  }
}
