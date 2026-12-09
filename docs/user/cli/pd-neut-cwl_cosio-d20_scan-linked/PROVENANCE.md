# pd-neut-cwl_cosio-d20_scan-linked: provenance

## Sources

- **Data:** the 213 D20 (ILL) patterns of [`pd-neut-cwl_cosio-d20_scan-213f`](../pd-neut-cwl_cosio-d20_scan-213f/PROVENANCE.md),
  not held in the project. The experiment links the data collection entry `pd-neut-cwl_cosio-d20_scan-213f-scan-files`,
  which publishes the same 213 files one by one in name order, each byte-identical to the member of the same name in
  `pd-neut-cwl_cosio-d20_scan-213f-scan.zip`. The link records the entry, the number of files (213), their total size
  (12 926 118 bytes) and the digest of their file list,
  `84254be2c56d9f72b03ae9c531f9939616d963577cb2a2724a6d1a6c0b520b06`: the SHA-256 of one `<name>\t<sha256>\n` line per
  file, names in bytewise order ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)).
- **Model:** the 213f project's structure, experiment and analysis unchanged, except that the experiment holds no
  measured data (the template's data come from its file in the scan) and the analysis names the template file,
  `01_213_002p3440.dat`, the 2.3 K pattern whose data the 213f experiment holds.

## Expected values

`n_free` is the 213f case's 44. The reduced χ² and the iteration count of the last file are regression pins from the
first fit of this case: the edi command line at the commit `expected.json` names, built against crysta 30be5d973. The
same build fitted the 213f project, which holds the files in its folder, and gave a machine record identical in every
field but the elapsed time (reduced χ² 4.350599817, Rwp 0.04386584942). That equality is the check that a linked scan
fits exactly as a copied one.
