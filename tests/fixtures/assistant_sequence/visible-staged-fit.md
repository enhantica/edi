# Observing a visible staged fit

Open the project in the desktop app and turn on **Show actions** before sending `run_fit_sequence`. The chat switch is `assistant.showActions`, bound to `Session.assistant.showActions`. The status-bar switch controls the same preference. Development probes must use the app executable built from the source they are checking.

| Observable | Existing desktop surface |
| --- | --- |
| Free directions and stage page | Observe the project parameter table and the visible Free controls before each Fit press. The Analysis table exposes `parameters.free.*` with matching `parameters.row.*` entries. Other pages can show the same state through their parameter fields. The set at the click equals the stage's fitted directions. |
| Visible Fit press | Observe `statusBar.fit.button.clicked` on the real button. `Session.assistant.actionPointerMoved` carries the scene position and `actionPointerPressed` marks the displayed press. Each fitted stage has one press that reaches the shown button. |
| Status-bar χ² and pattern | Read the rendered text in `statusBar.fit.values`, the calculated series feeding `chart`, and the visible parameter values after the stage settles and before the next Fit press. The model exposes fit running and project calculation state and notifies when recalculation completes. |
| Chat steps | Read rendered rows in `assistant.messages`. Individual activity steps use `assistant.activity.toggle`; a grouped row uses `assistant.steps.toggle` and gives the number of steps. |
| Stop and a concurrent user edit | In the active fit, `Session.project.fit.stepText` reports **Finishing** when the final calculation starts. Use the existing `assistant.stopVisibleAction` when it is visible and enabled. A user edit to a parameter's value and the assistant's Free tick are distinct actions. |
| Undo and hand-back | Use `appBar.button.undo` and the live project values and Free flags. Undo reverses the sequence in one action. Hand-back keeps the accepted earlier stage. |
| Linked-only input | Observe `Session.project.fit.waitingForData` and whether a Fit worker starts. Refusal comes before both. |
| New relations | Observe the project's Constraints model when the relation is added and the visible `constraints.list`. The addition should be shown for a mixed-site tie or a separate magnetic scale tie. |

The probe creates its own observation record from these controls and signals. The app supplies the visible behavior through its normal controls, models, and signals.
