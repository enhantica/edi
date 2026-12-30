---
category_glyph: "\ue20c"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57868;</span> Experiments

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Select or create an experiment

On **Experiment → Main**, expand **Experiments** and select a row. **Load experiment** reads one or more experiments from CIF or `.edi` files, each with its type, settings and any measured data. **Create experiment** opens a dialog with three sections: **Type** (sample form, beam mode, probe, scattering type), **Instrument** and **Data** (**Load data**, optional). Created without data, the experiment simulates its pattern.

An experiment is one measurement setup with one or more datasets: the banks of a time-of-flight instrument, or the files of a scan. Each row of the table shows the experiment's **Type** as labels and its datasets as **×N**. Click the **Type** cell to see or change the type in **Experiment type**; selectors the measured data fix are locked. When an experiment has several datasets, the **Datasets** group below lists them, and a second selector above the chart chooses the dataset. In the project folder an experiment is the file `experiments/<experiment>.edi`, with one `data_` block per dataset.

Use [experiment types and labels](../../user-guide/glossary.md#experiment-types-and-labels) to distinguish sample form, probe and beam mode. Choose the measurement type before importing measured data. Until data are loaded, the experiment uses a simulation range. A project can contain measured experiments and simulations; fitting uses the measured data.

<!-- gui-guide:select-or-create-an-experiment -->
<div class="gui-viewer" markdown="1">


=== ":ed-upload: Load experiment"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Import the experiment file, including measured intensities and instrument settings.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-create.webp?v=56be0053a29d" data-gui-dark="7e570e194306" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Load experiment"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Load experiment"><title>Load experiment</title><defs><clipPath id="gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-create.webp?v=56be0053a29d" data-gui-dark="7e570e194306" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load-1" data-gui-area="sidebar" data-gui-parts="[[1054.6666666666667,260,198.66666666666674,39]]" d="M1055.667 265.000 Q1055.667 261.000 1059.667 261.000 L1248.333 261.000 Q1252.333 261.000 1252.333 265.000 L1252.333 294.000 Q1252.333 298.000 1248.333 298.000 L1059.667 298.000 Q1055.667 298.000 1055.667 294.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

=== ":ed-add-an-item: Create experiment"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Add an experiment and choose its measurement type.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-create.webp?v=56be0053a29d" data-gui-dark="7e570e194306" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Create experiment"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Create experiment"><title>Create experiment</title><defs><clipPath id="gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-create.webp?v=56be0053a29d" data-gui-dark="7e570e194306" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create-1" data-gui-area="sidebar" data-gui-parts="[[842,260,198.66666666666674,39]]" d="M843.000 265.000 Q843.000 261.000 847.000 261.000 L1035.667 261.000 Q1039.667 261.000 1039.667 265.000 L1039.667 294.000 Q1039.667 298.000 1035.667 298.000 L847.000 298.000 Q843.000 298.000 843.000 294.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->

## Load a powder pattern

Create or select an experiment first. In its **Datasets** cell, open **Load ▾**, or click **×N** when it already has data, and choose where the data is: **From files on this computer…**, **From a folder on this computer…**, **From EasyDiffraction database…** or **From web address…**. The file dialog's type list holds the kinds of file edi reads:

| Type | File types |
| --- | --- |
| **Text columns** | `.xye` `.xy` `.dat` `.txt` `.csv` |
| **GSAS / GSAS-II** | `.gss` `.gsa` `.gda` `.gsas` `.fxye` |
| **Instrument raw** | `.raw` `.xra` files that hold GSAS data |
| **NeXus / HDF5** | `.nxs` `.nx5` `.h5` `.hdf5` `.hdf` |
| **Reflections** (single crystal only) | `.int` `.hkl` `.dat` `.txt` |

The dialog starts at **All supported files**; switch it to **All files** for a file with another name. What the file holds, not the type chosen, decides how it is read.

When several datasets arrive at once, **Load N datasets as** asks how the files become experiments: one experiment per file, one experiment with the files as a scan, or one experiment per file name pattern, each a scan.

Text files may contain `x y` or `x y sigma` columns separated by spaces, tabs or commas. Numbers with a decimal comma (`10,02`) are read too, with spaces, tabs or semicolons between the columns; a file whose commas could mean either is refused. [GSAS data files](../../user-guide/data-formats.md#gsas) are read too, one dataset per detector bank. NeXus and HDF5 files give their pattern with the x axis they declare, 2θ, time of flight or Q, which becomes 2θ through the file's wavelength. A file in Q or d without its own wavelength or calibration loads one pattern, with **Copy data into the project**; it cannot be linked or loaded as a series. A file's wavelength or bank calibration presets the experiment's values. A time-of-flight file of several banks loads as one experiment per bank. A file whose signal has two dimensions is a series, one pattern per row: the app asks whether to load all its patterns for a sequential fit or the first pattern only. All patterns turn the project's only experiment into a scan; choose **Sequential** in Analysis to fit every row. In the web app the browser's file chooser reads a chosen file whole, up to 50 MB; load a larger NeXus file there with **From EasyDiffraction database…** or **From web address…**, or open a project that holds it.

| Measurement | x axis |
| --- | --- |
| Constant wavelength | 2θ in degrees |
| Time of flight | Time in microseconds |

Once the file is read, one popup asks only what the file cannot say and offers the automatic starting steps. A
constant-wavelength experiment that still has the starting wavelength is asked for it (for X-ray data, the tube's
lines: the wavelength, and optionally the second line and its intensity ratio), and a time-of-flight experiment for its
d-to-TOF conversion (DIFC, with the offset and DIFA beside it); an experiment that already has the value is not asked. Three check boxes follow,
each checked: **Automatic excluded regions** replaces the experiment's excluded regions with those found in the data, the
low-angle direct-beam region of a constant-wavelength powder pattern (a note under the box says what it found; edit
the intervals afterwards in [Excluded regions](excluded-regions.md)), **Automatic background** sets the background to automatic estimation and
estimates it from the data outside the excluded regions, and **Automatic scale** brings the calculated pattern to the
data's level. A checked step computes its result for the new data in place of what the experiment had for earlier data;
unchecking it keeps the existing values. For a time-of-flight pattern, **Automatic excluded regions** uses the
noisy ends of the pattern instead. When nothing is found, the checked step leaves the experiment with no excluded regions. The **Estimate** button in
Excluded regions, by contrast, adds what it finds and keeps the regions already there. For one measured-data file the popup ends with **Copy data into the project**
(not for a load that gives several bank experiments, or for all patterns of a NeXus series, where the question before it has this box).
Untick it to link instead of copying the data: data from the collection or a web address is saved as its address and
checksum and downloaded again when needed, and in the desktop app a file from your computer is saved as its location
and read from there when the project opens. In the web app keep the box ticked for a file from your computer, which
the page holds only while it is open. See the documentation's guide *Copy or link online data*. **OK** loads the data and applies the checked steps as one
step. Where the experiment had no data, **Undo** restores it as it was; **Cancel** loads nothing. The popup can be skipped for loads that
ask no value with **Preferences → Projects → Loading measured data: Apply the defaults**.

Check the import message for skipped or adjusted rows and for what the automatic steps did. After loading, the measured
points define the range and the experiment type is fixed. Instrument, profile, background and exclusions are retained
unless a checked step replaced them. To replace the data of an experiment that has one dataset and is not a scan, click **×1** in its **Datasets** cell and choose from **Replace measured data**.
Replaced data cannot be brought back with **Undo**, so the application [asks first](../../user-guide/undo-and-redo.md#what-undo-cannot-bring-back).

<!-- gui-guide:load-a-powder-pattern -->
<div class="gui-viewer" markdown="1">


=== "Experiments"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select the measurement to inspect.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-data.webp?v=56be0053a29d" data-gui-dark="7e570e194306" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Experiments"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Experiments"><title>Experiments</title><defs><clipPath id="gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-data.webp?v=56be0053a29d" data-gui-dark="7e570e194306" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list-1" data-gui-area="sidebar" data-gui-parts="[[842,168,624,78]]" d="M843.000 173.000 Q843.000 169.000 847.000 169.000 L1461.000 169.000 Q1465.000 169.000 1465.000 173.000 L1465.000 241.000 Q1465.000 245.000 1461.000 245.000 L847.000 245.000 Q843.000 245.000 843.000 241.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

=== "Datasets"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Open the menu that replaces the measured data or adds more.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-data.webp?v=56be0053a29d" data-gui-dark="7e570e194306" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Datasets"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Datasets"><title>experiments.datasets.0</title><defs><clipPath id="gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-datasets-0"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-data.webp?v=56be0053a29d" data-gui-dark="7e570e194306" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-datasets-0)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-datasets-0-1" data-gui-area="sidebar" data-gui-parts="[[1156.3333333333335,207,69.33333333333326,39]]" d="M1157.333 212.000 Q1157.333 208.000 1161.333 208.000 L1220.667 208.000 Q1224.667 208.000 1224.667 212.000 L1224.667 241.000 Q1224.667 245.000 1220.667 245.000 L1161.333 245.000 Q1157.333 245.000 1157.333 241.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->
