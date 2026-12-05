# Offcut stage × action matrix

Which user actions are valid in each state of a project, where their controls
live, and whether the invalid ones are gated. Read from the code of the
working tree on 2026-12-05. It builds on `docs/interaction-audit.md` (cited as
**F1–F31**) and doesn't repeat its findings. New findings are **N1–N17**
(section 5). The design intent is `docs/ux-design.md` ("design §n").

Line numbers in `src/window.cpp` and `src/guidance.cpp` are from a snapshot
taken while another change was being made to those files (it fixes F1–F4). They
may drift by a few lines. The cells for the stale Export button (F3) and the
"Auto" buttons (F4) show the code as it was read. That change will alter them.

Cell key:

| Mark | Meaning |
|---|---|
| **V** | Valid, and a control for it is available here |
| **G** | Invalid here, and correctly gated: disabled, hidden, or refused with a reason |
| **U** | Invalid or unsafe here, and not gated: it can be clicked, then fails, does nothing without a word, or does something surprising |
| **D** | Valid here, but the control is hidden or buried: keyboard-only, behind a deselect, or only in another stage |
| **—** | Doesn't apply: the control can't exist in this state |

---

## 1. States

The app is one window per set of document tabs. Each tab holds one `project`
(`project.h`). Its state is the product of the **data** (images, sheets, stale),
the **stage** (`p->step`), the **mode** (crop), the **job** (`p->busy`,
`p->ai_running`), the **AI review** state of the selected image, and the
window-level **provider configuration**. These columns cover the combinations
that change what the user can do.

| Col | State | Entered | Left |
|---|---|---|---|
| **E** | **Empty project**: no images, no sheets. There's no "no project" state. Closing the last tab closes the window (`window.cpp:1875-1886`), and closing the last window quits (`app.cpp:61-64`) | Launch (`main.cpp:78`); tab bar + (`window.cpp:632`); Ctrl+T (`window_canvas.cpp:593-595`); removing the last image when there were no sheets | Add images, drop, or New (`import_paths`, `window.cpp:1513-1569`); Open (`1766-1785`); an import from the AI menu (→ **I**) |
| **A0 / C0 / S0** | **Images, no sheets**, in Arrange / Colours / Sheets | An import sets `step = arrange` (`window.cpp:1564`). Stage switch, Ctrl+1/2/3 (`set_stage`, `813-828`; keys `window_canvas.cpp:614-622`) | Making sheets (`generate`, `1571-1613`, which sets `step = sheets`, `1588`); an AI result (`ai_workflow.cpp:294-296`, which sets `step = colours`) |
| **X** | **Crop mode** (Arrange, one image) | `begin_crop` (`1305-1322`) from the Crop tool (`set_tool`, `849-863`), C, a double-click (`window_canvas.cpp:412-415`), or the list menu Crop (which switches to Arrange, `1314-1315`) | `end_crop(true)` applies it: Apply, Enter, the Move tool, a click away (`window_canvas.cpp:392-396`), selecting another image (`1166`), Save (`1792`), and actions that call it first (`1220`, `1529`, `1576`, `1620`, `1659`). `end_crop(false)` **discards** it: Cancel, Esc, a stage switch (`818`), a tab switch (`636`), a new or opened tab (`891`, `1778`), Undo/Redo (`1066`, `1079`), and any job that starts without applying it first, through `refresh` (`922-923`). See N6 |
| **A1** | **Sheets made and current**, viewed in Arrange (Colours with sheets is like **S1** but without the view switch or floating marks, F8) | `generate` finishes; AI results and version changes rebuild the sheets (`rebuild_sheets`, `ai_workflow.cpp:202-208`) | An edit with `design = true` sets `stale` (`edited`, `window.cpp:1045-1059`, at `1051`) |
| **S1** | **Sheets current**, Sheets stage | As A1, or the stage switch | As A1 |
| **ST** | **Sheets stale**: the design changed after the sheets were made. Any stage | `edited(..., design=true)` (`1051`); adding images (`1562`); Flatten (`1643`) | Make sheets / Auto (`1585`); `rebuild_sheets`; imports (`1547`) |
| **I** | **Imported sheets, no images**: AI ▸ Use my own AI app ▸ Import flat illustration… or Import sheet images… into an empty project, or every image removed after making sheets | `choose_illustration` → `apply_illustration` (`window.cpp:1440-1463`, `transform.cpp:1001-1040`: it sets `cuts` and adds **no** item); masks import (`1540-1550`) | Adding images |
| **BL** | **Busy, local job**: making sheets, importing, flattening, opening, exporting, discarding or switching a version, preparing an upload | `application::task` sets `busy` and runs the work on a **copy** of the project (`app.cpp:121-125`) | On completion the copy replaces the project, **keeping only zoom and pan** from the live one (`app.cpp:152-157`). `busy = false` (`172`) |
| **BA** | **Busy, AI request or Auto run** | `start_ai` (`window_ai.cpp:526-569`, `ai_running` at `531`); `start_auto` (`1508-1570`, at `1534`) | Completion; **Cancel** (`cancel_ai`, `window.cpp:1471-1479`) |
| **RV** | **AI result pending review**: the **selected** image's current version is `pending`, and the project isn't busy | `apply_ai_result` adds a pending version and selects its image (`ai_workflow.cpp:287-294`); the review bar shows it (`sync_review`, `window_ai.cpp:581-640`, condition at `590`) | Use this (`764-779`), Discard (`794-813`), a follow-up; or **hidden only** when another image or nothing is selected (F9) |
| **Q** | **Ask after each round, paused**: an Auto run waits for Continue or Stop | `run->stop == asking` (`auto_asking`, `1175-1180`) | Continue (`1571-1578`), Stop (`1579-1594`); or **silently** when a new run replaces `autos_[p]` (`1531`) |

Three window-level dimensions are kept out of the main matrix and get their
own tables in section 2:

| Dimension | Values | Where it's read |
|---|---|---|
| **Provider configuration** | none · draws only · plans only · both · list unreadable | `ai_accounts_now` (`window_ai.cpp:160-163`); `auto_route_for` (`auto_loop.cpp:629-633`); `planning_account` (`615-627`); `drawing_account` (`595-613`) |
| **Saved state** | unsaved (no path) · saved and clean · saved and dirty | `p->path` set on save (`window.cpp:1801`); `dirty` from history (`1055-1058`); tab title " *" (`926`) |
| **Tabs** | one · several, other tab idle · other tab busy | `tabs_`/`selected_` (`window.h`); tab select (`window.cpp:633-639`); **one worker thread for every tab and window** (`app.cpp:10-26`, queue `129`) |

---

## 2. Matrix

The columns ST, I, RV and Q are data states that can be viewed in any stage.
For a control that lives in one stage (the Arrange tool row, the Sheets list),
the cell describes that stage. The notes cite the gate and say whether a guard
is silent.

