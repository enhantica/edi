"""Approved file-family display names and suffixes, including existing reader aliases."""

POWDER = [
    ('text', 'Text columns', '.xye .xy .dat .txt .csv'),
    ('gsas', 'GSAS / GSAS-II', '.gss .gsa .gda .gsas .fxye'),
    ('raw', 'Instrument raw', '.raw .xra'),
    ('bruker', 'Bruker', '.brml'),
    ('panalytical', 'PANalytical', '.xrdml'),
    ('rigaku', 'Rigaku', '.ras .rasx'),
    ('nexus', 'NeXus / HDF5', '.nxs .nx5 .h5 .hdf5 .hdf'),
]
REFLECTIONS = [('reflections', 'Reflections', '.int .hkl .dat .txt')]
INSTRUMENT = [
    ('fullprof-irf', 'FullProf', '.irf'),
    ('gsas', 'GSAS / GSAS-II', '.instprm .prm .iparm'),
    ('maud', 'MAUD', '.par .mdb'),
    ('edi', 'Edi', '.edi'),
    ('cif', 'CIF', '.cif'),
]
