# C2-CH592 Hardware Recovery Report

- **Original Gerber Tool**: KiCad Pcbnew 10.0.8 (`2026-12-14T21:10:09+08:00`)
- **Board Size**: 110.1 × 64.3 mm, 2 layers, 1.2 mm FR4
- **Recovered Nets**: 131
- **Recovered Electrical Footprints**: 130 (627 pads)
- **Recovered NPTH Footprints**: 17 (54 holes)
- **Recovered Vias**: 1239
- **Recovered Copper Tracks / Arcs**: 1359 tracks, 620 arcs
- **Recovered Copper Zones / RF Keepouts**: 14 copper zones, 3 antenna keepout areas
- **Recovered Edge.Cuts / Silkscreen**: 56 outline primitives, 3479 silkscreen primitives

## Notes on Reconstructed Files
1. **PCB (`.kicad_pcb`)**: Reconstructed directly from KiCad 10.0.8 Gerber X2 attributes (`%TO.N`, `%TO.P`, `%TA.AperFunction`), Excellon drills, BOM, and CPL. All footprints, pads, drills, tracks, arcs, vias, nets, zones, RF antenna keepouts, board outlines, and silkscreens are native editable KiCad 10 objects.
2. **Schematic (`.kicad_sch`)**: Reconstructed from the exact Gerber X2 pin-to-net table + BOM, grouped by sub-board with global net labels so every electrical connection is preserved and editable.
3. **Recommended Verification Before Next Fab**: Open the `.kicad_pcb` in KiCad 10, compare with the original Gerber in `02_Hardware/02_Fab_BOM/` using GerbView, and run DRC before making edits or ordering.