### 2.1 Main toolbar and its menus

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| T1 | New (button, Ctrl+N) | V | V | V | V | U | V | V | V | V | V | V | V | V | Always enabled (`window.cpp:179`). X: the new tab's `insert` discards the crop (`891`) [N6] |
| T2 | Open (button, Ctrl+O) | V | V | V | V | U | V | V | V | V | V | V | V | V | Always enabled (`180`). X: `choose_project` discards the crop (`1778`) [N6] |
| T3 | Save (button, tab menu) | V | V | V | V | V | V | V | V | V | G | G | V | V | Disabled while busy (`931`). X: applies the crop first (`1792`) |
| T4 | Undo (button) | G | V | V | V | U | V | V | V | V | G | G | V | V | Enabled when not busy and history can undo (`942`). X: ends the crop **without** applying it, then undoes the step *before* the crop (`1066`) [N6]. Q: what Continue does after an undo isn't known (see unverified) |
| T5 | Redo (button) | G | V | V | V | U | V | V | V | V | G | G | V | V | Same (`943`, `1079`) |
| T6 | Stage switch (click) | V | V | V | V | U | V | V | V | V | U | U | V | V | No gate (`window_canvas.cpp:258-272`). X: discards the crop (`window.cpp:818`). BL/BA: the change is undone when the job publishes (`app.cpp:152-157`); each Auto round also sets the stage (`window_ai.cpp:1500`) [N4] |
| T7 | Add images (toolbar +) | V | V | V | V | V | V | V | V | V | G | G | V | V | Disabled while busy (`931`). X: applies the crop (`1529`). E: the 200×200 mm route (F5) |
| T8 | Auto (toolbar) | G | V | V | V | U | V | V | V | G | G | G | V | U | `idle && sources` (`939`); disabled with no reason (F17). X: the AI routes start a job without applying the crop, so `refresh` discards it (`922-923`). Q: starts a fresh run, and the paused run is replaced without a word (`window_ai.cpp:1531`) [N3] |
| T9 | Auto ▾ ▸ Auto | G | V | V | V | U | V | V | V | G | G | G | V | U | As T8 (`window_ai.cpp:1221`; ▾ disabled without images, `window.cpp:940`) |
| T10 | Auto ▾ ▸ Local only | G | V | V | V | V | V | V | V | G | G | G | V | V | `ready` (`window_ai.cpp:1222`). X: `generate` applies the crop |
| T11 | Auto ▾ ▸ Plan only… (planner configured) | G | V | V | V | U | V | V | V | G | G | G | V | U | `ready && plans` (`1223`). Without a planner: disabled with no reason (F6). X, Q: as T8 |
| T12 | Auto ▾ ▸ Arrange for me… | G | V | V | V | U | V | V | V | G | G | G | V | U | As T11 (`1224`) |
| T13 | Auto ▾ ▸ Options… | G | V | V | V | V | V | V | V | G | G | G | V | U | Enabled when not busy, but the ▾ button needs images (`1226-1227`, `window.cpp:940`). Q: the new Until/Rounds don't reach the paused run, which keeps `st->settings` (`window_ai.cpp:1516`, `1577`), and nothing says so [N3] |
| T14 | AI ▸ Reimagine as shadowbox… | G | V | V | V | U | V | V | V | G | G | G | V | V | `ready && images` (`window.cpp:722`). X: the "Preparing AI upload" job discards the crop |
| T15 | AI ▸ Refine with AI… | G | V | V | U | U | V | U | V | G | G | G | V | V | Enabled when the selected image has versions (`723-725`), otherwise disabled with no reason (F17). S0/S1: it acts on an image selection the Sheets stage doesn't show, whose Versions strip is hidden there (`window_ai.cpp:940`) [N8] |
| T16 | AI ▸ Fix with AI… | G | V | V | U | U | V | U | V | G | G | G | V | V | `version != 0` (`726-728`). As T15 [N8] |
| T17 | AI ▸ Cancel AI request | G | G | G | G | G | G | G | G | G | G | V | G | G | `busy && ai_running` (`729`). A local job has no Cancel anywhere |
| T18 | AI ▸ Use my own AI app ▸ Copy AI prompt | U | V | V | V | V | V | V | V | U | G | G | V | V | `ready` only (`734-744`): with no images it copies a prompt for nothing and flashes "Attach your reference images" [N12]. BL: the whole AI button is disabled (`936`) |
| T19 | … ▸ Export AI request… | U | V | V | V | U | V | V | V | U | G | G | V | V | `ready` (`745`). E/I: fails **after** the folder is picked, "Add a source image first." (`export.cpp:220-221`). X: the job discards the crop |
| T20 | … ▸ Import flat illustration… | V | V | V | V | U | V | V | V | V | G | G | V | V | `ready` (`746`). It replaces the sheets and keeps no item for the illustration (`transform.cpp:1036-1040`); see N1. X: the job discards the crop |
| T21 | … ▸ Import sheet images… | V | V | V | V | V | V | V | V | V | G | G | V | V | `ready` (`747`). Through `import_paths`, which applies the crop. Replaces the sheets (N1) |
| T22 | AI ▸ AI providers… | V | V | V | V | V | V | V | V | V | D | V | V | V | Always enabled, but the whole AI button is disabled during a local job (`936`). Still reachable through ⚙ ▸ AI providers |
| T23 | Export… (toolbar) | G | G | G | G | U | V | V | U | V | G | G | V | V | `idle && cuts` (`941`); disabled with no reason (F17). ST: F3, being fixed. X: the export job discards the crop |
| T24 | Settings ⚙ (and Ctrl+,) | V | V | V | V | V | V | V | V | V | V | V | V | V | Always enabled (`206`); modal (`settings.cpp:149-171`); opens on General (F24) |

### 2.2 Tool row

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| R1 | Move tool (and V) | V | V | G | G | V | V | G | V | V | V | V | V | V | Arrange only (`touch_controls_`, `1006`); V outside Arrange flashes "Move works in Arrange (Ctrl+1)." (`window_canvas.cpp:707-713`). X: applies the crop (`859`) |
| R2 | Crop tool | G | V | G | G | V | V | G | V | G | U | U | V | V | `begin_crop` refuses with "Select an image to crop." (`1309-1312`). BL/BA: that same reason is given **with an image selected**; the real reason is the job [N13]. AI illustration: see 2.8 |
| R3 | Snap to opening ☑ | V | V | G | G | G | V | G | V | V | V | V | V | V | Arrange, Move tool only (`tool_options_`, `1009`) |
| R4 | Touch bottom · Fit · Reset | G | V | G | G | G | V | G | V | G | G | G | V | V | Visible in Arrange when not cropping. Enabled with a selection and no job (`1011-1012`). Disabled with no reason (F17). AI illustration: see 2.8 |
| R5 | Apply / Cancel (crop) | — | — | — | — | V | — | — | — | — | — | — | — | — | `crop_actions_` (`1013`) |
| R6 | Make sheets (Colours, Sheets) | G | — | V | V | — | — | V | V | G | G | G | V | V | Shown outside Arrange (`1014`). Needs images and no job (`1015`). I: disabled, though the guidance and Export ask for exactly this (N1). In Arrange, Auto ▾ ▸ Local only stands in for it |

