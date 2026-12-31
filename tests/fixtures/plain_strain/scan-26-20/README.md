# A scan started in EasyDiffraction 26.20

These two CSV files were written by the released EasyDiffraction 26.20 Python
package on Linux with one thread. The source project and its scan declaration
come from `scan_in_old_units` in `tests/test_plain_units.py`, using the LaMnO₃
3T2 example. The capture added `00-negative.xye` on the same angular grid, with
intensity −1 and standard uncertainty 1 at each point. Only that file and
`01.xye` were present when `Project.load(place).analysis.fit(verbosity='full')`
ran. The old program skipped the all-negative file and fitted `01.xye`. The test adds
`02.xye` and `03.xye` when it continues the scan across a Save.
