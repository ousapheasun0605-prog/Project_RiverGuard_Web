// RiverGuard boat firmware settings - EXAMPLE.
// Copy this file to config.h (same folder) and fill in WIFI_SSID / WIFI_PASS / AP_PASS / APN / MQTT_ID.
// config.h is in .gitignore so the real passwords never reach git. Keep both files in step when settings change.
//
// RECONSTRUCTED 2026-11-30: the original config.h was not available. Names come from the .ino.
// Pins from the KiCad schematic (board ESP32-S3-N16R8, schematic rev. of 2026-11-30 18:17), checked. Lines still marked CHECK
// (APN, shunt, direction signs) must be checked on the bench before the boat goes in the water. If the original config.h turns up, keep its values and copy over
// only the "Raspberry Pi link / PICK" block at the end.
//
// Keep this file OUT of git (Wi-Fi password, APN, MQTT). Commit a copy with the secrets blanked instead.
#ifndef RIVERGUARD_CONFIG_H
#define RIVERGUARD_CONFIG_H

// ---------------- links on/off ----------------
#define USE_WIFI 1            // ESP32's own dashboard (dashboard_page.h)
#define USE_LTE  1            // A7670G 4G -> MQTT -> web dashboard. 0 = bench test without SIM

// ---------------- Wi-Fi ----------------
#define WIFI_SSID "your-hotspot-name"          // "" = boat hotspot only (AP_SSID, http://192.168.4.1). Your phone hotspot / router (2.4 GHz! iPhone: "Maximize Compatibility" ON).
#define WIFI_PASS "your-hotspot-password"          // Empty or not found after 15 s -> the boat makes its own hotspot (AP_SSID below)
#define MDNS_NAME "riverguard-boat"   // page at http://riverguard-boat.local when on the same Wi-Fi
#define AP_SSID   "RiverGuard"
#define AP_PASS   "123456789"   // at least 8 characters. Change it before field use

// ---------------- motors / ESC ----------------
#define PIN_ESC_LEFT   7      // schematic: Motor_ESC_Left pin 3 = PIN7
#define PIN_ESC_RIGHT  42     // schematic: Motor_ESC_Right pin 3 = PIN42
// (GPIO 1/2 and 4/5 are the ultrasonic TRIG/ECHO pins, GPIO 21 the ESC tester: not used by this firmware)
#define CAR_ESC        1      // 1 = KK 25A car ESC (1500 us neutral, reverse allowed). 0 = forward-only ESC (1000 us = stop)
#define MAX_PCT        50     // throttle cap in %, for everything (manual, trips, PICK). speed <10-50>
#define ESC_ARM_MS     3000   // neutral at power-on so the ESCs arm
#define REVERSE_PAUSE_MS 300  // car ESC: brake -> neutral -> reverse needs a pause at neutral
#define MOTOR_L_DIR    -1     // -1 = forward BELOW 1500 us (Hong: forward + right OK this way). 1 = above. Test live: "dir 1 1"
#define MOTOR_R_DIR    1      // right motor flipped: mirrored props (Hong tested "dir -1 1" 2026-12-04, both push backward)
#define RAMP_UP_MS     0      // 0 = no soft start: both motors jump to the speed together (like the test sketch)
#define TURN_SIGN      1      // -1 if the boat turns the wrong way in trips (and PICK)
#define MANUAL_TIMEOUT_MS 1000  // MANUAL stops 1 s after the last drive command

// ---------------- GPS (UART1) ----------------
#define PIN_GPS_RX 17         // schematic net PIN17RX: ESP32 receives from the GPS TX
#define PIN_GPS_TX 18         // schematic net PIN18TX
#define GPS_LOST_MS 10000     // trip -> HOLD after 10 s without GPS fix

// ---------------- I2C: HMC5883L, MPU6050, INA219 ----------------
#define PIN_SDA 13            // schematic: PIN13 = SDA (GY-521, GY-271, INA219)
#define PIN_SCL 14            // schematic: PIN14 = SCL
#define HEADING_MIRROR 0      // 1 if the heading turns the wrong way when the boat turns right
#define HEADING_OFFSET 0.0f   // deg, so that hdg = 0 when the bow points north (check with a phone compass)
#define CAL_MS        20000   // compass calibration time
#define CAL_SPIN_PCT  25      // turn power during "cals"
#define INA_SHUNT_OHM 0.1f    // standard INA219 module (R100)             CHECK
#define INA_ON_BATTERY 0      // schematic: INA219 sits between the buck output (VCC) and the 5 V rail (V5), so it
                              // measures 5 V + electronics current, NOT the battery. 1 would read ~5 V as an empty
                              // battery and trigger "LOW BATTERY" at once. => no battery protection in firmware:
                              // watch the LiPo / ESC low-voltage cutoff until a battery divider is added.
#define BAT_CELLS      2      // 2S LiPo (only used when INA_ON_BATTERY 1). Schematic net is called V12: CHECK the pack
#define BAT_RETURN_V   7.25f  // electronics v0.1: return-home threshold (3.62 V/cell)

// ---------------- GPS trips (A -> B -> A) ----------------
#define ARRIVE_M      4.0     // "arrived" radius (NEO-8M is only ~2-3 m accurate)
#define SLOW_M        10.0    // slow down to 60 % inside this distance
#define KP_NAV        1.0f    // % turn per degree of heading error
#define SPIN_ERR      60      // heading error (deg) above which the boat turns in place
#define MAX_TRIP_MIN  30      // trip -> HOLD after 30 min