### 2.3 Right panel

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| P1 | Artwork list: click a row (select) | — | V | V | G | V | V | G | V | — | G | G | V | U | The list is disabled while busy (`934`). In Sheets the sheet list replaces it (`1041`). X: applies the crop (`1166`). Q: choosing another image hides Continue and Stop, and nothing else offers them (`window_ai.cpp:590`, `634`) [N3] |
| P2 | Artwork tick (show/hide) | — | V | V | G | V | V | G | V | — | G | G | V | V | Refused while busy (`window_parts.cpp:252-260`). Marks the sheets stale |
| P3 | Artwork drag (reorder) | — | V | V | G | V | V | G | V | — | G | G | V | V | Refused while busy (`window.cpp:301`) |
| P4 | Artwork right-click menu (Crop, Fit to frame, Place ▸, Touch ▸, Forward, Backward, Hide/Show, Remove) | — | V | V | G | V | V | G | V | — | G | G | V | V | Items disabled while busy (`758`). C0: Crop switches to Arrange. In Colours with sheets the placement items work, but the canvas doesn't show the change (F16). AI illustration: see 2.8 |
| P5 | Panel + (Add images) | V | V | V | G | V | V | G | V | V | G | G | V | V | `panel_widget_` disabled while busy (`931`), hidden in Sheets (`1043`) |
| P6 | Panel − (Remove image) | U | V | V | G | V | V | G | V | U | G | G | V | V | Enabled with nothing to remove. `remove_selected` returns without a word when nothing is selected (`1664-1668`) [N12] |
| P7 | Panel ↑ / ↓ (Bring forward, Send backward) | U | V | V | G | V | V | G | V | U | G | G | V | V | `move_layer` returns without a word with nothing selected or at the end of the stack (`1651-1658`) [N12] |
| P8 | Panel Flatten | U | V | V | G | V | V | G | V | U | G | G | V | V | E/I: an error box, "Add images first." (`1625-1626`). It deletes hidden images (F21) |
| L1 | Sheets list: click a row | — | G | G | — | G | G | V | V | V | G | G | V | V | `select_sheet` (`1181-1196`). Disabled while busy (`935`). Shown only in Sheets. ST: the rows don't say they're out of date (N9) |
| L2 | Sheets tick (preview) | — | G | G | — | G | G | V | V | V | G | G | V | V | `window_parts.cpp:319-328`. Preview only; every sheet is exported (F31) |

### 2.4 Properties

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| PR1 | Shadowbox form (frame, borders, Sheets, Smoothing, gap, Min. width, New images, edges, Remove floating, AI style) | V | D | D | V | D | D | D | D | U | G | G | D | D | Shown only when nothing is selected (`sync_tool_row`, `1019-1039`). After an import an image is always selected (`1561`), and after making sheets a sheet is (`1584`), so reaching it needs a deselect (F7). I: any change marks the imported sheets stale, and nothing can remake them (N1). Disabled while busy (`933`) |
| PR2 | Image name, Notes for AI | — | V | V | G | V | V | G | V | — | G | G | V | V | The image page outside Sheets (`1021-1025`) |
| PR3 | Image placement (X Y W H, rotation, Touch ×4, Fit to frame, Reset, crop pixels) | — | V | V | G | V | V | G | V | — | G | G | V | V | Hidden for an AI illustration (`window_ai.cpp:941`), though the canvas still edits it (2.8). In Colours with sheets the canvas doesn't show the change (F16) |
| PR4 | Versions strip: click a version | — | V | V | G | U | V | G | V | — | G | G | V | U | Shown when the image has versions and the stage isn't Sheets (`window_ai.cpp:940`). Click → `show_version`, a job (`915-935`). X: the job discards the crop. Q: making another version current hides Continue and Stop [N3]. Whether the disabled Properties panel blocks the painted strip while busy is unverified |
| PR5 | Versions strip: right-click | — | U | U | G | U | U | G | U | — | G | G | U | U | Only flashes a hint (`1077-1083`) (F22) |
| PR6 | Versions ⋯ menu, ✦ Refine… | — | V | V | G | U | V | G | V | — | G | G | V | V | ⋯ items are disabled while busy (`1098`). ⋯ ▸ Try again needs a click first (F22). X: the Send job discards the crop |
| PR7 | Sheet properties text (read-only) | — | — | — | — | — | — | V | U | V | — | — | V | V | `1026-1038`. ST: it still says "Every piece reaches the frame" for sheets that are out of date, and doesn't mention that they are [N9] |

### 2.5 Canvas

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| CV1 | Click an image (select) | — | V | G | G | V | V | G | V | — | G | G | V | U | Editing only when stage = Arrange, view = original and not busy (`window_canvas.cpp:305`); otherwise the click pans. Q: choosing another image hides Continue and Stop [N3] |
| CV2 | Drag an image, corner scale, rotate handle | — | V | G | G | V | V | G | V | — | G | G | V | V | Same gate (`372-427`, `428-535`). AI illustration: see 2.8 |
| CV3 | Double-click an image → crop | — | V | G | G | V | V | G | V | — | G | G | V | V | `412-415` |
| CV4 | Drag a crop edge | — | — | — | — | V | — | — | — | — | — | — | — | — | `503-528` |
| CV5 | Click empty canvas (deselect, then pan) | V | D | V | V | V | D | V | D | V | V | V | U | U | `422-426`. In Arrange it's the only pointer route to the Shadowbox page, and nothing says so (F7). RV: deselecting hides the review bar (F9). Q: it hides Continue and Stop with no other route to them [N3] |
| CV6 | Middle-drag, Space-drag, wheel zoom | V | V | V | V | V | V | V | V | V | V | V | V | V | `377-381`, `567-574`, `window.cpp:258-263` |

### 2.6 Keyboard

