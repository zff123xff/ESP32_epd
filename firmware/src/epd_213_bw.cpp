#include "epd_213_bw.h"

Epd213Bw::Epd213Bw(int pinCs, int pinDc, int pinRst, int pinBusy, int pinSclk, int pinMosi, int pinMiso,
                   uint16_t width, uint16_t height, uint8_t busyActiveLevel)
    : pinCs_(pinCs),
      pinDc_(pinDc),
      pinRst_(pinRst),
      pinBusy_(pinBusy),
      pinSclk_(pinSclk),
      pinMosi_(pinMosi),
      pinMiso_(pinMiso),
      width_(width),
      height_(height),
      busyActiveLevel_(busyActiveLevel),
      spi_(FSPI),
      initialized_(false) {}

bool Epd213Bw::begin() {
    pinMode(pinCs_, OUTPUT);
    pinMode(pinDc_, OUTPUT);
    pinMode(pinRst_, OUTPUT);
    pinMode(pinBusy_, INPUT);

    digitalWrite(pinCs_, HIGH);
    digitalWrite(pinDc_, HIGH);
    digitalWrite(pinRst_, HIGH);

    spi_.begin(pinSclk_, pinMiso_, pinMosi_, pinCs_);
    initFullUpdate();
    initialized_ = true;
    return true;
}

void Epd213Bw::reset() {
    digitalWrite(pinRst_, HIGH);
    delay(10);
    digitalWrite(pinRst_, LOW);
    delay(10);
    digitalWrite(pinRst_, HIGH);
    delay(10);
}

void Epd213Bw::waitIdle(uint32_t timeoutMs) {
    const uint32_t start = millis();
    while (digitalRead(pinBusy_) == busyActiveLevel_) {
        delay(10);
        if (millis() - start > timeoutMs) {
            Serial.println("[EPD] busy timeout");
            return;
        }
    }
}

void Epd213Bw::sendCommand(uint8_t command) {
    digitalWrite(pinDc_, LOW);
    digitalWrite(pinCs_, LOW);
    spi_.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    spi_.transfer(command);
    spi_.endTransaction();
    digitalWrite(pinCs_, HIGH);
}

void Epd213Bw::sendData(uint8_t data) {
    digitalWrite(pinDc_, HIGH);
    digitalWrite(pinCs_, LOW);
    spi_.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    spi_.transfer(data);
    spi_.endTransaction();
    digitalWrite(pinCs_, HIGH);
}

void Epd213Bw::sendDataBuffer(const uint8_t* data, size_t len) {
    digitalWrite(pinDc_, HIGH);
    digitalWrite(pinCs_, LOW);
    spi_.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    for (size_t i = 0; i < len; ++i) {
        spi_.transfer(data[i]);
    }
    spi_.endTransaction();
    digitalWrite(pinCs_, HIGH);
}

void Epd213Bw::setRamWindow() {
    const uint8_t xStart = 0;
    const uint8_t xEnd = static_cast<uint8_t>(rowBytes() - 1);
    const uint16_t yStart = 0;
    const uint16_t yEnd = height_ - 1;

    sendCommand(0x44);
    sendData(xStart);
    sendData(xEnd);

    sendCommand(0x45);
    sendData(static_cast<uint8_t>(yStart & 0xFF));
    sendData(static_cast<uint8_t>((yStart >> 8) & 0xFF));
    sendData(static_cast<uint8_t>(yEnd & 0xFF));
    sendData(static_cast<uint8_t>((yEnd >> 8) & 0xFF));
}

void Epd213Bw::setRamPointer() {
    sendCommand(0x4E);
    sendData(0x00);

    sendCommand(0x4F);
    sendData(0x00);
    sendData(0x00);
    waitIdle();
}

void Epd213Bw::initFullUpdate() {
    reset();
    waitIdle();

    sendCommand(0x12);  // SWRESET
    waitIdle();

    sendCommand(0x01);  // Driver output control
    sendData(static_cast<uint8_t>((height_ - 1) & 0xFF));
    sendData(static_cast<uint8_t>(((height_ - 1) >> 8) & 0xFF));
    sendData(0x00);

    sendCommand(0x11);  // Data entry mode
    sendData(0x03);

    setRamWindow();
    setRamPointer();

    sendCommand(0x3C);  // Border waveform
    sendData(0x05);

    sendCommand(0x21);  // Display update control
    sendData(0x00);
    sendData(0x80);

    sendCommand(0x18);  // Temperature sensor control
    sendData(0x80);
    waitIdle();
}

void Epd213Bw::triggerDisplay() {
    sendCommand(0x22);
    sendData(0xF7);
    sendCommand(0x20);
    waitIdle();
}

void Epd213Bw::clear(uint8_t color) {
    if (!initialized_) {
        begin();
    }
    std::vector<uint8_t> clearLine(frameBufferSize(), color);
    setRamWindow();
    setRamPointer();
    sendCommand(0x24);
    sendDataBuffer(clearLine.data(), clearLine.size());
    triggerDisplay();
}

bool Epd213Bw::displayFrame(const uint8_t* image, size_t length) {
    if (!initialized_) {
        begin();
    }

    const size_t expected = frameBufferSize();
    if (image == nullptr || length != expected) {
        Serial.printf("[EPD] invalid frame length: %u, expected: %u\n",
                      static_cast<unsigned>(length), static_cast<unsigned>(expected));
        return false;
    }

    setRamWindow();
    setRamPointer();
    sendCommand(0x24);
    sendDataBuffer(image, length);
    triggerDisplay();
    return true;
}

void Epd213Bw::sleep() {
    sendCommand(0x10);
    sendData(0x01);
    delay(100);
}

void Epd213Bw::drawCheckerboard() {
    std::vector<uint8_t> frame(frameBufferSize(), 0xFF);
    const size_t rb = rowBytes();

    for (uint16_t y = 0; y < height_; ++y) {
        for (uint16_t x = 0; x < width_; ++x) {
            const bool black = ((x / 8) + (y / 8)) % 2 == 0;
            if (black) {
                const size_t idx = y * rb + (x / 8);
                frame[idx] &= static_cast<uint8_t>(~(0x80 >> (x % 8)));
            }
        }
    }

    displayFrame(frame.data(), frame.size());
}
