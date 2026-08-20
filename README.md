# SentinelNet

**From a stubbed water-spray idea to an AI deterrent on Arduino UNO Q.**

A camera-and-pump turret that spots cats in the yard and gives them a gentle,
harmless squirt of water — no poison, no shock, no ultrasound that upsets the
local birdlife. This repo holds the ESP32-based iterations that got the idea
working, plus the lessons that are now driving a rebuild on the Arduino UNO Q.

## Origin story

My neighbours seem to own a lot of cats. On average we get around 7 visits to
the front and back of our house a day. We also love birds, and we have lots
of native trees next to our house — the more the cats visit, the more the
native bird population seems to decrease.

The bigger motivation, though, honestly: the cats treat our lawn as a toilet.
It's as disgusting as it sounds.

We don't want to harm any animals, but we'd be a lot happier — and the local
birds probably would too — if we could track and discourage cat visits. The
more we talked with people about it, the more we realised this is a common
problem. It's an issue in most neighbourhoods globally, with a wide range of
domestic and non-domestic animals, and there are surprisingly few humane
options.

## Why the usual humane deterrents don't work

- **Spices, chili, coffee grounds** — cats are sensitive to strong aromas,
  but it stops working within a few days.
- **Motion-triggered irrigation** — good in theory, but scarce water and poor
  aim make it a blunt instrument.
- **Ultrasound** — some cats hate it, but many get used to it, so it's a
  short-term deterrent at best, and it can bother birdlife too.

That's what pushed me toward object detection at the edge — species-aware
targeting instead of a blind trigger.

## Origins in a bigger robot

Back in late March, I was building a mecanum-wheeled 4WD robot — occupancy-grid
mapping, BFS path planning, a full mission system (EXPLORE/GOTO/PATROL/DOCK),
IMU-based heading, the works. It had a small water sprayer on board for gentle
pest deterrence, and I'd even scaffolded the pan/tilt config for aiming it —
`SPRAYER_PAN_CHANNEL` and friends. But it never got built. The state machine
had a `STATE_SPRAYING` case that was pure dead code. On the controller, the
joystick axis meant for aiming the sprayer was labeled, literally, `// unused`.

Two days after starting that robot, I'd already sketched a wiring doc for a
standalone version of just the water-spray deterrent idea. But I didn't touch
it for a month — the mapping and navigation work ate all the runway. Once
that wrapped up, the orphaned deterrent-unit idea became its own project.
That project is what's now SentinelNet.

## Three iterations to get here

This repo is organized around three iterations, each in its own folder:

| Folder | Iteration | What it is |
|---|---|---|
| [`v1-single-board/`](v1-single-board/) | V1 | One chip does everything — camera, servos, pump, WiFi. Reference point only. |
| [`v2-split-board/`](v2-split-board/) | V2 | Camera board + control board, split across two chips over UART. Where most of the real engineering happened. |
| [`vision-ai-v2/`](vision-ai-v2/) | V3 | Detour: routing detection through a Grove Vision AI V2 module over USB serial instead of a WiFi MJPEG stream. |

**V1 — single-board proof of concept.** One microcontroller doing camera
capture, pan/tilt servo control, pump triggering, and WiFi hosting all at
once. It worked well enough to prove the concept, but asking one chip to
juggle a video stream, real-time positioning, and a web UI simultaneously was
never going to scale. Kept around now only as a reference point.

**V2 — split architecture.** I broke it into two boards: a dedicated camera
board handling the video stream and bridging frames over UART, and a separate
control board handling positioning, pump triggering, and its own lightweight
web UI. This is where most of the real engineering — and most of the real
debugging — happened.

**V3 — the detour that pointed at the real fix.** Most recently, I started
routing detection through a dedicated vision AI module over USB serial
instead of a WiFi MJPEG stream, specifically to get away from how fragile
that wireless video link had turned out to be. That experiment never got
fully merged into the main build, but it was the right instinct — just aimed
at the wrong underlying architecture.

## What actually went wrong (and what it taught me)

A few of these are worth including honestly, because they're exactly the kind
of integration problems that don't show up until you've built the real thing:

- **The camera kept going solid green.** Turned out a raw sensor reset or
  manual exposure pulse could leave the sensor output corrupted on
  reconnect. Fix: re-apply every sensor setting and deliberately drain the
  first ~20 stale frames on every new stream connection (see
  [`v2-split-board/src/camera_main.cpp`](v2-split-board/src/camera_main.cpp),
  `streamTask`). I built a standalone isolation rig —
  [`camera_test.cpp`](v2-split-board/src/camera_test.cpp): bare WiFi AP, bare
  MJPEG stream, pass/fail LED codes — just to separate hardware fault from
  software fault while chasing this.