Ctrl chords are handled whatever has focus (`window_canvas.cpp:577-646`).
Plain keys need the canvas (or list) focused, as noted.

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| K1 | Ctrl+S | V | V | V | V | V | V | V | V | V | U | U | V | V | `save` returns without a word while busy (`1789`), but the button is disabled [N12]. Ctrl+Shift+S: see 2.10 |
| K2 | Ctrl+W, tab close box | V | V | V | V | V | V | V | V | V | G | G | V | V | `confirm_close` refuses while busy, with a message and no Cancel (`1844-1847`, F25) |
| K3 | Ctrl+T (new tab) | V | V | V | V | U | V | V | V | V | V | V | V | V | Undocumented (F26). X: `insert` discards the crop |
| K4 | Ctrl+I | V | V | V | V | V | V | V | V | V | U | U | V | V | `choose_images` returns without a word while busy (`1427-1428`) [N12] |
| K5 | Ctrl+G | U | V | V | V | U | V | V | V | U | U | U | V | U | `auto_button` returns without a word with no images or while busy (`window_ai.cpp:1233-1234`), where the toolbar button would be disabled. X, Q: as T8 |
| K6 | Ctrl+E | G | G | G | G | U | V | V | U | V | U | U | V | V | With no sheets it flashes a reason (`window.cpp:1683`). While busy it returns without a word (`1679-1680`). ST: F3. X: as T23 |
| K7 | Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y | G | V | V | V | U | V | V | V | V | U | U | V | V | Return without a word while busy (`1061-1065`). X: as T4 |
| K8 | Ctrl+1 / 2 / 3 | V | V | V | V | U | V | V | V | V | U | U | V | V | As T6 |
| K9 | Ctrl+] / Ctrl+[ | U | V | V | U | V | V | U | V | U | U | U | V | V | No stage check, and silent when nothing is selected, at the ends, or busy (`move_layer`, `1651-1658`). S0/S1: it reorders an image the stage doesn't list, and in S1 it makes the sheets stale [N8] |
| K10 | Ctrl+= / − / 0, Ctrl+, | V | V | V | V | V | V | V | V | V | V | V | V | V | `window_canvas.cpp:629-641` |
| K11 | Esc | — | V | — | — | V | V | — | V | — | U | U | U | U | `653-669`: cancels a crop, reverts a half-done drag, else deselects (canvas focused, Arrange). BL/BA: the deselect works while busy, then the job reverts it (N4). RV/Q: deselecting hides the review bar and its run controls [N3] |
| K12 | Enter | — | — | — | — | V | — | — | — | — | — | — | — | — | Applies the crop (`670-674`) |
| K13 | Delete | — | V | U | — | V | V | — | V | — | U | U | V | V | Arrange only, canvas or list focused (`675-679`). C0: does nothing, though Remove's tooltip says "(Delete)" (F16). Busy: `remove_selected` returns without a word |
| K14 | Arrows, Shift+arrows (nudge) | — | V | — | — | G | V | — | V | — | U | U | V | V | `680-693`. Busy: the key is taken but `set_transform` refuses without a word (`window.cpp:1206-1208`) [N12] |
| K15 | 0, 1–9, Page Up/Down (Sheets views) | — | — | — | — | — | — | V | V | V | U | U | V | V | Sheets with sheets (`694-700`, `723-733`). Busy: the view changes, then the job reverts it (N4). Sheets 10–12 only by Page Up/Down (F26) |
| K16 | V, C | G | V | G | G | V | V | G | V | G | U | U | V | V | `707-722`. Outside Arrange, a flash names the stage. Busy: C says "Select an image to crop." [N13] |

### 2.7 Bottom bar and review bar

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| B1 | Guidance action (Add images… / Auto / Make sheets / Show sheets / Export… / Show plan) | V | V | V | V | U | V | V | V | U | — | V | — | — | `sync_guidance` (`window.cpp:1360-1420`). X: Auto by an AI route discards the crop. I: when stale it offers **Make sheets**, which calls `generate()`, and that returns without a word because there are no images (`1574`) [N1]. BL: hidden. BA: Show plan. RV/Q: the review bar replaces the whole bar (F9) |
| B2 | Cancel (guidance bar) | — | — | — | — | — | — | — | — | — | — | V | — | — | `cancel_ai_` (`937-938`) |
| B3 | Assembled / Single sheet switch | G | G | G | U | G | G | V | V | V | U | U | D | D | Shown in Sheets only (`1016`). S0: shown with no sheets, where it does nothing [N15]. BL/BA: the job reverts the change (N4). RV/Q: the review bar hides it; 0–9 still work (F9) |
| B4 | Zoom − · Fit · + · fit | V | V | V | V | V | V | V | V | V | V | V | D | D | RV/Q: the review bar hides them; Ctrl+=/−/0 and the wheel still work (F9) |
| RB1 | Review: ✓ Use this, ↻ Try again, chips, Send, Show plan, ✕ Discard | — | — | — | — | — | — | — | — | — | — | — | V | G | `review_answers_` hidden while asking (`window_ai.cpp:633`) |
| RB2 | Review: ✎ Review… (modeless) | — | — | — | — | — | — | — | — | — | — | — | U | G | Its Send uses whichever tab and image are current **when Send is pressed** (`814-855`: `review_through_director` and `follow_up` read `current()` and `selected_item()`), and a follow-up uploads without consent [N2] |
| RB3 | Ask: ▶ Continue, ■ Stop, Show plan | — | — | — | — | — | — | — | — | — | — | — | — | V | `review_ask_` (`634`). Shown only while the paused run's image is selected and its pending version is current (`590`) [N3] |
| RB4 | Review: Cancel (follow-up running) | — | — | — | — | — | — | — | — | — | — | V | — | — | `review_cancel_` (`635-636`) |

### 2.8 Tabs, window and dialogs

| # | Action | E | A0 | C0 | S0 | X | A1 | S1 | ST | I | BL | BA | RV | Q | Gate / notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W1 | Select another tab | V | V | V | V | U | V | V | V | V | V | V | V | V | `on_select` discards the crop (`window.cpp:636`). A job keeps running in the background tab |
| W2 | Drag a tab to reorder | V | V | V | V | V | V | V | V | V | V | V | V | V | `641-650` |
| W3 | Tab menu ▸ Move to new window, or drag the tab out | V | V | V | V | U | V | V | V | V | V | U | V | U | Needs more than one tab (`693-700`); **no busy check**. BA/Q: the run's state (`autos_`, `following_up_`, `auto_timer_`) belongs to the old window, so progress, Show plan, the Ask controls and the end-of-run plan or warning stay with it [N5]. X: `take` discards the crop (`903`) |
| W4 | Tab menu ▸ Close, Close others | V | V | V | V | V | V | V | V | V | G | G | V | V | As K2. Close others asks about each tab in turn |
| W5 | Drop files on the window | V | V | V | V | V | V | V | V | V | U | U | V | V | Ignored without a word while busy (`668`) [N12]. `.offcut` files are treated as images (F14) |
| W6 | Close the window | V | V | V | V | V | V | V | V | V | G | G | V | V | As K2 (F25) |
| DL1 | Export dialog ▸ OK | — | — | — | — | U | V | V | U | V | — | — | V | V | `export_dialog` (`1676-1736`). ST: F3. X: the export job discards the crop |
| DL2 | Send to AI dialog ▸ Send (modal) | — | V | V | V | U | V | V | V | — | — | — | V | V | `open_send_dialog` (`window_ai.cpp:294-493`). Planner-only setups: see 2.9. X: the job discards the crop |
| DL3 | Consent dialog ▸ Start (modal) | — | V | V | V | U | V | V | V | — | — | — | V | U | `press_start` (`1425-1448`). Q: starts a new run; the paused one is dropped (`1531`) [N3] |
| DL4 | Auto options ▸ OK | — | V | V | V | V | V | V | V | — | — | — | V | U | As T13 |
| DL5 | Plan dialog ▸ Re-run from plan (modeless) | — | V | V | V | U | V | V | V | — | G | G | V | U | Refuses while busy with "Wait for the current job to finish." (`2026-2030`). It uses `current()` at click time, not the tab the plan came from (`2026`, `2033`) [N2]. It closes itself **before** checking that a run can start (`2032` before the flash at `1279`/`1293`) [N14]. Q: drops the paused run |
| DL6 | Plan dialog ▸ Close after edits | — | U | U | U | U | U | U | U | — | U | U | U | U | Edits are lost without a warning (F23) |

### 2.9 AI illustration selected (Arrange, not busy)

Properties hides placement and crop for an AI illustration: "an AI illustration
covers the frame and has neither" (`window.cpp:475-476`;
`placement_box_->set_visible`, `window_ai.cpp:941`). No other control checks
the type.

