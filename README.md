# SentinelNet: From a Stubbed Water-Spray Idea to an AI Deterrent on Arduino UNO Q

A camera-and-pump turret that spots cats in the yard and gives them a gentle, harmless squirt of water — no poison, no shock, no ultrasound that upsets the local birdlife.

## Origin story

My neighbours seem to own a lot of cats. On average we get around 7 visits to the front and back of our house. We also love birds and have lots of native trees next to our house. Unfortunately the more the cats visit the more the native bird population seems to decrease.

Also, and the main motivation for this project - the cats seem to delight in using our lawn as a toilet. It's as disgusting as it sounds.

We don't want to harm any animals although we would be much happier and might help the nearby bird population if we can track and discourage cat visits.

The more we talked with people about it we realised this is a common issue, and when you google it, its clearly an issue in most neighbourhoods globally with regards to other domestic and non-domestic animals. There are limited option to humanely deter animals from entering spaces they are not welcome.

## Technology to deter cats humanely

Simple Google searches suggested throwing spices, chile, curry, pepper and coffee through the garden. Apparently cats are quite sensitive to these strong aromas. None of this worked for more than a few days.

Next we looked at a few simple options like motion detectors trigger an irrigation system to turn on and spray the cat - and whilst great in theory, we found the scarce water and inaccuracy problematic.

Then we considered other tech like ultrasound. Apparently some cats hate it although others get used to it so its likely a short term deterrent - and it can have a negative impact on birdlife.

Then I started reading about object recognition at the edge, done on the Seeed XIAO ESP32-S3 using a mere 16mb of flash.

The goal became - can I build a 4 wheeled robot to patrol the yard, to spot and spray water at unwelcome guests?

Given I had never built anything like this before I split this into 4 main projects:

- Mobility
- Electronics
- 3d Printing and design
- AI edge object recognition

### Mobility

I started with a simple indoor mecanum-wheeled 4WD base plate. I opted to experiment with 4 cheap TT motors, VL53L1X on a 9g servo sweeping as a cheap LIDAR, a PCA9685 and 2 x TB6612 motor drivers. The power source is 2 x 18650s and a 5V buck converter to a ESP32-C3 supermini.

With this setup I created a SLAM capability with various cool functions; occupancy-grid mapping, BFS path planning, a full mission system (EXPLORE/GOTO/PATROL/DOCK), IMU-based heading.

I added a small water turret on board with pan/tilt config for pointing it using another pair of 9g servos.

Key observations and learnings were that mecanum wheels are notoriously tricky for maintenance, outdoors and without encoder on the wheels (and mecanum wheels slip) true odometry is not possible. Also I probably need 1L of water so this platform and chassis is not going to cope.

### Electronics

A few key lessons;

a) Cheap BMS are a waste of money.

b) Cheap batteries tend to disappoint on capacity and discharge rates. Discharge rates are crucial.

c) Sometimes modules are cheap, but when you put 3 together you very quickly get to thinking - making something purpose built would be quite sensible here

d) Always design your 3D print housings with sensible holders, stability, supports for key chip plates, double sided sticky tape if your best friend.

e) Ideally design your chips that get flashed to be placed with super easy access and robust fixture so you dont stress and damage other wires.

### 3d Printing and design

Be prepared to be VERY patient. Always check on line designs before printing to avoid disappointment.

Stainless Steel Vernier calipers are essential.

### AI edge object recognition

Desktop tests:

Edge Impulse flashing Seeed studio purpose built Yolo models work out of the box in 5 minutes.

Training a model is easy, but like all models - its bad data in, bad data out. I trained a model that had lower accuracy that the off the shelf pre-built ones so ran with YOLOv8.

**V1 — single-board proof of concept.** One microcontroller doing camera capture, pan/tilt servo control, pump triggering, and WiFi hosting all at once. It worked well enough to prove the concept, but asking one chip to juggle a video stream, real-time positioning, and a web UI simultaneously was never going to scale and suffered overheating.

**V2 — split architecture.** I broke it into two boards: a dedicated camera board handling the video stream and bridging frames over UART, and a separate control board handling positioning, pump triggering, and its own lightweight web UI (Server AP on on ESP32-C3). I tried leaving this outside but of course the battery life and not knowing if it detected and sprayed water at the right time was an issue.

**V3 — the detour that pointed at the real fix.** Most recently, I started routing detection through a dedicated vision AI module over shared WiFi and ran YOLOv11 on a laptop with a GPU and 8GB VRAM (see [`yolo/detect.py`](yolo/detect.py)).

I opted to have it try one WiFi, if failed try the next available. Then send a Telegram bot message with the Wifi logged onto and a photo to see what was present.

