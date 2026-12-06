#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <RF24.h>
#include "anim.h"

#define NRF_CE   21
#define NRF_CSN  14
#define NRF_SCK  13
#define NRF_MOSI 12
#define NRF_MISO 11

#define BTN_BACK  19
#define BTN_OK    20
#define BTN_RIGHT 48
#define BTN_LEFT  47

#define COL_BG     0x0000
#define COL_FG     0xFFFF
#define COL_ACCENT 0xFD20
#define COL_RED    0xF800
#define COL_GREEN  0x07E0
#define COL_CYAN   0x07FF
#define COL_YELLOW 0xFFE0
#define COL_GRAY   0x4208

SPIClass hspi(HSPI);
RF24 radio(NRF_CE, NRF_CSN);
TFT_eSPI tft = TFT_eSPI();

enum Mode { MENU, BLE_JAM, WIFI_JAM, SCAN };
Mode mode = MENU;
uint8_t menuSel = 0;
bool jamActive = false;
uint32_t pktCount = 0;
uint32_t pps = 0;
uint32_t lastSec = 0;
uint8_t scanBuf[126] = {0};

const char* menuItems[] = { "BLE JAM", "WIFI JAM", "SCAN" };
const uint16_t menuCols[] = { COL_CYAN, COL_GREEN, COL_YELLOW };

struct Btn {
  uint8_t pin;
  bool last = false;
  bool pressed() {
    bool cur = !digitalRead(pin);
    bool edge = cur && !last;
    last = cur;
    return edge;
  }
};
Btn btnBack  = {BTN_BACK};
Btn btnOk    = {BTN_OK};
Btn btnRight = {BTN_RIGHT};
Btn btnLeft  = {BTN_LEFT};

void playBootAnim() {
  uint16_t y = (320 - ANIM_H) / 2;
  for (int r = 0; r < 2; r++)
    for (int f = 0; f < ANIM_FRAMES; f++) {
      tft.pushImage(0, y, ANIM_W, ANIM_H, (uint16_t*)bootAnim[f]);
      delay(50);
    }
}

inline void jamCh(uint8_t ch) {
  radio.setChannel(ch);
  radio.startConstCarrier(RF24_PA_MAX, ch);
  delayMicroseconds(80);
  pktCount++;
}

void sweepBLE() {
  jamCh(2); jamCh(26); jamCh(80);
  for (uint8_t ch = 0; ch <= 36; ch++) jamCh(ch);
}

void sweepWiFi() {
  const uint8_t wch[] = {1,6,11,2,7,12,3,8,13,4,9,14,5,10};
  for (uint8_t i = 0; i < 14; i++)
    for (int8_t off = -11; off <= 11; off++) {
      int16_t c = wch[i] + off;
      if (c >= 0 && c <= 125) jamCh((uint8_t)c);
    }
}

void doScan() {
  radio.stopConstCarrier();
  radio.startListening();
  for (uint8_t ch = 0; ch <= 125; ch++) {
    radio.setChannel(ch);
    delayMicroseconds(200);
    if (radio.testRPD()) scanBuf[ch] = min(scanBuf[ch] + 20, 255);
    else if (scanBuf[ch] > 4) scanBuf[ch] -= 4;
  }
  radio.stopListening();
}

void drawHeader(const char* title, uint16_t col) {
  tft.fillRect(0, 0, 172, 26, col);
  tft.setTextColor(COL_BG, col);
  tft.setTextSize(2);
  tft.setCursor(4, 4);
  tft.print(title);
}

void drawMenu() {
  tft.fillScreen(COL_BG);
  drawHeader(" JAMMER v1", COL_ACCENT);
  for (uint8_t i = 0; i < 3; i++) {
    uint16_t y = 44 + i * 50;
    bool sel = (i == menuSel);
    tft.fillRect(0, y, 172, 42, sel ? menuCols[i] : COL_BG);
    tft.setTextColor(sel ? COL_BG : menuCols[i], sel ? menuCols[i] : COL_BG);
    tft.setTextSize(2);
    tft.setCursor(10, y + 12);
    tft.print(menuItems[i]);
  }
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(1);
  tft.setCursor(2, 300);
  tft.print("LEFT/RIGHT=nav  OK=select");
}