| # | Action | Cell | Gate / notes |
|---|---|---|---|
| AI1 | Drag, corner-scale, rotate on the canvas | U | `pointer` checks only stage, view and busy (`window_canvas.cpp:305`); `hit_test` hits it (`transform.cpp:527-533`) [N7] |
| AI2 | Crop: tool, C, double-click, list menu Crop | U | `begin_crop` checks only for a selection (`window.cpp:1305-1312`) [N7] |
| AI3 | Tool row Touch bottom · Fit · Reset | U | `apply_to_selected` (`1212-1228`). Reset re-places it with the "New images" placement, so it no longer covers the frame [N7] |
| AI4 | List menu Fit to frame, Place ▸, Touch ▸ | U | `layer_menu` (`753-811`) [N7] |
| AI5 | Arrow-key nudge | U | `window_canvas.cpp:680-693` [N7] |
| AI6 | Properties placement and crop fields | G | Hidden (`window_ai.cpp:941`) |

### 2.10 Provider configuration

| # | Action | None | Draws only | Plans only | Both | List unreadable | Gate / notes |
|---|---|---|---|---|---|---|---|
| PV1 | Toolbar Auto, Ctrl+G, guidance Auto | V | V | V | V | U | Routes by `auto_route_for` (`window_ai.cpp:1245-1259`): local, template drawing (Send dialog), Arrange for me, loop. Unreadable: the exception is swallowed and Auto runs locally **without a word** (`1240-1243`) [N11]. The tooltip doesn't name the route (F4/F6) |
| PV2 | Auto ▾ ▸ Plan only…, Arrange for me… | G | G | V | V | G | `.enabled = ready && plans` (`1223-1224`). Disabled with no reason (F6) |
| PV3 | AI ▸ Reimagine as shadowbox… | V | V | U | V | G | None: the "No AI provider yet" dialog with Open Settings (`206-246`). Plans only: the Send dialog opens, "Sends to" shows "This provider can plan and review but cannot draw…" (`ai_provider.cpp:432-433`), and **Send** fails with an error box (`window_ai.cpp:479-482`) [N11]. Unreadable: an error box (`213-216`) |
| PV4 | AI ▸ Refine…/Fix…, ✦ Refine…, ⋯ ▸ Refine… (image has versions) | V | V | U | V | G | `refine_dialog` (`274-293`). As PV3 [N11] |
| PV5 | Plan dialog ▸ Re-run from plan | U | U | U | V | U | Only a planner **and** a drawer can re-run (`1276-1295`). Every other setup closes the dialog, losing the edits, then flashes or shows a box [N14] |
| PV6 | Settings ▸ AI providers | V | V | V | V | V | Always |

### 2.11 Saved state

| # | Action | Unsaved | Saved, clean | Saved, dirty | Gate / notes |
|---|---|---|---|---|---|
| SV1 | Save, Ctrl+S | V | V | V | `save` (`window.cpp:1787-1834`). The first save asks for a path; later saves write in place |
| SV2 | Ctrl+Shift+S | V | U | U | It is Save; there's no Save As (`window_canvas.cpp:587-589`, F13) |
| SV3 | Close a tab or the window | V | V | V | Asks only when dirty (`window.cpp:1849-1873`). The window title has no dirty mark; only the tab has " *" (`926`, `929`) |
| SV4 | Open into this window | V | V | V | Replaces only an untouched empty tab (`reusable`, `875-879`); otherwise a new tab |
| SV5 | Start an AI action | V | V | V | Requests are written to the settings folder when unsaved, beside the project when saved (`window_ai.cpp:178-185`). Nothing says where before the run; the record dialog shows the path afterwards |

### 2.12 Several tabs

| # | Action | Other tab idle | Other tab busy, local | Other tab busy, AI or Auto | Gate / notes |
|---|---|---|---|---|---|
| MT1 | Start any job in this tab (Make sheets, Add images, Export, Open, Auto…) | V | U | U | One worker thread runs every job in turn (`app.cpp:10-26`, `129`). This tab shows "Making sheets…" while it waits behind the other tab's job, possibly a minutes-long AI run. Nothing says it's queued [N10] |
| MT2 | Watch an Auto run's elapsed time after switching tabs | V | V | U | `auto_timer_` is one per window (`window_ai.cpp:1538`, `1558`). When the first run ends it stops the other tab's timer [N10] |
| MT3 | See a flash or a job's outcome | U | U | U | `flash_` is one per window (`window.h`), so a flash from tab A shows on tab B. The outcome tracker reports only the current project (`window.cpp:993-996`), so the outcome of a job that finishes in a background tab is never shown [N16] |
| MT4 | Read a failed job's error | U | U | U | The error box is titled "Offcut" with no parent window and doesn't name the project (`app.cpp:176-177`) [N16] |
| MT5 | Use a modeless Plan or Write review dialog after switching tab | U | U | U | They act on the current tab and selection (`window_ai.cpp:2026`, `845-847`) [N2] |
| MT6 | Move the tab to another window | V | V | U | As W3 [N5] |

---

## 3. Location review

Where each action's control lives compared with where the user is when they
need it. "OK" rows are left out unless they're a reference point.

| Action | Where it is | Where the user is when they need it | Verdict | Recommended home |
|---|---|---|---|---|
| **Continue / Stop** for a paused run | Review bar, shown only while that image is selected (`window_ai.cpp:590`, `634`) | Anywhere in the project: the run waits for an answer | **Wrong region**: tied to the image selection, not to the run | The guidance bar, which already carries the running run's progress, Show plan and Cancel (`window.cpp:1366-1378`): "Auto · round 2 of 3 paused · [Continue] [Stop]". Show it whatever is selected |
| **Write a review** (modeless) and the **Plan dialog** | Modeless windows that act on the current tab and selection at click time | The image the review or plan is about | **Detached** from the thing they act on | Store the project and image or version in the dialog state (the Plan dialog already keeps `s->doc` and never uses it) and act on that |
| **Export…** | Toolbar, far right; guidance only when there are no issues (`guidance.cpp`, the floating line has no Export) | The Sheets stage, right after checking the sheets | **Far** from where checking ends | Add **Export…** to the Sheets tool row beside **Make sheets**. Keep it in the guidance bar even with warnings, since export already writes floating pieces |
| **Sheet-making knobs** (Sheets, Smoothing, Remove floating) | Shadowbox page, behind a deselect (F7) | The Sheets stage | **Wrong region** (F7) | As F7: a Sheets section in Sheets' Properties |
| **Refine / Fix with AI** | AI menu (toolbar), ⋯ and ✦ in Versions | With the image and its Versions strip | **Duplicated**; the toolbar copy acts on an image selection the Sheets stage doesn't show | Keep ✦/⋯ and add the pair to the image's list menu. In the AI menu, name the target ("Refine “Mochi”…") and disable it in Sheets with "Select an image in Arrange" |
| **Ctrl+] / Ctrl+[** (reorder) | Global chord | The Artwork list (Arrange, Colours) | **Too broad** | Ignore it, or flash "Arrange (Ctrl+1)", outside the stages that list images, as V/C already do |
| **Import sheet images…** | AI ▸ Use my own AI app | Sheets, or wherever images come in | **Buried**: masks are not an AI feature | Add an "Import sheets…" entry next to Add images (toolbar + menu) or a Sheets-list header button. Keep the AI-menu copy for the "own AI app" round trip |
| **Import flat illustration…** | AI ▸ Use my own AI app | Same | Placement is OK, but the result has no home: no item keeps the illustration, so it can't be seen in Arrange and Make sheets can't rebuild it (N1) | Import it as an AI-illustration item with the picture as its version, like an AI result, so Arrange, Make sheets and Versions all work |
| **Versions strip** | Image Properties, **hidden in Sheets** (`window_ai.cpp:940`) | Judging a result means looking at the sheets | **Inconsistent**: the review bar, AI ▸ Refine and Fix all work for the selected image in Sheets, but its strip doesn't show | Show the strip in Sheets for the selected image, with Properties holding the image's section under the sheet's. Or hide every image-scoped AI action in Sheets |
| **Crop edits and Undo** | Crop is a mode; Undo is the toolbar's | Inside the crop | **Mismatched**: Undo leaves the crop and undoes the step before it | While cropping, Ctrl+Z restores the crop rectangle as it was when the crop started (it's held in `crop_`) and stays in crop mode |
| **Cancel** | Guidance bar (AI only), AI menu, review bar | During any long job, local ones too (making sheets for a large frame, tracing) | **Missing** for local jobs | Every task already gets a `cancel` flag (`app.cpp:121`). Show Cancel for every job whose work checks it (whether local work checks it is unverified) |
| **AI providers…** | ⚙ (opens General, F24); AI menu, which is greyed out during local jobs (`window.cpp:936`) | Anywhere | **Gated by the wrong condition** | Enable the AI menu's non-job items (AI providers…) while busy, as for AI jobs |
| **Project frame** (Shadowbox) | Properties when nothing is selected | After the first import; in Arrange | Hidden (F5, F7) | As F7: a pinned "Shadowbox" row at the top of the Artwork list |
| Image placement (three copies: tool row, Properties, list menu) | Arrange | Arrange | Duplicated, with different words (F15), but each is where the user is | OK. Gate all three by image type (N7) |
| Stage switch, Undo/Redo, Settings | Toolbar | Any | OK | — |

