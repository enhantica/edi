# A project from scratch in the app

You can build a project in the app without preparing any file first: create a structure, create an
experiment, load its measured pattern from a plain text file, and fit.

## A structure

On the Structure page, **Create structure** adds a structure named `structure1` (then `structure2`,
and so on) with one oxygen atom at the origin in space group P b n m, a = 10, b = 6 and c = 5 Å. Edit
its space group, cell and atom sites into the structure you need. It is linked to no experiment yet.

Removing a structure also removes every experiment's link to it, in one step that **Undo** puts back,
and the status bar's Messages names the experiments that lost the link.

## An experiment

On the Experiment page, **Create experiment** adds an experiment named `experiment1` (then
`experiment2`, and so on), linked to every structure of the project. Until it has data it is a
simulation: choose its type, and the start, end and step of the range its pattern is calculated over.

## Its data

**Load data…** in the experiment's File cell reads a plain text file with two or three columns,
`x y` or `x y σ`, separated by spaces, tabs or commas. x is 2θ in degrees for a constant-wavelength
experiment and time of flight in µs for a time-of-flight one. The file dialog shows `.xye`, `.xy`,
`.dat`, `.txt` and `.csv` files, or all files; in the web app the browser's file chooser opens.

The reader:

- skips every line that is not two or three numbers, such as headers and comments;
- takes σ = √max(y, 1) when the file has no σ column, and replaces a σ below 0.0001 with 1;
- skips rows with an intensity of zero or less;
- sorts the rows by x and keeps the first of two rows with the same x.

In **Load measured data**, fill in any missing calibration. For a constant-wavelength pattern, enter
the wavelength and, for an X-ray doublet, the second wavelength and its relative intensity. For a
time-of-flight powder pattern, enter the bank's offset, DIFC and DIFA.

The app offers to find excluded regions, estimate the background and set the scale from the new data.
Untick any option whose values you want to keep. **OK** applies the load and the selected options in
one step. To apply the defaults whenever the calibration is already known, choose **Preferences →
Projects → Loading measured data → Apply the defaults**.

Open **Messages** in the status bar to see what the load changed. The measured data set the range and
fix the experiment type. The file names an experiment that still has its original generated name.

The File cell then shows the file's name; clicking it loads another file in place of the data.
**Undo** takes a load back, to the simulation or to the data before. Saving stores the data in the
experiment's `.edi` file, so the project no longer needs the file you loaded; the File column still
shows that file's name.

## Experiments with and without data

A project can hold experiments with data and experiments without. A calculation covers all of them;
a fit uses only the experiments with data.
