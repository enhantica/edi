# Legacy editor regression pins

These are regression pins, not scientific references. `generate_inputs.py` writes
invented non-table type I and III structures. Compile `generate.cpp` with the
immutable edi `499909374` and crysta `8453a08e9` SDK headers and libraries, then run
it with this fixture directory and a new scratch output directory. The observations
cover native load and save, deterministic new-atom defaults, FullProf export, and
reimport of the exported PCR. A baseline refusal is recorded explicitly.

PCR comments and the temporary export-directory prefix are excluded from the
regression observation. Every exported data row remains byte compared.

The FullProf export background-origin field was re-recorded using the
same visible generator when the writer began choosing a finite origin
for a constant background. For both legacy inputs the measured interval
is 20–110 degrees, so the midpoint gives Bkpos 65 where the baseline
wrote 0. For a constant polynomial, the zeroth-order coefficient sets
every background value independently of the finite origin. The
generator yielded exactly this one exported field change in each pin.
The rest of the observations, including the reimport outcome, are
checked byte for byte.

The parentless inputs now preserve that absence through FullProf export and
reimport. The comparison removes the synthesized P1 declaration and identity
mapping from the frozen expectations. The observed editor output and every
other byte of the original pins are compared directly.