- **The board would hang with no recovery path.** There was no hardware
  watchdog at all in the early version. Added one (`esp_task_wdt_*` in the
  v2 camera firmware).

- **Two days lost to a misdiagnosis.** Stream drops, failed alert messages,
  random disconnects — I was convinced it was buck-converter power noise. It
  wasn't. It was a frayed WiFi antenna on the camera board. A lot of the
  defensive tooling I built during that window — dual-path alerting with
  failure logging, a diagnostic probe script
  ([`yolo/stream_probe.py`](yolo/stream_probe.py)), a preflight check in
  [`scripts/CatHunter.bat`](scripts/CatHunter.bat) that tells you to reseat
  the camera ribbon or power-cycle the board — is really a monument to two
  days of chasing the wrong root cause.

- **The video stream could only serve one client at a time.** A leftover
  browser tab or stale viewer window could starve out a fresh connection. I
  ended up rewriting the detection client from a standard video-capture
  library to a custom JPEG-marker scanner with an auto-reconnect thread (see
  `FreshFrame` in [`yolo/detect.py`](yolo/detect.py)), just to survive that.

- **Honest gap: IMU drift was never actually corrected**, on the mapping
  robot this project spun out of. I knew encoders alone wouldn't cut it and
  that periodic scan-matching could correct heading drift over time — but
  that correction logic was only ever a stubbed hook, never implemented.

None of these are exotic problems. They're the ordinary tax of splitting one
system across two independently-booting boards tied together by WiFi and
UART — camera resets that don't fully reset, a physical connection nobody
thought to inspect, race conditions in who gets to hold the stream. Every one
of them is a symptom of the architecture, not the idea.

## The XIAO ESP32-S3 detour — and why it finally broke

Before landing on the Grove Vision AI V2, I spent a real stretch trying to
make an on-camera-board approach work using a XIAO ESP32-S3 running a small
YOLO model directly on the camera module itself. It taught me more about
power design than about computer vision.

- **Repeated flashing eventually killed the board.** Iterating on the model
  and firmware meant reflashing the S3 constantly. After enough cycles, the
  board became unreliable and eventually stopped working altogether — a
  physical casualty of the iteration loop, not a one-off fluke.
- **Brownouts were the real recurring enemy.** Running a small YOLO model
  directly on the camera-equipped S3 was a heavy ask for that chip, and the
  combined load of inference, WiFi, and peripheral drive pushed the system
  into repeated brownout resets. To spread that load, I moved to a
  two-ESP32 structure — splitting camera/inference duties from control
  duties — which helped, but didn't eliminate the problem.
- **The power path looked fine on paper and still wasn't.** The system ran
  off a 3S 18650 pack through a 5V buck converter, driving a small power
  relay and small servos. Reasonable-looking power budget on paper, but the
  transient current spikes from WiFi association and inference bursts were
  enough to brown out the system regardless.
- **Staged boot-up as a mitigation.** I sequenced power-up — bringing
  subsystems online in stages rather than all at once — specifically to
  reduce brownout risk at the moment of highest transient load. It reduced
  the failure rate but never eliminated it.
- **WiFi reliability was a persistent source of pain**, echoing the same
  fragile-wireless-link problem from the camera board work — which is
  ultimately what pushed the decision to move to a streamed approach
  instead of on-device inference, so the reliability of the model output
  wouldn't be tangled up with the reliability of the radio link and the
  compute budget on the same chip.
- **One diagnostic trick that earned its keep:** pushing WiFi signal
  strength and an image snapshot to a Telegram channel on each cycle. Being
  able to glance at a phone and see both "how strong is the link right now"
  and "what does the camera actually see" side by side made a huge
  difference in separating radio problems from vision problems in the
  field, rather than guessing.
- **Motion sensors never worked out.** I tried several off-the-shelf
  PIR/motion sensors as a cheaper trigger path, but most were too unreliable
  or too short-lived to depend on — part of why this leans so heavily on the
  camera/vision path instead of a simple motion trigger.

Eventually the repeated flashing damage to the S3 forced the decision anyway:
rather than replace it with another S3, I upgraded to the Grove Vision AI V2
to experiment properly. Off the shelf, cat detection worked immediately with
Seeed's own tooling — a strong early signal that offloading inference to
dedicated NPU hardware, rather than fighting a general-purpose WiFi MCU to do
vision on top of everything else, was the right direction. That experiment
lives in [`vision-ai-v2/`](vision-ai-v2/).

## Why the pivot to Arduino UNO Q isn't cosmetic

This is the part that matters for this entry: SentinelNet's history is
basically a two-year-early case study in exactly the problem UNO Q's
dual-brain design is built to solve.

