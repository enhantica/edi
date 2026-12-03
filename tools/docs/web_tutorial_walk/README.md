# Browser project save and open walk

Use the packed `edi-webapp` from the Tests workflow. The walk uses headed
Chromium and its file pickers. Run from the repository root with Python 3.11+
and GitHub CLI access. For the Linux capture display, use the app environment,
`xfwm4`, XTest and ImageMagick.

```sh
walk_tools="$PWD/tools/docs/web_tutorial_walk"
run=...     # Tests workflow run ID
branch=...  # expected run head branch
head=...    # full expected run head SHA
evidence=... # absolute path to a fresh directory
chrome=...  # absolute path to a headed Chromium executable

python "$walk_tools/walk.py" prepare "$run" "$branch" "$head" "$evidence"

# Run in a separate terminal and keep the window open through the walk.
pixi run -e app --skip-deps bash "$walk_tools/launch.sh" "$evidence/site" \
    "$evidence/browser" "$chrome"
```

Preparation checks the requested run head and verifies the site archive by
artifact ID and SHA-256. It records the compiled commit and tree, then plans
against that commit. It writes one `lessons/<lesson>/cards.json` per lesson
with a project save or open check, including the saved-result verifier card
for 7.3. It reads the tutorial files from GitHub if the compiled commit is
absent locally.
For a dry run on an artifact that predates the lesson catalogue,
use the Project page to exercise the same pickers and record it as a baseline.

## Capture each card

Use a fresh scratch directory for the files selected in each lesson. Follow the
lesson in **Home › Tutorials** to each recorded card. Select the indicated
folder or ZIP through the real picker, using the exact basename in the card.
For a folder save, create the named empty folder inside the scratch directory
before opening the picker. Confirm Chrome's write permission when offered.
Use the menu item itself to open the picker so the browser receives a user
gesture. Capture the card before the selection, the selection in the picker,
and the next card or blocked card after the picker closes. A change to **Location**
or a written file alone does not establish that the lesson advanced.

On the Linux capture display, use the screenshot's original pixel coordinates.

```sh
walk="$evidence/browser"
lesson="$evidence/lessons/1.2"
DISPLAY="$(cat "$walk/display")" import -window root "$lesson/01-before.png"
python "$walk_tools/input.py" "$walk/display" click 500 350
python "$walk_tools/input.py" "$walk/display" key Control_L l
python "$walk_tools/input.py" "$walk/display" type "/absolute/scratch/lbco_simulation.zip"
```

Click **Open** to confirm the typed path. When saving a ZIP, navigate to the
scratch directory in the save picker and confirm **Save**. After a successful
save, wait for the next card or updated **Location**, then record the file:

```sh
python "$walk_tools/walk.py" snapshot "/absolute/scratch/lbco_simulation.zip" \
    "$lesson/saved.json"
```

For a reopen of a project saved earlier in the same lesson, first cancel the
picker and confirm the named Open card still awaits input. Then select a valid
project with the **same basename** and different model contents. Record both
input snapshots. The named Open card must stay blocked, and the active model
must still show the saved value. Finally choose the original through the same
picker. Record advancement and the lesson's reopened result. For 1.2, use the
existing public ZIP fixture to change the saved cell length. For 5.5, make the
corresponding changed folder beside the original.

```sh
python tests/fixtures/app_cases/web_tutorial_reopen_fixture.py \
    "$scratch/original/lbco_simulation.zip" "$scratch/changed"

python "$walk_tools/walk.py" folder-control \
    "$scratch/original/nio_type_iv" "$scratch/changed/nio_type_iv"
```

For a learner-supplied starting folder, select a valid project with a different
basename first and confirm the Open card stays blocked. Then select the required
folder and check the lesson's result. The opening lesson has no saved digest for
this input. Use the actual 3.3 output in 3.4 and 3.5, and the outside assistant's
output in 7.3. Record the input snapshot and refer to it in each lesson.

| Lesson | Project saves and opens |
| --- | --- |
| 1.1 | Save folder `lbco_hrpt_copy`. Check the saved location. |
| 1.2 | Save ZIP `lbco_simulation.zip`. Reopen with the changed-then-original ZIP control. Check the calculated pattern. |
| 3.3 | After fitting, save `lbco_hrpt_fitted`. Retain this folder for the 3.4 and 3.5 starts. |
| 3.4 | Open `lbco_hrpt_fitted`, then save `lbco_report`. Retain the report export observations separately from the project save. |
| 3.5 | Open `lbco_hrpt_fitted`, then save `lbco_correlations`. |
| 3.9 | After calibration, save `ceo2_calibrated`. |
| 5.4 | Save and snapshot `cosio_candidate_a` and `cosio_candidate_b` separately. |
| 5.5 | Save `nio_type_iv`, then reopen with the changed-then-original folder control. Check the reopened model. |
| 6.5 | Save `latp_scan` at the named card. Retain the folder before continuing the scan. |
| 7.2 | Verify the catalogue omits the lesson when the Web App has no built-in assistant. The two saves are desktop steps. |
| 7.3 | Open the outside assistant's `lbco_ai` folder and run the saved-result check on that folder. |

Record the observed outcome and evidence filenames beside each lesson's
`cards.json`. Leave a card unverified if the picker, app state or saved file
could not be observed. Keep `producer.json` and the browser log with the walk.

## Verify the outside assistant's saved result

For 7.3, select the original `lbco_ai` folder with **Open project folder…**.
If the assistant provided a ZIP, extract it before selecting the folder that
directly contains `project.edi`. For a project available only in the browser,
get the assistant's saved output on disk and open its folder again. Capture the
picker and the next card after the browser accepts the folder. Record the
selected folder with `snapshot` before continuing.

```sh
project="/absolute/scratch/My projects/lbco_ai"  # the folder selected in the picker
lesson="$evidence/lessons/7.3"
python "$walk_tools/walk.py" snapshot "$project" "$lesson/opened.json"
```

Capture **Compare the measured data** and follow its instructions through
step 7 of the Python lesson. Find the same folder in the host file manager and
check that `project.edi` is directly inside. Use the full path from the file
manager or terminal. Keep the step unverified if the candidate card gives no
browser route to that folder or if the original folder is unavailable.

To log the published Python check, use a clean checkout of the `compiled_commit`
in `producer.json` and a host Python environment with EasyDiffraction and
PyYAML. The verifier creates its own working directory.

```sh
candidate="/absolute/path/to/compiled checkout"

(
    set -e
    compiled=$(python -c 'import json, sys; print(json.load(open(sys.argv[1]))["compiled_commit"])' \
        "$evidence/producer.json")
    test "$(git -C "$candidate" rev-parse HEAD)" = "$compiled"
    test -f "$project/project.edi"
    python "$candidate/tools/docs/web_tutorial_walk/walk.py" snapshot "$project" "$lesson/verify-input.json"
    cmp "$lesson/opened.json" "$lesson/verify-input.json"
    python "$candidate/tools/docs/verify_outside_lesson.py" "$project" > "$lesson/verifier.log" 2>&1
)
```

Record the exit status and log beside the card capture and both snapshots.
The saved result passes when the verifier exits successfully on the same
folder that the browser opened.
