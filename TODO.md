# To do

Items the user has asked to keep for later. Do not start one until the user asks.

## Deye

- [ ] **Grid status register.** Research the on-grid / off-grid (and other status) register for Deye,
  single-phase and three-phase, with its source. Until then the Grid tile shows no status for Deye.
- [ ] **All Australian Deye models, 5 kW to 30 kW, single-phase and three-phase.** Check whether the
  registers for all of them fit in flash, or whether a separate Deye-only firmware is needed.
  - List the Australian models and find which register map each uses, with sources.
  - Estimate the added size. For reference, on 2026-11-30 the app was about 1.43 MB in a 4 MB update
    slot. Size has **not** been estimated for these models yet.
  - Work out how the right map would be chosen (settings, or read from the inverter).
  - Known gaps today: large single-phase models that scale the grid readings by 10, and solar inputs
    3 and 4, are not supported.
