# Attribution

**This PCB was not designed by this repo's author.** The board itself —
schematic, layout, and Gerbers — is [**Camemake**](https://github.com/Camemake)'s
open-hardware **CM_Arduino_UNO_V0 dual MIPI-CSI shield**
(`Camemake-Arduino-Uno-Q-Vision-Adaptor`, rev A, 2025-10-10), released under
**GPL-3.0**: https://github.com/Camemake/Camemake-Arduino-Uno-Q-Vision-Adaptor

**License note:** the rest of this repository is MIT-licensed (see the root
[`LICENSE`](../../LICENSE)). This subdirectory is the exception — it's a
derivative of Camemake's GPL-3.0 design and is distributed here under
**GPL-3.0**, not MIT. Anything you build from these files inherits that.

## What's Camemake's

- The dual MIPI CSI-2 shield schematic and PCB layout
- The Gerbers in `CM_UNO_Q_MIPI_SHIELD_gerbers.zip` (cleaned filenames only —
  copper, mask, silk, and drill content is unmodified from the original)
- The core BOM (part selection, connector choice, level-translation design)

## What was added on top, in this package

Sourcing a board from someone else's Gerbers isn't a rubber stamp — getting
it fab- and assembly-ready meant catching a few things the upstream docs got
wrong:

- **A swapped resistor pairing in the upstream BOM.** The 10 kΩ and 1 kΩ
  MPNs were assigned to the wrong positions (enable pull-ups vs. gate series
  resistors). Verified against LCSC/UNI-ROYAL part numbers and corrected in
  `BOM_JLCPCB.csv` / `BOM_PCBWay.csv`.
- **An FPC connector orientation error.** Upstream documentation called the
  J3/J4 camera connectors bottom-contact; they're actually **top-contact**
  (Würth 68712214022, verified against the Würth datasheet family table).
  Getting this wrong would put 3.3V on the camera's GND pin.
- **Verified, not assumed, the CSI differential-pair impedance.** The routed
  0.20 mm/0.15 mm trace geometry was checked against JLC's standard 4-layer
  stackup and computes to ~100Ω — confirmed rather than left as an open
  question for the fab to guess at.
- **Packaged for both JLCPCB and PCBWay ordering**, with turnkey-format BOMs,
  a pick-and-place file, and a full ordering/bring-up guide
  (`ORDER_INSTRUCTIONS.md`) — including known gotchas like the inverted
  camera-enable polarity and which Raspberry Pi camera sensor the UNO Q's
  current driver stack actually supports.

## Status

Prepared for fab, **not yet ordered**. This is the "ready to build" state,
not "built and tested."
