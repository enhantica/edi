# Laboratory and ILL measured-data fixtures

Every file here is made up. `files.py` writes PANalytical XRDML, Rigaku RAS and RASX, STOE RAW and
ILL (FullProf Ins=3, 5 and 6) files from numbers typed into the tests, laid out as these sources
describe the formats:

- XRDML: Malvern Panalytical's XRDMeasurement schemas 1.0 to 1.7 and 2.0 to 2.3, published at
  `http://www.xrdml.com/XRDMeasurement/<version>/XRDMeasurement.xsd`.
- RAS and RASX: the readers in GSAS-II (`G2pwd_rigaku.py`), Profex and openreadout.
- STOE RAW: the readers in Profex and xrdpattern.
- ILL: WinPLOTR's user guide, "The data files format".

No real measurement is stored here, so the files carry no licence of their own and no instrument
serial or user name. `generate.py` rewrites `folder/`, which the native folder-rule gate reads.