---

## 4. Discoverability gaps

Actions that are valid in a state with no visible way to them there. Gaps the
audit already lists are only referenced: Shadowbox behind a deselect (F7),
undocumented keys (F26), right-click on a version (F22), sheets 10–12 (F26),
picking a sheet on the canvas (2.6 of the audit).

| State | Valid action | Only route | Ref |
|---|---|---|---|
| **Q** with another image or nothing selected | Continue or Stop the paused run | Re-select the run's image **and** make its pending version current. No text says so; the guidance bar shows the normal next step. Toolbar Auto looks like the way back but starts a new run | `window_ai.cpp:590`, `634`, `1531` [N3] |
| **RV** in Sheets | Notice that a result is waiting | Only if that image is still selected (its ⚑ is in the Artwork list, which Sheets replaces with the sheet list) | `window.cpp:1041`, `window_parts.cpp:219` |
| **I** in Arrange | See the imported sheets | The stage switch. The Arrange canvas paints "No sheets yet / Auto (Ctrl+G) makes the sheets…" while sheets exist (`window_canvas.cpp:121-128`; `update_preview` draws nothing for view = original with no images, `78-90`) | [N1] |
| **ST** in Sheets | Know that the sheets on screen are out of date | The guidance sentence and the stage switch's "•" (`window_canvas.cpp:224-230`). The canvas, sheet rows and sheet text don't say | [N9] |
| **BL/BA** in several tabs | Know that a job is **waiting** for another tab's job | None: the bar says "Making sheets…" as if it were running | `app.cpp:129` [N10] |
| **BL** | Reach AI ▸ AI providers… | ⚙ ▸ AI providers (the AI menu is greyed out) | `window.cpp:936` |
| **X** | Restore the crop to how it started without leaving crop mode | None. Cancel (Esc) leaves the mode; Ctrl+Z leaves it and undoes another step | N6 |
| **E** | Ctrl+T, a new empty tab | Keyboard, or the tab bar's + if the toolkit draws one (unverified, as in the audit) | F26 |
| Any, saved or not | Know where AI requests are written | The record dialog after a run ("Request: …") | `window_ai.cpp:178-185`, `878-885` |

---

## 5. Findings

Ranked within each severity. Each is new against `docs/interaction-audit.md`.
The four issues being fixed in parallel (F1–F4) aren't counted.

### Blockers

**N1. Imported sheets with no images reach a dead end, and imported sheets are thrown away by the next Make sheets.** (blocker)
Evidence: AI ▸ Use my own AI app ▸ Import flat illustration… sets only
`cuts` (`transform.cpp:1036-1040`) and keeps no item. Import sheet images does
the same (`window.cpp:1540-1550`). In a project with no images (state **I**),
any Shadowbox change goes through `edited(..., design=true)`, which sets `stale
= !cuts.empty()` (`1051`). The guidance then shows "Design changed: make the
sheets again before exporting." with **Make sheets** (`guidance.cpp`,
`window.cpp:1401-1404`). Export offers "Make sheets, then export" (`1717`).
Both call `generate()`, which returns without a word when there are no images
(`1574`). Auto and the tool-row Make sheets are disabled (`939`, `1015`). The
Arrange canvas meanwhile says "No sheets yet" (`window_canvas.cpp:124-127`).
With images present, Make sheets silently replaces the imported sheets with
locally made ones. Undo is the only way out, and nothing points to it.
Why it matters: someone who used their own AI app (design §8 "Manual route")
can't export after touching a setting. The UI keeps sending them to a button
that does nothing.
Fix: import the illustration as an `ai_illustration` item with the picture as
version 1. Then Make sheets rebuilds from it through the palette path that
already exists (`transform.cpp:1379-1396`), and Arrange shows it. For mask
imports, don't mark them stale on changes they don't depend on (Sheets,
Smoothing, Remove floating). When `generate` can't run, say why: "These sheets
were imported; import them again, or Undo." Never offer an action whose guard
will refuse it.

**N2. Modeless Write review and Plan dialogs act on whatever tab and image are current when their button is pressed.** (blocker: it can upload the wrong picture)
Evidence: ✎ Review… opens a modeless dialog (`window_ai.cpp:826-836`). Its Send
calls `review_through_director` / `follow_up`, which read `current()` and
`selected_item()` at that moment (`845-847`, `599-601`, `704-706`). A follow-up
in a thread sends without the consent dialog (`712-714`, `762`). The Plan
dialog stores `s->doc` (`1873`) but **Re-run from plan** uses `current()`
(`2026`, `2033`). With "Don't ask again" set for the other tab's project, that
run starts without a dialog (`1301-1305`).
Why it matters: a user writes a review for image A, clicks image B to compare,
then presses Send. B's picture goes to the provider with A's critique. The same
happens across tabs. Nothing on screen links the dialog to its image.
Fix: capture the project, image id and version id when the dialog opens
(`review` state, `plan_state` already has `doc`, `layer`, `version`), and act on
those. Put the image name in the dialog title ("Review “Mochi”, version 3").
If that image or version is gone, say so instead of sending.

### Confusing

