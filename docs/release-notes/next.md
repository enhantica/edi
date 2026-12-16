## 🔄 Changed

- The web app downloads faster: its files are built for size. `web` <!-- interfaces: web -->

## 🐞 Fixed

- On Windows, the structure view draws bonds, axes and other cylinders again. `desktop` <!-- interfaces: desktop -->
- After a fit, a cell length the file writes in full is shown rounded by its uncertainty, like every other parameter. `desktop` `web` <!-- interfaces: desktop,web -->
- A field shows one help pop-up at a time. `desktop` `web` <!-- interfaces: desktop,web -->
- Saving a project keeps a linked web series linked instead of copying it. `desktop` `web` <!-- interfaces: desktop,web -->
- A web address whose file is missing gives a clear message. `desktop` `web` <!-- interfaces: desktop,web -->
- A closed magnetic search no longer blocks the next one. `desktop` `web` <!-- interfaces: desktop,web -->
- The load window refuses a DIFC of zero or less, as loading does. `desktop` `web` <!-- interfaces: desktop,web -->
- Closing a project while its scan view is shown no longer reports an error. `desktop` `web` <!-- interfaces: desktop,web -->
- The evolution chart's filter says All experiments when there are no banks. `desktop` `web` <!-- interfaces: desktop,web -->
- Stop keeps its small icon beside Auto fit. `desktop` `web` <!-- interfaces: desktop,web -->
- GSAS instrument files with non-English characters load on Windows. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Lesson 5.6 draws its measured versus calculated chart with EasyDiffraction's own view, so it needs no extra package. `py` <!-- interfaces: python -->
