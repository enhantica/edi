# Online link fixtures

`collection.json` records the two requested entries from the
[edi-data index at 6a93c46](https://github.com/enhantica/edi-data/blob/6a93c460e8164a82c6ef02e92f025d9edb68fa1f/index.json).
The D20 entry then named a ZIP. The served test scan uses three distinct points
already retained in `tests/fixtures/scan_template/project`, with SHA-256 digests
computed from the served bytes by Python's `hashlib`.

`public_nexus.json` records the axes and counts of the
[NeXus manual example at eae5168](https://github.com/nexusformat/exampledata/blob/eae516807ef7e27d1c45aab3af3a64a679154677/hdf5/writer_1_3__niac2014.h5).
The SHA-256 comes from `sha256sum`. The exact arrays come from reading
`/Scan/data/two_theta` and `/Scan/data/counts` with h5py. The `public_replay.h5`
fixture recreates those arrays and their NXentry/NXdata attributes.

Run `python tests/fixtures/online_links/build_nexus.py` with h5py and NumPy to
regenerate the small HDF5 fixtures. The reduced series has the MAX IV signal
path, shape and one-pattern-per-chunk layout from the task plan. Only the
first, eighth and final rows are allocated. They interpolate the three retained
D20 patterns onto a common 2,000-point axis using NumPy. Their source bytes
match the same three files in the SDK's `cosio-d20-scan-3f` corpus case.

The ranged test pads the compact HDF5 fixture to the plan's 10,485,765-byte
example at runtime. It computes the block-table header and hash lines from the
transferred bytes using the header documented in edi/online_link.hpp.
