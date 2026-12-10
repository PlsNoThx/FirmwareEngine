// Go Gamer flash programmer: ESP32 (ESP-WROOM-32) + 5 x 74HC595.
// Reads and writes the Samsung K5L5563CAA NOR flash on the Go Gamer's
// "057-128" carrier (x16 bus, AMD command set, manufacturer ID 0xEC).
// Talk to it with ../flash.py over USB serial at 921600 baud.
//
// 595 chain, in order from the ESP32's SER pin:
//   U1 = A0..A7   U2 = A8..A15   U3 = A16..A22 (+QH spare)
//   U4 = D0..D7   U5 = D8..D15   (U4/U5 output-enable on PIN_DOE)
// Every update shifts 40 bits: D15..D0 first, then spare, A22..A0.
//
// Commands (one per line, numbers in hex):
//   I                 read the chip ID (expect EC ....)
//   P                 probe the three extra pins (A20..A22 candidates)
//   H mask            OR this into every address (for a pin that turns out
//                     to be RESET#: keep it high). Default 0.
//   R addr n          read n words (n <= 1000 hex): raw bytes, LE, then CRC32
//   C addr n          CRC32 of n words, any length
//   B addr n          1 if all n words are FFFF
//   E addr            erase the sector holding addr
//   W addr n          then n*2 bytes + CRC32: program n words (FFFF skipped)
//   Z                 reset the chip to read mode
// Addresses are WORD addresses (byte offset / 2).

#include <Arduino.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"

#define PIN_SER   2
#define PIN_SRCLK 5
#define PIN_RCLK  12
#define PIN_DOE   15   // data 595s output-enable (active low)
#define PIN_CE    4
#define PIN_OE    16
#define PIN_WE    17

static const uint8_t DQ[16] = {13, 14, 18, 19, 21, 22, 23, 25,
                               26, 27, 32, 33, 34, 35, 36, 39};

static uint32_t holdMask = 0;
static uint32_t dqMaskLo, dqMaskHi;   // which bits of GPIO_IN / GPIO_IN1

#define HI(p) REG_WRITE(GPIO_OUT_W1TS_REG, 1UL << (p))
#define LO(p) REG_WRITE(GPIO_OUT_W1TC_REG, 1UL << (p))

static inline void shiftBit(bool b) {
  if (b) HI(PIN_SER); else LO(PIN_SER);
  HI(PIN_SRCLK);
  LO(PIN_SRCLK);
}

// put addr (and data, for writes) on the 595 outputs
static void setBus(uint32_t addr, uint16_t data) {
  addr |= holdMask;
  for (int i = 15; i >= 0; i--) shiftBit(data >> i & 1);
  shiftBit(0);  // spare
  for (int i = 22; i >= 0; i--) shiftBit(addr >> i & 1);
  HI(PIN_RCLK);
  LO(PIN_RCLK);
}

static inline uint16_t readDQ() {
  uint32_t lo = REG_READ(GPIO_IN_REG), hi = REG_READ(GPIO_IN1_REG);
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) {
    uint8_t p = DQ[i];
    uint32_t bit = p < 32 ? (lo >> p) & 1 : (hi >> (p - 32)) & 1;
    v |= bit << i;
  }
  return v;
}

static uint16_t readWord(uint32_t addr) {
  setBus(addr, 0xFFFF);
  LO(PIN_OE);
  delayMicroseconds(1);   // the chip needs 70 ns; this is plenty
  uint16_t v = readDQ();
  HI(PIN_OE);
  return v;
}

static void writeCycle(uint32_t addr, uint16_t data) {
  setBus(addr, data);
  LO(PIN_DOE);            // 595s drive the data lines (OE# is high)
  LO(PIN_WE);
  delayMicroseconds(1);
  HI(PIN_WE);
  HI(PIN_DOE);            // let go before anyone reads
}

static void cmdReset() { writeCycle(0, 0xF0); }
static void unlock() { writeCycle(0x555, 0xAA); writeCycle(0x2AA, 0x55); }

// wait for an embedded program/erase to finish: the word reads back as want
static bool waitFor(uint32_t addr, uint16_t want, uint32_t timeoutUs) {
  uint32_t t0 = micros();
  for (;;) {
    uint16_t v = readWord(addr);
    if (v == want) return true;
    if (v & 0x20) {                 // DQ5: time limit exceeded inside the chip
      v = readWord(addr);
      if (v == want) return true;
      cmdReset();
      return false;
    }
    if (micros() - t0 > timeoutUs) { cmdReset(); return false; }
  }
}

static bool programWord(uint32_t addr, uint16_t data) {
  if (data == 0xFFFF) return true;
  unlock();
  writeCycle(0x555, 0xA0);
  writeCycle(addr, data);
  return waitFor(addr, data, 2000);
}

static bool eraseSector(uint32_t addr) {
  unlock();
  writeCycle(0x555, 0x80);
  unlock();
  writeCycle(addr, 0x30);
  delayMicroseconds(100);
  return waitFor(addr, 0xFFFF, 10000000);
}

// ---- CRC32 (same as Python's zlib.crc32)
static uint32_t crcTable[256];
static void crcInit() {
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t c = i;
    for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
    crcTable[i] = c;
  }
}
static uint32_t crcAdd(uint32_t crc, uint8_t b) {
  return crcTable[(crc ^ b) & 0xFF] ^ (crc >> 8);
}
static uint32_t crcWord(uint32_t crc, uint16_t w) {
  return crcAdd(crcAdd(crc, w & 0xFF), w >> 8);
}

