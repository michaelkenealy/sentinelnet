# CM_UNO_Q_MIPI_SHIELD — Fab & Assembly Ordering Guide (JLCPCB / PCBWay)

Board: Camemake CM_Arduino_UNO_V0 dual MIPI-CSI shield for Arduino UNO Q (GPL-3.0, rev A, 2025-10-10)
Size: 68.5 × 53.3 mm, 4-layer, 1.22 mm thick, ENIG, blue mask / white silk (per Camemake PCB spec)

## Files in this package

| File | Purpose |
|---|---|
| `CM_UNO_Q_MIPI_SHIELD_gerbers.zip` | Upload this to the fab. Cleaned filenames (original Camemake Gerbers, unmodified content). Includes GTL/G1/G2/GBL copper, masks, silks, GM14 outline (duplicated as GKO), plated drill file. |
| `BOM_JLCPCB.csv` | JLC-format BOM. LCSC part numbers filled where they exist; connectors flagged `GLOBAL-SOURCE`. |
| `BOM_PCBWay.csv` | Turnkey-format BOM (Manufacturer / MPN / Qty / substitute policy) for PCBWay or any generic assembler. |
| `CPL_JLCPCB.csv` | Pick-and-place centroid file, used by both JLC and PCBWay (test points removed). Origin/rotations come from Altium — expect to nudge rotations in the fab's placement preview, especially U1/U2, Q1/Q2 and the FPC connectors. |

## JLCPCB — PCB fab settings