// ---------------- 4G A7670G + MQTT ----------------
#define PIN_LTE_RX   16       // schematic net PIN16RX: ESP32 receives from the A7670G TX
#define PIN_LTE_TX   15       // schematic net PIN15TX
#define PIN_LTE_PWR  -1       // schematic: no PWRKEY wire (module powers on by itself)
#define LTE_BAUD     115200
#define LTE_DEBUG    0        // 1 = print every AT line on Serial (also goes to the Pi when it is connected)
#define APN          "metfone"   // Metfone Cambodia (no user / password needed)
#define MQTT_BROKER  "tcp://broker.hivemq.com:1883"   // PUBLIC broker: anyone who knows the topic can drive the boat.
                                                       // Switch to a private broker with a password before field use.
#define MQTT_ID      "riverguard-boat-CHANGE-ME"      // must be unique on a public broker
#define TOPIC_TELE   "riverguard-itc/telemetry"       // must match BOAT_TOPIC_PREFIX in the web .env
#define TOPIC_CMD    "riverguard-itc/cmd"
#define TELE_MS      5000     // 4G telemetry interval. 1000-2000 gives a smoother live map (more data)

// ---------------- sonars: 2x FD07-3, front-left + front-right (added 2026-12-02) ----------------
#define USE_SONAR       1      // 0 = no sonars, no obstacle stop
#define PIN_SONAR_L_A   1      // front-left : schematic PIN1TRIX   (firmware listens on both wires,
#define PIN_SONAR_L_B   2      //              schematic PIN2ECHO    uses whichever one sends)
#define PIN_SONAR_R_A   3      // front-right: schematic PIN3TRIX
#define PIN_SONAR_R_B   4      //              schematic PIN4ECHO
#define SONAR_STOP_CM   50     // closer than this: stop (+ turn away in trips / PICK)
#define SONAR_SIDE_CM   80     // one side closer than this: steer away (trips / PICK)
#define SONAR_TURN_PCT  30     // turn power when stopped by an obstacle

// ---------------- Raspberry Pi link / PICK mode (added 2026-11-30, see PI_LINK_V2.md) ----------------
#define PI_LINK_ENABLED   1      // 0 = ignore the Pi completely ("pick" refused)
#define PI_PROTO_V        2      // message version the firmware accepts
#define PI_TIMEOUT_MS     500    // no new Pi message for this long -> PICK motors off (Pi sends 10 per second)
#define PI_MAX_AGE_MS     800    // target from a frame older than this is not used (detector ~240 ms + link)
#define PI_BEARING_SIGN   1      // -1 if the camera image is mirrored (bottle on the LEFT shows + bearing)
#define CAM_YAW_OFFSET    0.0f   // deg, camera axis vs bow (+ = camera points right). Measure on the final mount
#define PICK_PCT          20     // DEFAULT PICK speed % (throttle + turn cap). Live: "pickspeed <n>"
#define KP_PICK           0.8f   // % turn per degree of error toward the target
#define PICK_SPIN_ERR     30     // error (deg) above which PICK turns in place first
#define PICK_COAST_MS     1500   // keep going straight this long after a big target left the view (into the net)
#define PICK_COAST_SIZE   0.12f  // "big" = box width / frame width at least this (only then coast)
#define PICK_LOST_HOLD_MS 5000   // Pi silent this long during PICK -> HOLD (must send "pick" again)
#define MAX_PICK_MIN      15     // PICK -> HOLD after 15 min
#define PICK_MAX_DIST_M   150    // PICK -> HOLD if farther than this from home A (needs home set + GPS fix). 0 = off

// ---------------- per-motor start offset / trim (added 2026-12-03) ----------------
#define MOTOR_L_NEUTRAL_US 0    // ESC stop point in us, 0 = 1500. Motor creeps by itself? find it with "neutral 1470 1500"
#define MOTOR_R_NEUTRAL_US 0
#define MOTOR_L_START_PCT 0     // % where the LEFT motor starts turning. Raise the motor that starts LATE (e.g. 3-8)
#define MOTOR_R_START_PCT 8     // % where the RIGHT motor starts turning
#define MOTOR_L_TRIM_PCT  100   // % power for the left motor (50-100). Lower the stronger side if the boat drifts
#define MOTOR_R_TRIM_PCT  80    // right motor is faster (Hong 2026-12-03). Live: "trim 100 80"

// ---------------- old Pi lines "T,<offset>,<area>" / N / G / S (pi_trash_follow.py) ----------------
#define PI_V1_HFOV        100.0f   // camera horizontal view (deg); offset +-100 = image edge
#define PI_V1_AGE_MS      250      // assumed frame age for these lines

// ---------------- PICK speed vs camera fps (added 2026-12-03) ----------------
#define PICK_FPS_SPEED    1        // 1 = PICK speed follows the Pi detection fps ("fpsspeed on|off" to change live)
#define PICK_FPS_FULL     8.0f     // fps for full PICK_PCT speed. e.g. 4 fps -> half speed
#define PICK_MIN_PCT      8        // slowest PICK speed %

// ---------------- Pi link port (added 2026-12-03) ----------------
#define PI_LINK_UART      1        // 1 = jumper wires: Pi GPIO14 TX (pin 8) -> GPIO10, Pi GPIO15 RX (pin 10) <- GPIO11, GND-GND
                                   // 0 = Pi on the S3 native USB port (/dev/ttyACM0)
#define PIN_PI_RX         10       // S3 receives from the Pi
#define PIN_PI_TX         11       // S3 sends to the Pi
#define PI_BAUD           115200   // same in the Pi script (/dev/serial0)

#if PICK_PCT > MAX_PCT
#error "PICK_PCT must not be above MAX_PCT"
#endif

#endif  // RIVERGUARD_CONFIG_H