**N3. A paused "Ask after each round" run hangs on the image selection, and three actions drop it without a word.** (confusing, high)
Evidence: Continue / Stop / Show plan live in the review bar. That bar shows
only while the **selected** image's current version is pending (`window_ai.cpp:590`,
`634`). Clicking empty canvas, Esc, choosing another image, or clicking
another version hides them (CV5, K11, P1, PR4). Toolbar Auto, Ctrl+G, Plan only,
Arrange for me, consent Start and Re-run from plan all replace `autos_[p]` with
a new run (`1531`), so the paused run is gone, with no question asked. Auto
Options shows "(Ask after each round, 3 rounds)" but its changes don't reach
the paused run, which keeps its own settings (`1516`, `1577`). The paused run
is also one per window (`autos_`), so moving the tab drops it (N5).
Why it matters: the user paid for a round of planning and drawing. After a
natural click elsewhere, nothing says the run is still waiting, and pressing
Auto to "continue" starts over.
Fix: show the paused state in the guidance bar from `auto_asking()`, whatever
is selected: "Auto paused after round 2 of 3 · [Continue] [Stop] [Show plan]".
When a new Auto would replace a paused run, ask "Continue the paused run, or
start a new one?". Let Options' Until/Rounds update `st->settings` while the
run is paused, or say it applies to the next run.

**N4. What the user changes during a job is undone when it finishes.** (confusing)
Evidence: `application::task` works on a copy taken at the start, and on
success replaces the project with it, keeping only zoom and pan
(`app.cpp:122`, `152-157`). During a job the stage switch, Ctrl+1/2/3, the
Assembled/Single switch, 0–9 and Page Up/Down, and Esc-deselect all stay live
(T6, K8, B3, K15, K11). Their effect is reverted when the job publishes. Each
Auto round also writes `step`, `view` and the selection from its snapshot
(`window_ai.cpp:1496-1501`). Design §3 says "Jobs never block the window… everything
else stays editable".
Why it matters: during a minutes-long Auto run or an export trace, a user who
switches to Arrange to look is pulled back, or lands somewhere they didn't
choose, when the job ends.
Fix: in the completion handler, carry over the view state the user can change
while busy (`step`, `view`, `selected_cut`, `selected_layer` when still valid),
as zoom and pan already are. Only a job that is *meant* to move the stage
(making sheets, an AI result) sets it, and only when the user hasn't moved
since the job started.

**N5. Moving a tab with a running AI job or a paused run to another window strands its UI in the old window.** (confusing)
Evidence: Move to new window and tab drag-out are enabled whenever there's more
than one tab, with no busy check (`window.cpp:693-700`, `650`). The run's state is
per window: `autos_`, `following_up_`, `auto_timer_` (`window.h`). Progress
posts `refresh()` to the old window (`window_ai.cpp:1481-1504`). At the end,
`show_plan`, the warning box and the flash go to the old window (`1552-1568`).
In the new window `auto_running()` is false, so the guidance bar shows no
timer and no Show plan (`window.cpp:1366-1378`). A paused run's Continue/Stop
are lost.
Fix: disable Move to new window and refuse the drag while `busy` or
`auto_asking()`, with a reason ("Wait for Auto to finish"). Or move the
per-project run state into `project` or `application` so it travels with the
tab.

**N6. Crop mode ends two different ways, and Undo inside it does the unexpected.** (confusing)
Evidence (state X, section 1): selecting another image, Save, Make sheets, Add
images, Flatten, reorder, a click away, Enter and the Move tool **apply** the
crop. A stage switch, a tab switch, a new or opened tab, Undo/Redo, Remove and
**any job that doesn't apply it first** (AI actions, Export, Import flat
illustration, a version click: `refresh` at `window.cpp:922-923`) **discard**
it, without a word. Ctrl+Z ends the crop unapplied, then undoes the edit
*before* the crop (`1066`).
Why it matters: whether a few minutes of careful trimming survives depends on
which unrelated control was clicked next. Ctrl+Z, the universal "back one
step", throws away the crop *and* an earlier edit.
Fix: one rule. Apply on every implicit exit (stage, tab, job start), as
clicking away already does, and keep Esc/Cancel as the only discard. While
cropping, make Ctrl+Z reset `crop_` to where the crop started and stay in crop
mode.

**N7. An AI illustration's placement is gated in Properties only.** (confusing)
Evidence: Properties hides placement and crop because an AI illustration
"covers the frame and has neither" (`window.cpp:475-476`,
`window_ai.cpp:941`). The canvas still drags, scales, rotates and crops it
(`window_canvas.cpp:305`, `412-415`). The tool row's Touch bottom/Fit/Reset, the
list menu's Crop/Fit to frame/Place/Touch, C, and the arrow keys all act on it
(section 2.9). Reset re-places it with the "New images" placement, so it stops
covering the frame. The next sheets are then made from the moved drawing.
Fix: one predicate, `placeable(layer)`, checked by `selected_transform`'s
editing callers, `begin_crop`, `apply_to_selected`, `layer_menu` and the nudge
keys. Disabled items say "AI illustrations fill the frame".

**N8. Image actions keep working in Sheets on a selection that stage doesn't show.** (confusing)
Evidence: Sheets replaces the Artwork list with the sheet list (`window.cpp:1041`)
and hides the image Properties and Versions (`1019-1025`, `window_ai.cpp:940`).
But Ctrl+]/[ reorders the still-selected image, with no stage check, and makes
the sheets stale (`window_canvas.cpp:623-628`, `window.cpp:1651-1662`). AI ▸
Refine with AI… and Fix with AI… are enabled for it (`723-728`), and the review
bar shows its result.
Why it matters: in Sheets a chord changes the design invisibly, and the sheets
go stale for no visible reason. An AI menu item sends a picture the user can't
see is chosen.
Fix: gate Ctrl+]/[ to Arrange and Colours (flash "Reorder in Arrange (Ctrl+1)",
as V and C do). In Sheets, either show which image is selected (a line in the
Sheet properties, "Image: Mochi") or disable image-scoped AI items there with
a reason.

**N9. Stale sheets look current in the Sheets stage.** (confusing)
Evidence: when `stale` is set, the Sheets canvas, rows and Sheet properties
are unchanged. The text still says "Every piece reaches the frame" and gives
the old Design Space size (`window.cpp:1026-1038`). Only the guidance sentence
and the stage switch's "•" change (`guidance.cpp`, `window_canvas.cpp:224-230`).
The floating counts and red marks describe the old sheets.
Fix: when stale, tint or label the Sheets canvas ("Out of date: made before
your last change · [Make sheets]"), grey the sheet rows' issue text, and start
the Sheet properties with "Out of date."

**N10. Jobs in different tabs wait for each other, with nothing to say so.** (confusing)
Evidence: one `std::jthread` runs every job from every window in turn
(`app.cpp:10-26`, queue at `129`). An Auto run is one job lasting minutes
(`window_ai.cpp:1545-1569`). A Make sheets started in another tab shows
"Making sheets…" and runs only after the AI run ends. `auto_timer_` is one per
window, so the second tab's elapsed time stops when the first run ends
(`1538`, `1558`).
Fix: run AI work (mostly network waits) on its own thread or per-job threads,
so local jobs aren't queued behind it. If queuing stays, show "Waiting for
“Other project” to finish…" and keep the timer per project.

**N11. With a planner but no drawer, the drawing actions are enabled and then fail. If the provider list can't be read, Auto silently runs locally.** (confusing)
Evidence: AI ▸ Reimagine…, Refine…, Fix… check only that *some* entry exists
(`offer_settings`, `window_ai.cpp:206-217`). With planner-only entries the Send
dialog opens, "Sends to" shows "This provider can plan and review but cannot
draw…" (`ai_provider.cpp:432-433`), and **Send** is enabled and fails with an
error box (`window_ai.cpp:479-482`). Separately, if the account list throws,
`auto_button` swallows the error and calls `generate()` (`1240-1243`), while
every other AI entry point shows the error (`1271-1274`, `213-216`).
Fix: enable drawing actions only when `drawing_account()` exists. Otherwise
keep the item with a reason: "Reimagine… — needs a provider that draws
(Settings ▸ AI providers)". In `auto_button`, show the error box (or flash it
with Open Settings) before falling back to local, and say "Ran on this
computer: AI providers couldn't be read."

### Polish

**N12. Enabled controls and shortcuts that do nothing without a word.** Panel
Remove / Bring forward / Send backward with nothing selected or at the end of
the stack (`window.cpp:1651-1668`), and Flatten's error box with no images
(`1625-1626`): the audit lists these in its inventory (its 2.1) but not as a
finding. Copy AI prompt with no images (`734-744`). While busy: Ctrl+S, Ctrl+I,
Ctrl+G, Ctrl+E, Ctrl+Z/Y, Delete, arrow nudges and dropped files are swallowed
(`1789`, `1427-1428`, `window_ai.cpp:1233`, `1679-1680`, `1061-1065`,
`1206-1208`, `668`). Ctrl+G with no images too. Fix: bind the panel buttons'
enabled state to the selection and stack position in `sync_tool_row`. For keys
and drops refused while busy, flash "Wait for <activity> to finish (Cancel in
the bar)."