## What worked / what didn't

A few of these are worth including in the write-up honestly, because they're exactly the kind of integration problems that don't show up until you've built the real thing:

3D design and printing is a skill in of itself. This was my first time designing in Onshape and using a 3D printer. Expect lots of time to do trial and error testing (setting z-scores etc).

The number of flashes meant I broke the camera. Turned out a raw sensor reset or manual exposure pulse could leave the sensor output corrupted on reconnect. Fix: re-apply every sensor setting and deliberately drain the first ~20 stale frames on every new stream connection (see [`v2-split-board/src/camera_main.cpp`](v2-split-board/src/camera_main.cpp), `streamTask`). I built a standalone isolation rig — bare WiFi AP, bare MJPEG stream, pass/fail LED codes — just to separate hardware fault from software fault while chasing this (see [`camera_test.cpp`](v2-split-board/src/camera_test.cpp)).

The board would hang with no recovery path. I found Claude code 1/5 here, but Codex 5/5 for handling errors better. Still, reboots were a bug not a feature.

Misdiagnosis costs time. Stream drops, Wifi issue, failed alert messages, random disconnects. => disconnected WiFi antenna on the camera board.

The video stream could only serve one client at a time. A leftover browser tab or stale viewer window could starve out a fresh connection. I ended up rewriting the detection client from a standard video-capture library to a custom JPEG-marker scanner with an auto-reconnect thread, just to survive that (see `FreshFrame` in [`yolo/detect.py`](yolo/detect.py)).

IMU drift was never really corrected. Needed to get wheels with encoders.

## XIAO ESP32-S3 detour — and why it finally broke

Before landing on the Grove Vision AI V2, I spent days with the on-camera-board approach work using a XIAO ESP32-S3 running a small YOLO model directly on the camera module itself. It taught me more about power design than about computer vision.

Repeated flashing eventually killed the board. Iterating on the model and firmware meant reflashing the S3 constantly. I think I damaged the camera ribbon as the photos sent ot the Telegram bot were just a GREEN screen.

Brownouts are the real recurring enemy. Running a small YOLO model directly on the camera-equipped S3 was a heavy ask for that chip, and the combined load of inference, WiFi, and peripheral drive pushed the system into repeated brownout resets. To try to spread that load, I moved to a two-ESP32 structure — splitting camera/inference duties from the control duties — which helped, but didn't eliminate the problem.

The power path looked fine on paper and still wasn't. The system ran off a 3S 18650 pack through a 5V buck converter, driving a small power relay and small servos. Reasonable-looking power budget on paper, but the transient current spikes from Wi-Fi association and inference bursts were enough to brown out the system regardless. Maybe I need to add a few more capacitors, upgrade to higher discharge, upgrade the BC to allow high A's, be selective in sequence with running servos and camera actions to reduce load on the system.

Staged boot-up as a mitigation. I ran a series of tests to sequence power-up — bringing subsystems online in stages rather than all at once — specifically to reduce brownout risk at the moment of highest transient load. It reduced the failure rate but never eliminated it.

WiFi reliability was a persistent source of pain, echoing the same fragile-wireless-link problem from the earlier camera board work — which is ultimately what pushed the decision to move to a streamed approach instead of on-device inference, so the reliability of the model output wouldn't be tangled up with the reliability of the radio link and the compute budget on the same chip.

One diagnostic trick saved a lot of time: pushing WiFi signal strength and an image snapshot to a Telegram channel on each cycle. Being able to glance at a phone and see both "how strong is the link right now" and "what does the camera actually see" side by side made a huge difference.

Motion sensors never worked out. I tried several off-the-shelf PIR/motion sensors as a cheaper trigger path, but most were too unreliable or too short-lived to depend on. This is part of why the project leaned so heavily on the camera/vision path instead of a simple motion trigger.

## Grove Vision AI V2

I had to get a new camera to experiment properly. Off the shelf, cat detection worked immediately with Seeed's own tooling — a strong early signal that offloading inference to dedicated NPU hardware, rather than fighting a general-purpose WiFi MCU to do vision on top of everything else, was the right direction. That experiment lives in [`vision-ai-v2/`](vision-ai-v2/).

That's when I saw this competition and got the Arduino Uno Q. I thought it would be interesting to test the camera MIPI feed into the Arduino to see what you can do with 4GB RAM. I saw what was possible with 16MB flash and it was neat but frustrating. The Grove was a set in a better direction but I was wary it might have similar limitations, so wanted to do a side by side.

Unfortunately the Arduino Media Carrier has been out of stock. So I took the open source designs and asked Fable to recreate and audit it for me.

