"""Approved file-family display names and suffixes, including existing reader aliases."""

POWDER = [
    ('text', 'Text columns', '.xye .xy .dat .txt .csv'),
    ('gsas', 'GSAS', '.gss .gsa .gda .gsas .fxye'),
    ('raw', 'Instrument raw', '.raw .xra'),
    ('nexus', 'NeXus / HDF5', '.nxs .nx5 .h5 .hdf5 .hdf'),
]
REFLECTIONS = [('reflections', 'Reflections', '.int .hkl .dat .txt')]
INSTRUMENT = [
    ('fullprof-irf', 'FullProf', '.irf'),
    ('gsas-ii-instprm', 'GSAS-II', '.instprm'),
    ('gsas-prm', 'GSAS', '.prm .iparm'),
    ('maud', 'MAUD', '.par .mdb'),
    ('cif', 'CIF', '.cif'),
]
