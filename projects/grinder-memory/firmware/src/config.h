#pragma once
// Pins and fixed hardware constants. Runtime settings (limits, current, speed) live in settings.h.

// TMC2209
#define PIN_STEP 25
#define PIN_DIR 26
#define PIN_EN 27            // low = driver enabled
#define PIN_TMC_RX 16        // ESP32 RX  <- TMC PDN_UART
#define PIN_TMC_TX 17        // ESP32 TX  -> 1k -> TMC PDN_UART
#define TMC_R_SENSE 0.11f    // BTT/Fysetc TMC2209 boards
#define TMC_ADDR 0b00

// AS5600 encoder (on the motor's rear shaft)
#define PIN_SDA 21
#define PIN_SCL 22

// Optional inputs (set to -1 if not fitted)
#define PIN_INDEX 34         // hall sensor on the burr collar, active low
#define PIN_RUNNING 35       // "grinder motor running" signal, active high
#define PIN_BTN_A 32         // recall preset 1 (to GND)
#define PIN_BTN_B 33         // recall preset 2 (to GND)

// Grind switch relay (NO contact in parallel with the stock momentary switch).
// The coil needs BOTH: GRIND_EN high (instant stop) AND the watchdog monostable kept
// retriggered by GRIND_KEEPALIVE pulses. If the ESP hangs or dies, the relay drops.
#define PIN_GRIND_EN 4
#define PIN_GRIND_KEEPALIVE 13
#define KEEPALIVE_HZ 20

// Optional scale under the cup/portafilter (HX711, set to -1 if not fitted)
#define PIN_HX711_DOUT 18
#define PIN_HX711_SCK 19

// Mechanics
#define MOTOR_FULL_STEPS 200
#define MICROSTEPS 16
// Motor turns per knob turn (20T motor pulley, 40T knob pulley = 2.0). 1.0 for a direct coupler.
#define BELT_RATIO 2.0f
// Flip if "coarser" turns the motor the other way.
#define MOTOR_DIR_INVERT false
// Flip if the encoder counts down when the motor turns "coarser".
#define ENCODER_INVERT false

#define STEPS_PER_KNOB_TURN (MOTOR_FULL_STEPS * MICROSTEPS * BELT_RATIO)
#define ENC_COUNTS_PER_KNOB_TURN (4096.0f * BELT_RATIO)

// Motion behaviour
#define OVERSHOOT_TURNS 0.25f        // finish every move from the coarse side
#define ARRIVE_TOLERANCE_TURNS 0.01f
#define STALL_LAG_TURNS 0.125f       // encoder behind command by this much = stall
#define HAND_MOVE_THRESHOLD 0.02f
#define HAND_SETTLE_MS 1500
#define BOOT_MOVED_COUNTS 341        // ~30 deg on the motor shaft while powered off -> not trusted

#define MAX_PRESETS 16
#define MDNS_NAME "grinder"
#define SETUP_AP_SSID "grinder-setup"