1. jlcpcb.com → Order Now → upload `CM_UNO_Q_MIPI_SHIELD_gerbers.zip`.
2. Settings:
   - Layers: **4** (auto-detected). Dimensions should read ~68.5 × 53.3 mm — if not, the outline layer wasn't picked up; manually assign GM14/GKO as board outline.
   - Qty: 5 (minimum).
   - Thickness: **1.2 mm** (spec says 1.22 ±10%, JLC's 1.2 mm option is in-spec).
   - Impedance control: **Yes → stackup JLC04121H-7628** (the 1.2 mm 4-layer controlled stackup). Note in the remarks field: *"MIPI CSI-2 100 ohm differential pairs on outer layers, 0.20 mm trace / 0.15 mm gap, please advise if this deviates significantly from 100 ohm on this stackup."* The Camemake spec doc left its impedance table blank, but the routed geometry has since been measured from the gerbers (0.20/0.15 mm on L1 and L4) and computes to ~100 Ω differential on the JLC04121H-7628 outer prepreg — the stackup choice and the routing are consistent.
   - Surface finish: **ENIG** (required — spec calls it, and the 0.5 mm FPC + 1.27 mm connector pads want flat pads).
   - Via covering: **Epoxy filled & capped** if budget allows (spec requires plugged vias under mask); "tented" is the cheap fallback and fine for a prototype.
   - Min via in the design is 0.25 mm drill — allowed on JLC 4-layer, no special action needed.
   - Solder mask: blue, silkscreen white (cosmetic; any color works electrically).
3. Expected fab cost: roughly US$30–60 for 5 boards depending on impedance/via options.

## JLCPCB — Assembly (PCBA)

1. Enable "PCB Assembly", Top side. **Note: J5/J6 are on the BOTTOM side** — JLC now supports 2-sided assembly on 4-layer boards, so select double-sided assembly, or leave J5/J6 off and hand-solder them (they're only needed if you want to stack another carrier on top of the UNO Q's pins from below — see architecture note in the review).
2. Upload `BOM_JLCPCB.csv` and `CPL_JLCPCB.csv`.
3. Parts matching:
   - C/R/Q/U parts: LCSC numbers provided (C15525, C1525, C22366684, C25744, C11702, C337496) — all basic/extended parts, should match automatically.
   - **J1/J2 (Samtec FTSH-130-01-L-DV-TR)**, **J5/J6 (Samtec FLE-130-01-G-DV)**, **J3/J4 (Würth 68712214022)**: not in LCSC's normal catalog. Use JLC's **Global Sourcing Parts** service (request the exact MPNs — they buy from Digi-Key/Mouser and add them to your order; adds ~1–2 weeks and real Samtec pricing, ~US$10–15 per board in connectors alone), **or** deselect them from assembly and hand-solder. The 1.27 mm Samtec headers are very hand-solderable; the 0.5 mm FPC connectors are drag-solderable with flux and a fine tip, which you've done before.
   - Substitution warning for J3/J4: the Würth 68712214022 is a **TOP-contact** WR-FPC (0.5 mm, 22-pos, ZIF horizontal flip actuator) — confirmed against the Würth datasheet family table. The contact orientation is part of the design's pinout correctness: a bottom-contact substitute mirrors all 22 conductors and will put 3.3 V on the camera's GND pin. If you substitute from LCSC's generic FPC range to save the Samtec/Würth sourcing step, match ALL of: 0.5 mm pitch, 22 pos, **top contact**, ZIF horizontal flip actuator, SMT, and identical pad layout to the Würth 68712214022 drawing. When in doubt, buy the exact Würth part.
4. Placement preview: verify U1/U2 pin-1 orientation against the 3D renders in the repo (`3D images/`) before confirming. Altium→JLC rotation offsets are the #1 cause of dead boards.

## PCBWay alternative (recommended if you want full turnkey)

PCBWay's advantage here: their turnkey assembly quotes Samtec/Würth parts routinely without a separate "global sourcing" flow, and their engineers do a manual DFM/BOM review before production.

1. **PCB quote** — pcbway.com → PCB Instant Quote → Quick-order PCB → upload `CM_UNO_Q_MIPI_SHIELD_gerbers.zip`. Their parser should auto-detect 4 layers and ~68.58 × 53.34 mm; if the size reads wrong, the outline layer (GKO/GM14) wasn't picked up — flag it in the order notes.
2. **PCB settings**: qty 5 (minimum; you will only assemble some of these — see step 4), thickness 1.2 mm, surface finish ENIG, solder mask blue, silkscreen white, min drill in design is 0.25 mm (standard), via process: **"Plugged vias with resin"** to match the Camemake spec, or plain tenting as the cheap prototype fallback.
3. **Impedance control: yes.** Give them this exact spec in the remarks so their proposed stackup can be checked against something concrete: *"MIPI CSI-2 100 Ω ±10% differential pairs on outer layers (L1 and L4), routed 0.20 mm trace / 0.15 mm gap, referenced to the adjacent inner plane. Please propose a 1.2 mm 4-layer stackup (7628-class outer prepreg, ~0.21 mm) that meets 100 Ω at this geometry, or advise the deviation."* This geometry has been verified from the gerbers and computes to ~100 Ω on a standard 7628 outer prepreg, so their answer should come back close — treat a large proposed geometry change as a red flag worth discussing rather than accepting.
4. **Assembly** — add Assembly Service → turnkey. Set assembly quantity separately from PCB quantity (assembling 2 of the 5 boards is the sensible prototype split; the remaining 3 stay bare as spares). **Select assembly side: BOTH sides** — J5/J6 (the sockets that mate to the UNO Q) are on the bottom. Alternative: choose top-side-only assembly, mark J5/J6 as DNP, and hand-solder them (1.27 mm pitch, easy).
5. **Files for assembly**: upload `BOM_PCBWay.csv` (turnkey-format BOM with Manufacturer/MPN/Qty columns — use this, not the JLC BOM, whose part-number column contains placeholder strings that will confuse their form) and `CPL_JLCPCB.csv` (PCBWay accepts this centroid format: Designator / Mid X / Mid Y / Layer / Rotation). Passives are marked substitute-OK in the BOM so they can use local stock; connectors, MOSFETs, and the TCA9406 are exact-MPN.
6. In the placement/DFM review they send back, verify U1/U2 pin-1, Q1/Q2, and the FPC connector orientations against the 3D renders in the repo (`3D images/`) before approving — centroid rotation offsets are the #1 cause of dead boards.
7. Expect roughly US$150–250 all-in for 5 fab + 2 assembled + freight to Auckland, ~2.5–4 weeks door to door. The Samtec/Würth connectors dominate the parts cost (~US$10–15 per assembled board).

## BOM audit notes (verified against parts catalogs — read before sourcing)

- **Do not source resistors from the upstream Camemake `BOM.xlsx` MPN column — it has the 10k and 1k MPNs swapped.** Verified against LCSC/UNI-ROYAL: 0402WGF**1002**TCE = 10 kΩ = C25744 (belongs on R1/R2, the enable pull-ups) and 0402WGF**1001**TCE = 1 kΩ = C11702 (belongs on R3/R4, the gate series resistors). The upstream file pairs them the wrong way round; its LCSC column is correct. `BOM_JLCPCB.csv` and `BOM_PCBWay.csv` in this package carry the corrected pairing.
- **J3/J4 are TOP-contact FPC connectors** (Würth 68712214022, WR-FPC 0.5 mm ZIF horizontal top contact per the Würth datasheet). The upstream docs don't state orientation; earlier drafts of this file said bottom contact — that was wrong. Camera FFCs insert with the exposed contacts facing **up, away from the PCB** (toward the flip actuator). Check against the repo 3D renders on first use.
- Q1/Q2: LCSC C22366684 is the HXY-branded BSS816NW equivalent (as in the upstream BOM); genuine Infineon BSS816NWH6327XTSA1 from Digi-Key/Mouser is interchangeable. Either is fine — the requirement that matters is the ultra-logic-level gate (Vth 0.3–0.75 V) for 1.8 V drive.
- All 22 CPL placements are covered by both BOM files (verified designator-by-designator); TP1–TP4 test points are bare pads with no part, intentionally absent.
- Every part number above has been verified against live catalog listings (LCSC/JLCPCB for C15525, C1525, C25744, C11702, C337496, C22366684; TI for TCA9406DCTR; Würth/RS/Farnell for 68712214022; Samtec FTSH/FLE series are standard catalog items).

## After boards arrive — bring-up checklist

1. Visual: check FPC connector pins for bridges (0.5 mm pitch), check J5/J6 female sockets seat fully onto the UNO Q's JMEDIA/JMISC male headers **with the board powered off**.
2. Before first mate: continuity-check 3V3→GND for shorts; verify no continuity between adjacent CSI diff pair pins on J3/J4.
3. Mate to UNO Q (powered off), power via USB-C, then `v4l2-ctl --list-devices` on the Linux side. Official software support currently targets IMX219 (Raspberry Pi Camera Module 2) — start with that sensor, not the Camera Module 3 (IMX708), which may lack driver support on the UNO Q image.
4. I2C camera detect on the CCI bus (1.8 V domain, translated to 3.3 V by the onboard TCA9406s) confirms the level-translation path before you chase MIPI lane issues.
5. Camera enable polarity is **inverted** through the on-board N-FET: the camera's power-enable pin idles HIGH (enabled) via the 10 k pull-up to 3.3 V; driving the associated SOC GPIO high pulls it LOW and *disables* the camera. If a camera enumerates and then vanishes, check whether software is toggling that GPIO before suspecting hardware.
6. FYI, verified from the gerbers: J3 = CAM0 (CSI0), J4 = CAM1 (CSI1), and both connectors implement the Raspberry Pi 22-pin camera pinout exactly at the copper level (lanes, polarity, I2C adjacency, and power positions) — stock RPi 22-pin camera cables are the correct cable type.
