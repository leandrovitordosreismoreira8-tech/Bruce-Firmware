#include "CYD28_TouchscreenR.h"
#include "core/bus_HAL.h"
#include "core/powerSave.h"
#include "core/utils.h"
#include "hal/bright/bright.h"
#include "hal/device.h"
#include "hal/inputs/touch.h"
#include <Arduino.h>
#include <interface.h>

// Pinagem dos modulos (SPI compartilhado: SCK=12, MOSI=11, MISO=13)
#define MY_SCK 12
#define MY_MISO 13
#define MY_MOSI 11
#define MY_SD_CS 17
#define MY_CC1101_CS 38
#define MY_CC1101_GDO0 39
#define MY_NRF1_CS 18
#define MY_NRF1_CE 21
#define MY_NRF2_CS 48 // segundo NRF24: sem uso no firmware, so mantido desmarcado
#define MY_SDA 40     // PN532 (I2C)
#define MY_SCL 41
#define MY_GPS_RX 9 // TX do GPS -> GPIO 9

extern CYD28_TouchR touch; // defined by hal/inputs/touch.cpp

static DeviceTouch touchCfg() {
    DeviceTouch cfg;
    // The XPT2046 reports rotation 2 coordinates
    // rotation:       0      1      2      3
    const bool swapXY[4] = {true, false, true, false};
    const bool mirrorX[4] = {false, false, true, true};
    const bool mirrorY[4] = {false, true, true, false};
    for (int i = 0; i < 4; i++) {
        cfg.SwapXY[i] = swapXY[i];
        cfg.MirrorX[i] = mirrorX[i];
        cfg.MirrorY[i] = mirrorY[i];
    }
    return cfg;
}

void _setup_gpio() {
    // Deixa todos os dispositivos SPI desmarcados (CS em HIGH) antes de iniciar
    const uint8_t csPins[] = {
        TFT_CS, XPT2046_SPI_CONFIG_CS_GPIO_NUM, MY_SD_CS, MY_CC1101_CS, MY_NRF1_CS, MY_NRF2_CS
    };
    for (uint8_t i = 0; i < sizeof(csPins); i++) {
        pinMode(csPins[i], OUTPUT);
        digitalWrite(csPins[i], HIGH);
    }

    bruceConfigPins.i2c_bus = {(gpio_num_t)MY_SDA, (gpio_num_t)MY_SCL}; // sda, scl (PN532)
    bruceConfigPins.rfTx = -1;
    bruceConfigPins.rfRx = -1;
    bruceConfigPins.irTx = 42;
    bruceConfigPins.irRx = 10;
    bruceConfigPins.uart_bus = {(gpio_num_t)MY_GPS_RX, (gpio_num_t)-1}; // rx, tx
    bruceConfigPins.gps_bus = {(gpio_num_t)MY_GPS_RX, (gpio_num_t)-1};  // rx, tx (so o TX do GPS esta ligado)
    bruceConfigPins.badusb_bus = {(gpio_num_t)-1, (gpio_num_t)-1};      // rx, tx (none available)

    // Barramento SPI generico (drivers sem barramento proprio); sem CS para nao tocar na tela
    bruceConfigPins.outer_bus = {(gpio_num_t)MY_SCK, (gpio_num_t)MY_MISO, (gpio_num_t)MY_MOSI, GPIO_NUM_NC};
    bruceConfigPins.PN532_bus = {(gpio_num_t)MY_SCK, (gpio_num_t)MY_MISO, (gpio_num_t)MY_MOSI, GPIO_NUM_NC};

    bruceConfigPins.CC1101_bus = {
        (gpio_num_t)MY_SCK,
        (gpio_num_t)MY_MISO,
        (gpio_num_t)MY_MOSI,
        (gpio_num_t)MY_CC1101_CS,
        (gpio_num_t)MY_CC1101_GDO0,
        GPIO_NUM_NC
    }; // sck,miso,mosi,cs,gdo0,gdo2
    bruceConfigPins.NRF24_bus = {
        (gpio_num_t)MY_SCK,
        (gpio_num_t)MY_MISO,
        (gpio_num_t)MY_MOSI,
        (gpio_num_t)MY_NRF1_CS,
        (gpio_num_t)MY_NRF1_CE
    }; // sck,miso,mosi,cs(ss),ce
    bruceConfigPins.SDCARD_bus = {
        (gpio_num_t)MY_SCK, (gpio_num_t)MY_MISO, (gpio_num_t)MY_MOSI, (gpio_num_t)MY_SD_CS
    }; // sck,miso,mosi,cs

    bruceConfig.colorInverted = 0;
    bruceConfigPins.rotation = 1;

    // Botoes com pull-up interno: ligue cada botao entre o pino e o GND
    const uint8_t btns[] = {
        PIN_BTN_UP, PIN_BTN_DOWN, PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_OK, PIN_BTN_ESC
    };
    for (uint8_t i = 0; i < sizeof(btns); i++) { pinMode(btns[i], INPUT_PULLUP); }

    pinMode(XPT2046_SPI_CONFIG_CS_GPIO_NUM, OUTPUT);
    digitalWrite(XPT2046_SPI_CONFIG_CS_GPIO_NUM, HIGH);
}

void _post_setup_gpio() {
#ifdef TFT_BL
    hal_bright_attach(TFT_BL);
    hal_bright_set(TFT_BL, 100);
#endif
    // Touch no mesmo barramento SPI da tela
    if (!hal_touch_init(touchCfg(), 0, true)) {
        Serial.println("Touch IC not Started");
    } else Serial.println("Touch IC Started");
}

void _setBrightness(uint8_t brightval) {
#ifdef TFT_BL
    hal_bright_set(TFT_BL, brightval);
#endif
}

void InputHandler(void) {
    static unsigned long lastTouch = 0;
    static unsigned long lastBtn = 0;

    if (millis() - lastTouch > 200 || LongPress) {
        BruceTouchPoint t;
        if (hal_touch_read(touchCfg(), t)) {
            lastTouch = millis();
            hal_touch_apply(t);
        } else touchPoint.pressed = false;
    }

    // Botoes fisicos (ativos em LOW por causa do pull-up interno)
    if (millis() - lastBtn < 200 && !LongPress) return;

    bool u = digitalRead(PIN_BTN_UP) == LOW;
    bool d = digitalRead(PIN_BTN_DOWN) == LOW;
    bool l = digitalRead(PIN_BTN_LEFT) == LOW;
    bool r = digitalRead(PIN_BTN_RIGHT) == LOW;
    bool s = digitalRead(PIN_BTN_OK) == LOW;
    bool b = digitalRead(PIN_BTN_ESC) == LOW;

    if (u || d || l || r || s || b) {
        lastBtn = millis();
        if (!wakeUpScreen()) AnyKeyPress = true;
        else return;
    }

    if (b) {
        EscPress = true;
        return;
    }
    if (l) PrevPress = true;
    if (r) NextPress = true;
    if (u) UpPress = true;
    if (d) DownPress = true;
    if (s) SelPress = true;
}

void powerOff() {}

void checkReboot() {}
