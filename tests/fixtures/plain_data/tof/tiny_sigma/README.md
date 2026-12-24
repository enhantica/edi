Constructed by hand for the plain-data contract.

Input rows, including rejected rows, are in `pattern.xye`. `expected.json` lists
the exact retained triples and counts. Positive square intensities 4, 9 and 16
give sigma 2, 3 and 4 when omitted, and intensity 0.25 gives 0.5. Supplied
sigma remains as written: 0.00001 is above a millionth of its intensity, 4.
Zero and negative intensities are omitted for Bragg. Duplicate x retains the
first input row, before sorting. Reordered counts the retained rows whose
position changes after duplicate removal. CWL x is degrees; TOF x is 200 times
the CWL fixture x, in microseconds. No product reader generated these values.