**Attribution: the dual MIPI-CSI shield design is [Camemake](https://github.com/Camemake)'s open-hardware work — [`Camemake-Arduino-Uno-Q-Vision-Adaptor`](https://github.com/Camemake/Camemake-Arduino-Uno-Q-Vision-Adaptor), GPL-3.0. I did not design this PCB.** It's in [`hardware/uno-q-mipi-shield/`](hardware/uno-q-mipi-shield/) — see [`ATTRIBUTION.md`](hardware/uno-q-mipi-shield/ATTRIBUTION.md) there for the full credit and licensing note (that folder is GPL-3.0, separate from the rest of this repo).

I never got around to printing the design but and sharing it on github so others can see - we did spot a BOM error.

## ArduinoUNO Q is very powerful in this setting

This is the part that matters for the entry: SentinelNet's history is basically a year long journey to see what this hardware can do in a real world setting.

The problem UNO Q's dual-brain design is built to solve.

The V2 split — a camera board and a control board talking over WiFi/UART — is precisely the kind of inter-board link that caused the antenna fault, the stream-starvation bug, days of misdiagnosis. It's also the same class of problem behind the ESP32-S3 brownouts: two (or more) independently-powered radios and compute loads fighting over a shared, fragile power and comms budget. On UNO Q, camera capture and detection live on the Linux side; positioning and pump control live on the STM32 side — same logical split, but connected by Arduino's Bridge RPC over an internal link instead of a physical WiFi hop or a UART bridge that can fray, drop, or brown out.

The V3 detour — routing detection through a dedicated AI vision module over serial instead of a flaky WiFi stream — was the right idea, just built on the wrong host. UNO Q's Linux side runs that inference natively, on-board, with no serial bridge to a third module required at all. This also saves the need for the laptop with GPU to be on in order to detect wildlife.

## Current state and what's left

SentinelNet is being rebuilt on the Arduino UNO Q: camera and species-classification inference — via the Grove Vision AI V2's onboard NPU — feeding into pan/tilt positioning and pump triggering owned by the STM32 real-time side, the two talking over Bridge instead of WiFi. The goal is to get or create a Media Carrier to take high quality raw images directly process them on board and not use a Grove at all (its used because its what I have).

---

*The sections below are repo reference material, not part of the write-up above.*

## Repo layout

```
sentinelnet/
├── v1-single-board/     V1: everything on one XIAO ESP32-S3 Sense
├── v2-split-board/      V2: camera board + control board over UART (current baseline)
├── vision-ai-v2/        Grove Vision AI V2 detour, USB serial, on-device NPU
├── hardware/
│   └── uno-q-mipi-shield/  Dual-CSI shield for UNO Q, fab-ready, GPL-3.0 (Camemake), not yet ordered
├── yolo/                Laptop-side YOLO detector used with v2 (MJPEG + UDP)
├── scripts/             Launcher script (Windows)
├── WIRING.md            Pin references and assembly notes
└── secrets.ini.example  Template for WiFi/Telegram credentials (copy → secrets.ini)
```

## Hardware

![SentinelNet v2 split-board wiring diagram](docs/wiring-diagram.svg)

- XIAO ESP32-S3 Sense (camera)
- ESP32-C3 Super Mini (control, v2 only)
- 2x hobby servo (pan/tilt)
- Small relay + R385 water pump
- 7–12V battery + 5V buck converter (or USB-C for bench testing)
- Grove Vision AI V2

See [WIRING.md](WIRING.md) for pinouts and assembly.

## Building it

Firmware is [PlatformIO](https://platformio.org/) based.

1. Copy `secrets.ini.example` to `secrets.ini` in the repo root and fill in
   your own WiFi and (optional) Telegram credentials. `secrets.ini` is
   gitignored — never commit it.
2. Open `v2-split-board/` (or `v1-single-board/`) in VS Code / PlatformIO.
3. `pio run -e camera -t upload` and `pio run -e control -t upload` for v2,
   or `pio run -t upload` for v1.

For the laptop-side YOLO detector:

```
pip install -r yolo/requirements.txt
python yolo/detect.py --ip <camera-board-ip>
```

Telegram alerts are optional everywhere in this repo — pass `--tg-token` /
`--tg-chat` to the Python scripts, or set `TG_TOKEN` / `TG_CHAT` as
environment variables. Nothing will break if you skip them.

## Safety note

This deters, it doesn't harm: the only thing it fires is water, with a
hard-coded max-on timer in firmware so a stuck trigger can't run the pump
indefinitely. It's built to be safe for cats, birds, and anything else that
wanders through the yard.