// ---- serial helpers
static char line[64];
static bool readLine() {
  size_t n = 0;
  for (;;) {
    while (!Serial.available()) yield();
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { line[n] = 0; return true; }
    if (n < sizeof(line) - 1) line[n++] = c;
  }
}
static void readExact(uint8_t *buf, size_t n) {
  size_t got = 0;
  while (got < n) {
    int k = Serial.read(buf + got, n - got);
    if (k > 0) got += k; else yield();
  }
}

#define MAXW 0x1000
static uint8_t buf[MAXW * 2 + 4];

void setup() {
  // control lines high first (pull-ups also hold them while booting)
  for (uint8_t p : {PIN_CE, PIN_OE, PIN_WE, PIN_DOE}) {
    digitalWrite(p, HIGH);
    pinMode(p, OUTPUT);
  }
  for (uint8_t p : {PIN_SER, PIN_SRCLK, PIN_RCLK}) {
    digitalWrite(p, LOW);
    pinMode(p, OUTPUT);
  }
  for (uint8_t p : DQ) pinMode(p, INPUT);
  crcInit();
  setBus(0, 0xFFFF);
  Serial.setRxBufferSize(MAXW * 2 + 64);
  Serial.begin(921600);
  LO(PIN_CE);             // the flash is the only thing on the bus
  cmdReset();
  Serial.println("READY go-gamer-flash 1");
}

void loop() {
  readLine();
  char op = line[0];
  uint32_t a = 0, n = 0;
  sscanf(line + 1, "%x %x", &a, &n);

  if (op == 'I') {
    unlock();
    writeCycle(0x555, 0x90);
    uint16_t mfr = readWord(0), d1 = readWord(1), d2 = readWord(0x0E),
             d3 = readWord(0x0F);
    cmdReset();
    Serial.printf("ID %04X %04X %04X %04X\n", mfr, d1, d2, d3);

  } else if (op == 'H') {
    holdMask = a & 0x700000;
    Serial.printf("OK hold %06X\n", holdMask);

  } else if (op == 'P') {
    // for each extra line: CRC of 0x8000 words with the bit low vs high,
    // and how many different values appear (a dead/reset line reads flat)
    uint32_t saved = holdMask;
    holdMask = 0;
    for (int bit = 20; bit <= 22; bit++) {
      uint32_t others = 0x700000 & ~(1UL << bit);   // keep the other two high
      uint32_t c[2];
      uint16_t distinct[2];
      for (int v = 0; v < 2; v++) {
        uint32_t base = others | (v ? 1UL << bit : 0);
        uint32_t crc = 0xFFFFFFFF;
        uint16_t first = readWord(base), diff = 0;
        for (uint32_t i = 0; i < 0x8000; i++) {
          uint16_t w = readWord(base + i);
          crc = crcWord(crc, w);
          if (w != first && diff < 1000) diff++;
        }
        c[v] = ~crc;
        distinct[v] = diff;
      }
      Serial.printf("A%d low %08X (%u vary) high %08X (%u vary)\n", bit, c[0],
                    distinct[0], c[1], distinct[1]);
    }
    holdMask = saved;
    Serial.println("OK");

  } else if (op == 'R') {
    if (n == 0 || n > MAXW) { Serial.println("ERR n"); return; }
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < n; i++) {
      uint16_t w = readWord(a + i);
      buf[2 * i] = w & 0xFF;
      buf[2 * i + 1] = w >> 8;
      crc = crcWord(crc, w);
    }
    crc = ~crc;
    memcpy(buf + 2 * n, &crc, 4);
    Serial.write(buf, 2 * n + 4);

  } else if (op == 'C') {
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < n; i++) {
      crc = crcWord(crc, readWord(a + i));
      if ((i & 0xFFFF) == 0xFFFF) yield();
    }
    Serial.printf("CRC %08X\n", ~crc);

  } else if (op == 'B') {
    bool blank = true;
    for (uint32_t i = 0; i < n && blank; i++) blank = readWord(a + i) == 0xFFFF;
    Serial.printf("BLANK %d\n", blank ? 1 : 0);

  } else if (op == 'E') {
    uint32_t t0 = millis();
    bool ok = eraseSector(a);
    Serial.printf(ok ? "OK %u\n" : "ERR erase %u\n", millis() - t0);

  } else if (op == 'W') {
    if (n == 0 || n > MAXW) { Serial.println("ERR n"); return; }
    Serial.println("SEND");
    readExact(buf, 2 * n + 4);
    uint32_t crc = 0xFFFFFFFF, sent;
    for (uint32_t i = 0; i < 2 * n; i++) crc = crcAdd(crc, buf[i]);
    memcpy(&sent, buf + 2 * n, 4);
    if (~crc != sent) { Serial.println("ERR crc"); return; }
    for (uint32_t i = 0; i < n; i++) {
      uint16_t w = buf[2 * i] | buf[2 * i + 1] << 8;
      if (!programWord(a + i, w)) {
        Serial.printf("ERR program %06X\n", a + i);
        return;
      }
    }
    Serial.println("OK");

  } else if (op == 'Z') {
    cmdReset();
    Serial.println("OK");

  } else if (op) {
    Serial.println("ERR ?");
  }
}