**N13. Crop while busy gives the wrong reason.** The Crop tool and C call
`begin_crop`, whose single message covers "no selection" and "busy": "Select
an image to crop." (`window.cpp:1309-1312`). Fix: split the guard: busy →
"Wait for <activity>…", no selection → as now.

**N14. Re-run from plan closes the dialog before checking it can run.** The
dialog closes (`window_ai.cpp:2032`), then `auto_with_ai` may refuse: no planner
(`1279`), no drawer (`1293`), unreadable list (`1271-1274`), or consent
Cancel (`1411-1412`). Any edited plan is gone. Fix: check `planning_account`
and `drawing_account` before closing, and disable the button with the reason.
Close only once the run has started (or keep the edits on the version, F23).

**N15. The Assembled/Single switch shows in Sheets with no sheets.** `view_switch_`
depends only on the stage (`window.cpp:1016`). Fix: also require
`!p->cuts.empty()`.

**N16. Flash and job outcomes are per window, not per project.** `flash_` and
the new outcome tracker (`window.cpp:993-996`) belong to the window. A flash
from tab A appears on tab B after a switch. A job that finishes in a
background tab never reports its outcome. A failed job's error box is titled
"Offcut" with no parent and no project name (`app.cpp:176-177`). Fix, worth
folding into the F2 work in progress: keep the last outcome on the `project`,
show it when its tab is selected, and put the project name in error titles.

**N17. Small gating mismatches.** The AI menu is greyed out during a local job,
so its AI providers… item is unreachable (`window.cpp:936`). Enable the menu
and its non-job items. The window title has no dirty mark; only the tab shows
" *" (`926`, `929`). Add " *" to the title.

---

## 6. Counts

Main matrix (2.1–2.8) plus the AI-illustration, provider, saved-state and
tabs tables (2.9–2.12):

| Mark | Main matrix (2.1–2.8, 13 states) | Side tables (2.9–2.12) | Total |
|---|---|---|---|
| U | 126 | 27 | **153** |
| D | 16 | 0 | **16** |

By region (U / D): toolbar and menus 31 / 1 · tool row 2 / 0 · right panel
7 / 0 · Properties 12 / 8 · canvas 3 / 3 · keyboard 40 / 0 · bottom and
review bars 6 / 4 · tabs, window and dialogs 25 / 0 · AI illustration 5 / 0
· providers 7 / 0 · saved state 2 / 0 · several tabs 13 / 0.

Many U cells share one cause: crop discarded by a job or a switch (N6), the
paused run dropped (N3), keys swallowed while busy (N12), job revert (N4).
The findings, not the cell count, are the work list.

## 7. Top 10 fixes

1. **N2**: bind the modeless Review and Plan dialogs to their project, image and version, and name the image in the title.
2. **N1**: import a flat illustration as an AI-illustration item. Never offer Make sheets when `generate` would refuse it.
3. **N3**: show a paused Auto run in the guidance bar with Continue/Stop whatever is selected. Ask before a new run replaces it.
4. **N6**: apply the crop on every implicit exit. Ctrl+Z in crop mode resets the crop, not the previous step.
5. **N4**: carry the user's stage, view and selection over when a job publishes, as zoom and pan are.
6. **N8**: gate Ctrl+]/[ and image-scoped AI items outside Arrange/Colours, or show the selected image in Sheets.
7. **N9**: mark stale sheets as out of date on the Sheets canvas, rows and sheet text.
8. **N7**: one `placeable()` check for canvas, tool row, list menu, crop and nudge, so AI illustrations can't be moved by accident.
9. **N11**: enable drawing actions only with a drawing provider, with the reason otherwise. Report an unreadable provider list instead of silently running locally.
10. **N10**: run AI work off the shared worker, or show "Waiting for …" for queued jobs, with a timer per project.

## 8. Not verifiable from code

- Whether a disabled container (`properties_->set_enabled(false)`, `window.cpp:933`) stops pointer events reaching the painted Versions strip inside it while busy. If not, clicks reach `show_version`, which refuses without a word (`window_ai.cpp:918`).
- What Continue does after the user has undone, edited or flattened while a run is paused (Q). `run_auto` resumes from `st->run`, while the project may no longer match.
- What Auto ▾ ▸ Local only does to a paused run's later Continue.
- Whether the plans-only review path (chips or Review… on an Arrange-for-me version, `review_through_director` with no drawer) runs or fails.
- Whether local jobs check the `cancel` flag every task gets (`app.cpp:121`), which decides whether a Cancel for local jobs could work.
- Whether modal dialogs (Send, consent, Export, Settings) stop the main window's chords, such as Ctrl+1 or Ctrl+W, while open. Rapport dialogs are modal unless `.modeless()` (`rapport core/include/rapport/layout.h:1665-1669`); key routing under a modal wasn't traced.
- Carried over from the audit: whether the tab bar draws a "+", whether clicking empty space in a single-selection list clears it, and how Ctrl-chord codepoints arrive on Windows.
- How the F1–F4 changes being made now will change the cells for T8/T9 (Auto routing), B1 (guidance Auto/Make sheets), T23/K6/DL1 in ST (stale Export) and MT3 (outcomes).
