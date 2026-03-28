#pragma once

#include <Arduino.h>
#include <SPI.h>
#include <vector>

class Epd213Bw {
public:
    Epd213Bw(int pinCs, int pinDc, int pinRst, int pinBusy, int pinSclk, int pinMosi, int pinMiso,
             uint16_t width, uint16_t height, uint8_t busyActiveLevel);

    bool begin();
    void clear(uint8_t color = 0xFF);
    bool displayFrame(const uint8_t* image, size_t length);
    void sleep();
    void drawCheckerboard();

    uint16_t width() const { return width_; }
    uint16_t height() const { return height_; }
    size_t rowBytes() const { return (width_ + 7U) / 8U; }
    size_t frameBufferSize() const { return rowBytes() * height_; }

private:
    void reset();
    void waitIdle(uint32_t timeoutMs = 10000);
    void sendCommand(uint8_t command);
    void sendData(uint8_t data);
    void sendDataBuffer(const uint8_t* data, size_t len);
    void initFullUpdate();
    void setRamWindow();
    void setRamPointer();
    void triggerDisplay();

    int pinCs_;
    int pinDc_;
    int pinRst_;
    int pinBusy_;
    int pinSclk_;
    int pinMosi_;
    int pinMiso_;
    uint16_t width_;
    uint16_t height_;
    uint8_t busyActiveLevel_;
    SPIClass spi_;
    bool initialized_;
};
