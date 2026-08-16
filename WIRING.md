# SentinelNet — Wiring Guide

This covers the v1 single-board build. The relay/pump/power section applies
to both v1 and v2 — only the signal pins move.

## v2 split-board pinout (current)

| Board | Pin | Function |
|-------|-----|----------|
| ESP32-C3 Super Mini | GPIO 7 | Pan servo signal |
| ESP32-C3 Super Mini | GPIO 5 | Tilt servo signal |
| ESP32-C3 Super Mini | GPIO 6 | Relay IN (pump) |
| ESP32-C3 Super Mini | GPIO 20 | UART RX ← camera board TX |
| ESP32-C3 Super Mini | GPIO 21 | UART TX → camera board RX (optional) |
| XIAO ESP32-S3 Sense | D6 (GPIO 43) | UART TX → C3 RX |
| XIAO ESP32-S3 Sense | D7 (GPIO 44) | UART RX ← C3 TX (optional) |

![SentinelNet v2 split-board wiring diagram](docs/wiring-diagram.svg)

## v1 single board: XIAO ESP32-S3 Sense

| XIAO Pin | GPIO | Function |
|----------|------|----------|
| D0 | 1 | Pan servo signal |
| D1 | 2 | Tilt servo signal |
| D2 | 3 | Relay IN (pump) |
| 5V | — | Relay VCC + servo power |
| GND | — | Common ground |

Camera is built into the Sense expansion board — no wiring needed.

## Servo Wiring

```
Pan servo:
  Signal (orange/white) → D0
  VCC (red)             → 5V
  GND (brown/black)     → GND

Tilt servo:
  Signal (orange/white) → D1
  VCC (red)             → 5V
  GND (brown/black)     → GND
```

## Pump + Relay

```
XIAO D2 (GPIO 3)  → Relay IN
XIAO 5V            → Relay VCC
XIAO GND           → Relay GND

Battery (+) → Relay COM
              Relay NO → R385 pump (+)
                         R385 pump (-) → Battery GND
```

## Power Options

### USB-C (dev/testing)
Just plug XIAO into USB-C. Servos draw from 5V rail. Pump needs
external battery through the relay (USB can't supply 2A for the pump).

### Battery (deployed)
```
7-12V Battery
  ├── Buck converter → 5V → XIAO 5V pin + servo VCC
  └── Relay COM → pump (full battery voltage)
```

## Assembly Notes

```
        ┌─────────────┐
        │   CAMERA     │  ← XIAO Sense expansion board
        │  ┌───────┐   │
        │  │ XIAO  │   │  ← XIAO ESP32-S3
        │  └───────┘   │
        └──────┬────────┘
               │
        ┌──────┴────────┐
        │  TILT SERVO   │  ← Tilts camera + nozzle up/down
        └──────┬────────┘
               │
        ┌──────┴────────┐
        │  PAN SERVO    │  ← Rotates entire turret left/right
        └──────┬────────┘
               │
        ┌──────┴────────┐
        │    BASE       │  ← Fixed mount (3D printed)
        │  [RELAY]      │
        │  [PUMP]       │
        │  [BATTERY]    │
        └───────────────┘
```

Nozzle mounts alongside camera on the tilt bracket so they aim together.
