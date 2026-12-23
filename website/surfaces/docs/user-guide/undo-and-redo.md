---
icon: ed/undo
---

# Undo and redo

The application remembers your last 20 edits. **Undo** takes back the newest one, and **Redo** brings it back. Both
buttons are at the top of the window; hover over one to read which edit it acts on. A new edit clears what could be
redone.

| | Windows and Linux | macOS |
| --- | --- | --- |
| Undo | ++ctrl+z++ | ++cmd+z++ |
| Redo | ++ctrl+shift+z++ | ++cmd+shift+z++ |

While you type in a text field, the shortcuts act on the text in that field.

## Fits

One **Undo** takes back a whole fit: the values, their uncertainties and the fit result. **Redo** brings the same result
back without fitting again. After you open a saved project, its last fit is the one step that can be undone.

In a scan, Undo and Redo act on the template, whichever dataset is shown. They never change the results of the fitted
datasets.

## What Undo cannot bring back

The application does not keep a second copy of measured data or of a scan's results. These edits remove them for good:

- loading measured data over the data of an experiment
- removing an experiment or a dataset that has measured data
- changing the measured values on the **Text** tab
- fitting a scan again over its earlier results
- **Reset fits**

The application asks before each of them, and **Cancel** changes nothing. Your earlier edits can still be undone,
except for what the removed data or results belonged to. A step that lost a part this way ends with *(partly)*, and an
earlier fit is listed as *Fitted values*: Undo restores the values from before it, but there is no fit result to show.

Loading data into an experiment that had none can be undone. Redo then reads the file again, so the file must still be
there and unchanged. If it is not, the application names the file and changes nothing.

## Undo and saving

Saving keeps your edits, so you can still undo them afterwards. The project counts as unsaved whenever it differs from
the last save, and undoing back to the saved state clears the mark. After a fit the mark stays until you save.

Closing the project clears both lists. On the command line, `python -m edi undo` takes back the
[last saved fit](../cli/reference.md#undo-the-last-saved-fit).
