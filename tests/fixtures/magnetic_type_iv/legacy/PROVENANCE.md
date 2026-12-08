# Legacy editor regression pins

These are regression pins, not scientific references. `generate_inputs.py` writes
invented non-table type I and III structures. The original observations were captured using `generate.cpp` with edi `499909374` and crysta `8453a08e9` SDK headers and libraries. Pass this fixture directory and a new scratch
output directory to the generator. The observations
cover native load and save, deterministic new-atom defaults, FullProf export, and
reimport of the exported PCR. A baseline refusal is recorded explicitly.

PCR comments and the temporary export-directory prefix are excluded from the
regression observation. Every exported data row remains byte compared.

The 2026-12-08 refresh preserves the parentless inputs through FullProf export
and reimport. The PCR omits a parent declaration and mapping, and the reimported
structure has no parent record. All other bytes match the original observations.