The V2 split — a camera board and a control board talking over WiFi/UART —
is precisely the kind of inter-board link that caused the antenna fault, the
stream-starvation bug, and two days of misdiagnosis. It's also the same
class of problem behind the ESP32-S3 brownouts: two (or more)
independently-powered radios and compute loads fighting over a shared,
fragile power and comms budget. On UNO Q, camera capture and detection live
on the Linux side; positioning and pump control live on the STM32 side —
same logical split, but connected by Arduino's Bridge RPC over an internal
link instead of a physical WiFi hop or a UART bridge that can fray, drop, or
brown out.

The V3 detour — routing detection through a dedicated AI vision module over
serial instead of a flaky WiFi stream — was the right idea, just built on
the wrong host. UNO Q's Linux side runs that inference natively, on-board,
with no serial bridge to a third module required at all.

The camera-reset defensive code (frame draining, forced re-init) and the
watchdog logic in this repo aren't wasted work — they're exactly the kind of
hard-won reliability lessons that carry straight over to the new build.

## Current state and what's left

SentinelNet is being rebuilt on the Arduino UNO Q: camera and
species-classification inference — via the Grove Vision AI V2's onboard NPU
— feeding into pan/tilt positioning and pump triggering owned by the STM32
real-time side, the two talking over Bridge instead of WiFi. The goal isn't
just porting old code — it's collapsing an architecture that failed at its
seams (fragile radios, shared power budgets, boards that couldn't survive
their own iteration cycle) into one that doesn't have those seams to begin
with.

## V4 — a dual-CSI shield for the UNO Q (prepared, not yet ordered)

**Attribution up front, because it matters: the PCB in
[`hardware/uno-q-mipi-shield/`](hardware/uno-q-mipi-shield/) was not
designed by me.** It's [Camemake](https://github.com/Camemake)'s open-hardware
dual MIPI-CSI shield for the Arduino UNO Q
([`Camemake-Arduino-Uno-Q-Vision-Adaptor`](https://github.com/Camemake/Camemake-Arduino-Uno-Q-Vision-Adaptor),
GPL-3.0). Full credit for the schematic and layout belongs there — see
[`hardware/uno-q-mipi-shield/ATTRIBUTION.md`](hardware/uno-q-mipi-shield/ATTRIBUTION.md)
for the details, and note that subdirectory carries Camemake's GPL-3.0
license, not this repo's MIT license.

The Grove Vision AI V2 talks to the UNO Q over a 4-pin Grove connector —
either I2C or UART depending on config, and the datasheet caps UART at
115200 baud. That's plenty for a bounding box and a class label, nowhere
near enough for a live video feed. Which means the UNO Q's actual selling
point for this project — a Linux side with 4GB of RAM and a real GPU,
sitting a few centimetres from the STM32 doing the servo/pump timing — can't
be fed anything richer than metadata and the occasional audit snapshot over
that link. Camemake's shield is the fix: it routes a camera straight into
the UNO Q's own dual MIPI CSI-2 connectors, full bandwidth, no serial bridge
in the way.

What I actually did with it was sourcing and verification work, not design
work. Camemake's original BOM had the 10kΩ and 1kΩ resistor MPNs swapped
between the enable pull-ups and the gate series resistors — caught by
cross-checking against LCSC/UNI-ROYAL part numbers. The upstream docs also
had the J3/J4 camera FPC connectors documented as bottom-contact when the
Würth datasheet confirms they're top-contact — a mistake that, uncorrected,
would have put 3.3V on the camera's ground pin. I also verified the routed
MIPI differential-pair geometry actually computes to ~100Ω on a standard
JLC 4-layer stackup rather than taking that on faith, and packaged the
whole thing for ordering through either JLCPCB or PCBWay, turnkey BOMs and
pick-and-place file included.

It hasn't been ordered yet, so this is a documented "here's the fix, here's
it fab-ready" entry, not a working board — the honest state of it as of this
write-up.

The UNO Q build isn't otherwise in this repo yet — the rest of this repo is
the ESP32-era history that the rebuild is directly informed by.

## Repo layout

```
sentinelnet/
├── v1-single-board/     V1: everything on one XIAO ESP32-S3 Sense
├── v2-split-board/      V2: camera board + control board over UART (current baseline)
├── vision-ai-v2/        V3: Grove Vision AI V2 detour, USB serial, on-device NPU
├── hardware/
│   └── uno-q-mipi-shield/  V4: dual-CSI shield for UNO Q, fab-ready, GPL-3.0 (Camemake), not yet ordered
├── yolo/                Laptop-side YOLOv8 detector used with v2 (MJPEG + UDP)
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
- Grove Vision AI V2 (v3 detour)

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