void drawJam(const char* title, uint16_t col) {
  static uint32_t last = 0;
  if (millis() - last < 200) return;
  last = millis();
  tft.fillScreen(COL_BG);
  drawHeader(title, jamActive ? col : COL_GRAY);
  tft.setTextSize(3);
  tft.setTextColor(jamActive ? COL_RED : COL_GRAY, COL_BG);
  tft.setCursor(10, 70);
  tft.print(jamActive ? "ACTIVE  " : "STOPPED ");
  tft.setTextSize(2);
  tft.setTextColor(COL_CYAN, COL_BG);
  tft.setCursor(4, 130);
  tft.printf("PPS: %-8u", pps);
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(1);
  tft.setCursor(2, 300);
  tft.print("OK=toggle  BACK=menu");
}

void drawScan() {
  static uint32_t last = 0;
  if (millis() - last < 300) return;
  last = millis();
  drawHeader(" SCAN 2.4GHz", COL_GREEN);
  uint16_t plotY = 28, plotH = 250;
  for (uint8_t ch = 0; ch <= 125; ch++) {
    uint8_t v = scanBuf[ch];
    uint16_t bh = (uint32_t)v * plotH / 255;
    uint16_t x = ch * 172 / 126;
    uint16_t col = v > 180 ? COL_RED : v > 100 ? COL_YELLOW : v > 40 ? COL_GREEN : COL_GRAY;
    tft.fillRect(x, plotY, 1, plotH - bh, COL_BG);
    tft.fillRect(x, plotY + plotH - bh, 1, bh, col);
  }
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(1);
  tft.setCursor(2, 300);
  tft.print("BACK=menu");
}

void setup() {
  pinMode(BTN_BACK,  INPUT_PULLUP);
  pinMode(BTN_OK,    INPUT_PULLUP);
  pinMode(BTN_RIGHT, INPUT_PULLUP);
  pinMode(BTN_LEFT,  INPUT_PULLUP);

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(COL_BG);

  playBootAnim();

  hspi.begin(NRF_SCK, NRF_MISO, NRF_MOSI, NRF_CSN);
  radio.begin(&hspi);
  radio.setAutoAck(false);
  radio.setPALevel(RF24_PA_MAX);
  radio.setDataRate(RF24_2MBPS);
  radio.setCRCLength(RF24_CRC_DISABLED);

  tft.fillScreen(COL_BG);
  drawMenu();
}

void loop() {
  uint32_t now = millis();
  if (now - lastSec >= 1000) { pps = pktCount; pktCount = 0; lastSec = now; }

  bool back  = btnBack.pressed();
  bool ok    = btnOk.pressed();
  bool right = btnRight.pressed();
  bool left  = btnLeft.pressed();

  switch (mode) {
    case MENU:
      if (right && menuSel < 2) { menuSel++; drawMenu(); }
      if (left  && menuSel > 0) { menuSel--; drawMenu(); }
      if (ok) { mode = (Mode)(menuSel + 1); jamActive = (mode != SCAN); tft.fillScreen(COL_BG); if (mode == SCAN) radio.stopConstCarrier(); }
      break;
    case BLE_JAM:
      drawJam("BLE JAMMER", COL_CYAN);
      if (ok)   { jamActive = !jamActive; if (!jamActive) radio.stopConstCarrier(); }
      if (back) { jamActive = false; radio.stopConstCarrier(); mode = MENU; drawMenu(); }
      if (jamActive) sweepBLE();
      break;
    case WIFI_JAM:
      drawJam("WIFI JAMMER", COL_GREEN);
      if (ok)   { jamActive = !jamActive; if (!jamActive) radio.stopConstCarrier(); }
      if (back) { jamActive = false; radio.stopConstCarrier(); mode = MENU; drawMenu(); }
      if (jamActive) sweepWiFi();
      break;
    case SCAN:
      doScan();
      drawScan();
      if (back) { mode = MENU; tft.fillScreen(COL_BG); drawMenu(); }
      break;
  }
}
