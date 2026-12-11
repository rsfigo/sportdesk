#pragma once
// Pinbelegung Guition JC4827W543 (C = kapazitiv, R = resistiv)

// Display: NV3041A ueber QSPI, 480x272
#define LCD_CS   45
#define LCD_SCK  47
#define LCD_D0   21
#define LCD_D1   48
#define LCD_D2   40
#define LCD_D3   39
#define LCD_BL    1   // Hintergrundbeleuchtung
#define LCD_W   480
#define LCD_H   272

// Kapazitiver Touch (Variante C): GT911 ueber I2C
#define TP_SDA    8
#define TP_SCL    4
#define TP_INT    3
#define TP_RST   38

// Resistiver Touch (Variante R): XPT2046 ueber SPI
#define XPT_SCK  12
#define XPT_MOSI 11
#define XPT_MISO 13
#define XPT_CS   38
#define XPT_IRQ   3
