# Offcut interaction audit

What a user can click, type, drag and press at each step from a picture to cut
files, read from the code as of commit `1c78869` plus the working tree. Each
claim cites `file:line`. Where the code alone can't settle a point, the text
says so. The design intent it is compared with is `docs/ux-design.md` (cited as
"design §n").

Severity: **blocker**: a first-time user can end up with a wrong result, a dead
end, or no idea that the result exists. **confusing**: the user can get there,
but the UI misleads them or hides the way. **polish**: friction, inconsistency
or missing affordance.

---

## 1. The flows

### 1.1 Manual (no AI provider configured)

| # | Step | How the user gets there | What it produces |
|---|---|---|---|
| 0 | Launch | `main.cpp:78` opens one window with one empty "Untitled" project tab. Command-line paths go to `load_paths(..., create=true)` (`main.cpp:79-83`), so they get the frame dialog | Empty canvas: "Drop a picture here" (`window_canvas.cpp:121-128`), guidance "Add an image to start…" with an **Add images…** button (`guidance.cpp:11-12`, `window.cpp:1376-1379`) |
| 1 | Start a project | Three routes, and each gives a different frame (see F5): **New** (Ctrl+N) → file picker → **New project** dialog (`window.cpp:1468-1486`, `54-138`); **drop** files on the window: no dialog, 8×10 in. sized to the image's orientation, placement from subject detection (`window.cpp:663-680`, `transform.cpp:103-111`); **Add images** (Ctrl+I, toolbar +, panel +, guidance button) into the empty project: no dialog and no image-based defaults, so a 200×200 mm Custom frame with Fit placement (`window.cpp:1463-1466`, `project.h:148-157`) | A project with layers ("Artwork"); stage = Arrange (`window.cpp:1543`) |
| 2 | Arrange | Ctrl+1, or the stage switch | Placed images in the frame |
| 3 | Colours | Ctrl+2. There are no colour tools yet: "Colour tools come next. For now, Auto reduces the composition to sheets." (`window.cpp:225`) | Nothing of its own (see F8) |
| 4 | Make sheets | Toolbar **Auto** (Ctrl+G) → `auto_button()` → with nothing configured `generate()` (`window_ai.cpp:1245-1249`); or guidance **Auto**, or the tool-row **Auto** in Colours/Sheets, both of which always call `generate()` (`window.cpp:1380-1383`, `245`) | `cuts` (sheets); stage = Sheets, Assembled view (`window.cpp:1556-1580`) |
| 5 | Sheets | Ctrl+3 | Check the sheets, tick which to preview, Assembled/Single view |
| 6 | Export | Toolbar **Export…** (Ctrl+E), or guidance **Export…** once there are no issues (`guidance.cpp:31`) → Export dialog → **Export SVGs…** → folder picker → background job | Folder `offcut-layers[-n]` with numbered SVGs, PNG masks, preview, ASSEMBLY.txt (`export.cpp:186-212`) |
| 7 | Save | Ctrl+S / toolbar Save / tab menu Save. The first save asks for a path (`window.cpp:1745-1792`) | `.offcut` file |

### 1.2 AI routes

The toolbar **Auto** routes by what Settings holds (`auto_loop.cpp:629-633`,
`window_ai.cpp:1230-1260`). The button's tooltip doesn't say which route it
will take:

| Configured | Auto does | Path |
|---|---|---|
| Nothing (or the account list can't be read) | Local `generate()` | as 1.1 step 4 |
| A drawing entry only | `reimagine()`: the **Send to AI** dialog, one template drawing | `window_ai.cpp:255-273`, dialog `373-453` |
| A planner only ("Plans and reviews with" set to an entry with a reasoning model) | **Arrange for me** (plan, then Offcut arranges locally) | `window_ai.cpp:1253-1255` |
| Planner and drawer | **Auto with AI** loop | `window_ai.cpp:1256-1258` |

AI loop sequence: `auto_with_ai` → "Preparing Auto…" job → **consent** dialog
(skipped if "Don't ask again" was ticked, `window_ai.cpp:1301-1305`) → **Start**
→ progress in the guidance bar with timer and **Show plan** (`window.cpp:1360-1370`)
→ end: the review bar for the best round. The stage is set to **Colours**, not
Sheets (`auto_loop.cpp:357-358`). Plan only ends by opening the Plan dialog
(`window_ai.cpp:1562-1563`). Failures show a warning box (`window_ai.cpp:1564-1565`).

Other AI entry points: the **Auto ▾** menu (Local only, Plan only…, Arrange for
me…, Options…), the **AI** menu (Reimagine as shadowbox…, Refine with AI…,
Fix with AI…, Cancel AI request, Use my own AI app ▸, AI providers…), the
Versions strip (⋯ menu, ✦ Refine…), the review bar (Use this, Try again,
chips, Review…, Send, Show plan, Discard, or Continue/Stop under "Ask after
each round"), and the Plan dialog (Re-run from plan).

### 1.3 Prerequisite: AI providers

Settings (toolbar ⚙, Ctrl+,, AI ▸ AI providers…, or "Open Settings" from the
"No AI provider yet" dialog, `window_ai.cpp:206-246`) → **AI providers**
sidebar page (`settings.cpp:154-164`) → Add provider → set the two roles
"Draws with" / "Plans and reviews with" (`ai_providers_page.cpp:1067-1089`).
The full loop needs an entry with a **reasoning model**. For key-based entries
that is a free-text combo with no suggestions (`ai_providers_page.cpp:386`); only
a ChatGPT sign-in fills one in by itself (`ai_providers_page.cpp:728`).

### 1.4 Housekeeping

Open (Ctrl+O, `window.cpp:1724-1744`; it replaces the first untouched tab,
`874-878`), Save (Ctrl+S; there is no Save As, F13), document tabs (new, close,
reorder, detach, context menu, `628-652`, `682-715`), Undo/Redo
(`1053-1077`), close with a save prompt (`1793-1852`).

---

## 2. Control inventory by step

"Always" means the control is present in every stage. Enabled-state rules are
from `editor_window::refresh` (`window.cpp:929-944`) unless stated otherwise.

### 2.0 Window chrome (every step)

**Document tabs** (`window.cpp:628-652`)

| Control | Shown as | Does | Enabled / visible |
|---|---|---|---|
| Tab | Project name, " *" when dirty; tooltip is the path or "Unsaved project" (`925-927`) | Selects the project; cancels a crop (`635`) | Always |
| New tab (toolkit's + on the tab bar; whether it is drawn isn't visible from Offcut code) | – | Empty project with default options: 200×200 mm Custom, no dialog (`631`) | Always |
| Close box | – | `close_tab`: asks to save if dirty (`1833-1845`) | Always |
| Drag a tab | – | Reorder (`640-649`), detach to a new window (`650`), receive from another window (`651`) | Always |
| Tab right-click | **Save** · **Move to new window** · ─ · **Close** (Ctrl+W) · **Close others** (`682-715`) | As named | Save: not busy. Move/Close others: more than one tab |

**Main toolbar** (`window.cpp:177-206`). Each `tool_button`'s label is its
accessible name and is "shown beside/under the icon only if the toolkit does"
(`rapport layout.h:190`). Whether Win32 shows text can't be told from Offcut, so
these may be icon-only with the label as tooltip.

| Control | Label / tooltip | Does | Enabled |
|---|---|---|---|
| New | "New project from images… (Ctrl+N)" | `choose_images(true)`: file picker, then the New project dialog | Always (also while busy) |
| Open | "Open project… (Ctrl+O)" | `.offcut` picker | Always |
| Save | "Save project (Ctrl+S)" | Save; asks for a path the first time | Not busy |
| Undo | "Undo <label> (Ctrl+Z)" (`943`) | Undo, then flashes "Undid X." (`1062`) | Not busy and can undo |
| Redo | "Redo <label> (Ctrl+Y)" | Redo | Not busy and can redo |
| Stage switch (painted canvas, 330 px) | "1 Arrange", "2 Colours", "3 Sheets" with ✓ / • marks (`window_canvas.cpp:214-256`); one tooltip: "Stages: Arrange (Ctrl+1), Colours (Ctrl+2), Sheets (Ctrl+3). Any stage opens at any time." | Left-click sets the stage (`258-272`). Not focusable or keyboard-reachable (`186`) | Always |
| Add images | "Add images… (Ctrl+I)" | `choose_images(false)`: adds to the current project with no setup | Not busy |
| Auto | "Auto: make sheets from the composition (Ctrl+G)" | `auto_button()`: the route table in 1.2 | Not busy and there are images |
| Auto ▾ (empty-label menu button) | "Auto: Local only, Plan only, Arrange for me, Options" | Menu, see 2.7 | Not busy and there are images |
| AI ▾ | "AI" with icon; "AI: Reimagine as shadowbox, and your own AI app's prompt, request and import" | Menu, see 2.7 | Not busy, or an AI job is running |
| Export | "Export… (Ctrl+E)" | Export dialog | Not busy and there are sheets |
| Settings | "Settings (Ctrl+,)" | Settings at **General** (Appearance only) | Always |

**Window-level gestures**

| Gesture | Does | Ref |
|---|---|---|
| Drop files | Empty project: becomes a project from the first image's defaults, no dialog. Otherwise: added. Ignored while busy | `window.cpp:663-680` |
| Close window | Asks for each dirty project. A busy project blocks with "Wait for the current operation to finish…" and no Cancel offer | `1793-1852` |

**Global shortcuts** (`window_canvas.cpp:577-646`; they work with any focus
except an editable text field's own editing chords, `rapport widgets.h:1559-1577`)

| Keys | Action | Advertised? |
|---|---|---|
| Ctrl+N / O / S | New from images, Open, Save | Tooltips |
| Ctrl+Shift+S | **Save** (Shift is ignored: there is no Save As) | No |
| Ctrl+W | Close tab | Tab menu |
| Ctrl+T | New empty tab | **Nowhere** |
| Ctrl+I | Add images | Tooltips |
| Ctrl+G | `auto_button()` (routes by configuration) | Tooltips. Also claimed by the local Auto button (F4) |
| Ctrl+E | Export dialog, or flash "Nothing to export yet…" | Tooltip |
| Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y | Undo, redo, redo | Tooltips (not Ctrl+Shift+Z) |
| Ctrl+1/2/3 | Stage | Stage tooltip |
| Ctrl+] / Ctrl+[ | Forward/back for the selected image, in **any** stage (no stage check) | Panel tooltips, context menu |
| Ctrl+= / + / − / 0 | Zoom in, out, fit | Zoom tooltips |
| Ctrl+, | Settings ▸ General | Tooltip |

### 2.1 Step 0: launch / empty project

| Control | Shown as | Does |
|---|---|---|
| Canvas text | "Drop a picture here" / "Or choose Add images (Ctrl+I), or Open project (Ctrl+O). Offcut makes it into stacked card sheets." (`window_canvas.cpp:124-127`) | Static. It doesn't mention New (Ctrl+N), the only route with the frame dialog |
| Guidance | "● Add an image to start: drop one here, or choose Add images (Ctrl+I)." + **Add images…** (`guidance.cpp:12`, `window.cpp:1376-1379`) | `choose_images(false)`: the 200×200 mm route (F5) |
| Bottom-right | summary "200 × 200 mm" (`window.cpp:985`), zoom −, "Fit", +, fit (`572-575`) | Zoom on an empty canvas |
| Right panel | "ARTWORK — front to back" (empty list); buttons Add, Remove, Forward, Backward, **Flatten** (`336-344`) | Remove/Forward/Backward do nothing with no selection. Flatten raises the error box "Add images first." (`1592-1593`, via `app.cpp:176-177`) |
| Properties | "PROPERTIES — Shadowbox": the full Shadowbox form (2.3) | Editable before any image |
| Tool row | Move (V) checked, Crop (C), "Snap to opening" ☑; **Touch bottom · Fit · Reset** visible but disabled (`1003-1004`) | No explanation why they're disabled |
| Toolbar | Auto, Auto ▾, Export disabled | No explanation why |

### 2.2 Step 1: New project dialog (`window.cpp:54-138`)

Opened only by New / Ctrl+N or by command-line paths, after a file is picked.
The first image is read to choose the defaults (`1472-1473`).

| Control | Range / default | Does |
|---|---|---|
| Intro text | "Choose the outside size of your picture frame, including its border." | – |
| Frame size drop-down | 4×6", 5×7", 8×10", 11×14", 8×8", 12×12", A5, A4, A3, Custom (`project.cpp:70-76`); default **8 × 10"** (`transform.cpp:107`) | Sets W/H (`63`) |
| Portrait / Landscape toggles | Default from the image; a **square** image gets Landscape (`transform.cpp:107`, `width >= height`) | Swaps W/H |
| Width (mm), Height (mm) | 30–1000, step 1, 1 decimal | Typing switches the preset to Custom (`75-85`) |
| Border (mm) | 2–100, step 0.5, default 10 | Applied on OK to all four sides (`125-126`) |
| Placement note (static) | "Images start touching the bottom of the opening…" or "…fitted inside the opening…", from subject detection (`107-110`, `transform.cpp:108-109`) | Information only: it can't be changed here |
| **Create project** / Cancel | – | OK validates; on failure, an error box with the validator's text (`127-133`). Cancel: nothing happens and nothing is said |

Not in the dialog: sheet count, placement choice, separate borders, project
name (taken from the file stem, `window.cpp:1497-1501`).

### 2.3 Step 2: Arrange

**Tool row** (`window.cpp:209-250`, `sync_tool_row` `993-1036`)

| Control | Label / tooltip | Does | Visible / enabled |
|---|---|---|---|
| Move | "Move (V): drag to move, corners scale, the handle above rotates" | Move tool; ends a crop and applies it (`857-858`) | Arrange only |
| Crop | "Crop (C, or double-click an image): drag the edges, Enter applies, Esc cancels" | Starts a crop; with no selection, flashes "Select an image to crop." and stays on Move (`851-856`, `1301-1305`) | Arrange only |
| Snap to opening ☑ | Tooltip "Edges snap to the opening within 3 mm. Hold Alt to place freely." | Snaps move and scale (`window_canvas.cpp:446`) | Move tool |
| Crop hint | "Drag an edge to trim the image. Enter applies; Esc cancels." | – | While cropping |
| **Touch bottom** | "Sink the subject into the bottom border by Min. width, so it is supported" | `touch(bottom)` | Visible in Arrange; enabled with a selection |
| **Fit** | "Fit the image inside the opening" | `fit_to_opening` | Same |
| **Reset** | "Place the image afresh, as when it was added" | Re-place with the *current* New images placement (`162-172`) | Same |
| Apply / Cancel | "Apply the crop (Enter)" / "Leave the crop as it was (Esc)" | – | While cropping |

**Canvas** (`window_canvas.cpp:300-560`). Editing only when stage = Arrange,
view = original and not busy (`305`).

| Gesture | Does |
|---|---|
| Click an image | Selects it (`408-411`) |
| Drag an image | Move. Snaps to the opening edges within 3 mm unless Alt is held or Snap is off; magenta guides (`451-462`) |
| Drag a corner handle | Uniform scale about the opposite corner, snapping edges when unrotated (`464-491`) |
| Drag the round handle above | Rotate; **Shift** snaps to 15° (`493-501`, not advertised) |
| Double-click an image | Crop (`412-415`) |
| While cropping: drag an edge | Trim (`503-528`). Click away from the edges applies (`392-396`). Enter applies, Esc cancels (`653-655`, `670-674`) |
| Click empty canvas | **Deselects** and starts a pan (`422-426`). This is the only pointer way to reach the Shadowbox properties (F7) |
| Middle-drag, Space+drag | Pan (`377-381`, `567-574`; not advertised except in design §4) |
| Wheel | Zoom about the pointer (`window.cpp:257-262`) |
| Arrows / Shift+arrows (canvas focused) | Nudge 1 / 10 mm (`680-693`; not advertised) |
| Delete (canvas or list focused) | Remove the image (`675-679`) |
| Esc | Cancel crop › undo a half-done drag › deselect (`653-669`) |
| V, C | Tools; outside Arrange they flash "Move/Crop works in Arrange (Ctrl+1)." (`707-722`). Lower-case codepoints only |

Every finished drag is one undo step (`542-547`). Nudges and field edits merge
by key (`691`, `1295`).

**Right panel, list "ARTWORK — front to back"** (`window.cpp:269-316`, model `window_parts.cpp:194-264`)

| Control | Does | Notes |
|---|---|---|
| Row: tick · thumbnail · name · "W × H mm" (or "⚑ to review · …", or "hidden") | Click selects. The tick shows or hides the image, one undo step (`window_parts.cpp:252-260`) | Hidden images are left out of everything |
| Drag a row | Reorder (occlusion) (`window.cpp:296-315`) | Refused while busy |
| Right-click | **Crop** (C) · **Fit to frame** · **Place ▸** Fit whole image / Fill opening / Touch edges (as in Shadowbox) · **Touch ▸** bottom/left/right/top · ─ · **Bring forward** (Ctrl+]) · **Send backward** (Ctrl+[) · **Hide/Show** · **Remove** (Delete) (`752-811`) | Crop from another stage switches to Arrange (`1306-1307`) |
| Panel buttons | Add images (Ctrl+I) · Remove image (Delete) · Bring forward (Ctrl+]) · Send backward (Ctrl+[) · spacer · **Flatten** ("Merge the visible images into one image") (`336-342`) | Visible in Arrange **and Colours**. Flatten **deletes hidden images** (`1607`) with no confirmation (undoable) |

**Properties, nothing selected: "PROPERTIES — Shadowbox"** (`window.cpp:352-427`)

| Control | Range / default (`project.h:148-158`) | Tooltip | Effect |
|---|---|---|---|
| Name | entry, placeholder "Untitled" | – | Tab and title; undo merges by key |
| Frame size + Portrait/Landscape | presets as in the dialog | – | Marks sheets stale |
| Width (mm), Height (mm) | 30–1000; 200×200 for a project made without the dialog | – | Switches the preset to Custom (`1092-1096`) |
| Same border on all sides ☑ | default on | – | Swaps the Border field for Top/Bottom/Left/Right (`961-963`) |
| Border (mm) / Top, Bottom, Left, Right (mm) | 2–100, step 0.5, default 10 | – | – |
| **Sheets** | 2–12, default 7 | "Sheets of card, front to back, including the backing" | **Ignored for AI results**: the palette size wins (`transform.cpp:1375-1376`) |
| **Smoothing** | 0–6, default 2 | **none** | – |
| Spacer gap (mm) | 0–50, step 0.5, default 5 | "Foam spacer thickness; sets hidden overlap for a 45° view" | – |
| Min. width (mm) | 0.5–10, step 0.5, default 2 | "How far Touch sinks a subject into the border, and the narrowest feature requested from AI" | – |
| New images | Fit whole image / Fill opening / Touch edges; default Fit, or Touch edges when a subject was detected at creation | "Where an image starts when it is added; Place in its menu applies it again" | **Marks the sheets stale** though it changes nothing already placed (F19) |
| ☑ Bottom ☐ Top ☐ Left ☐ Right | default Bottom; enabled only with Touch edges (`968-972`) | **No label and no tooltip** (`401-406`) | Which edges "Touch edges" uses |
| Remove floating pieces ☑ | default **on** | "Card that doesn't reach the frame can't hold itself up. Off: it stays, marked red in Sheets." | Deletes the pieces and reports nothing (F1). **Ignored for AI results** (`transform.cpp:1366-1367`) |
| AI style | 3-line text | Note: "Optional, e.g. “bold folk-art shapes”. Sent with every AI request…" | Undoable, doesn't mark stale |

**Properties, image selected: "PROPERTIES — <name>"** (`window.cpp:428-525`)

| Control | Range | Does | Visible |
|---|---|---|---|
| Name | entry | Renames | Always |
| VERSIONS header · **⋯** menu · **✦ Refine…** | – | See 2.7 | Only when the image has AI versions and stage ≠ Sheets (`window_ai.cpp:940-943`) |
| Versions strip (painted, scrolls horizontally) + legend "Click a version to use it. ✓ current · ⚑ to review · ●issues · ▲ more issues…" | – | Left-click makes a version current (a job, undoable). Right-click only flashes a hint (`window_ai.cpp:1077-1083`) | Same |
| X, Y (mm) | −2000…2000 | Top-left of the unrotated image | Hidden for an AI illustration (`window_ai.cpp:941`) |
| W, H (mm) | 1…4000 | Uniform scale about the top-left | Same |
| Rotation (°) | −180…180 | – | Same |
| Touch bottom / left / right / top | Tooltip "Move the image so its subject overlaps this edge of the opening by Min. width, for support" (differs from the tool row's Touch bottom tooltip) | – | Same |
| **Fit to frame** · **Reset** | "Fit the image inside the opening" (it fits the *opening*, not the frame) | – | Same |
| "Crop (source pixels)": Left, Top, Width, Height | 0–2048 / 1–2048 | Pixels of the **downscaled** image: imports are scaled to 1024 px (`image_io.cpp:24`) without notice | Same |
| Info line | "<type> · W × H px · showing version n · x px/mm. X and Y are the top-left…" (`1243-1245`) | – | Always |
| Notes for AI | 3-line text, "About this item, e.g. “Mochi, a tabby; keep the white bib”…" | – | Always |

### 2.4 Step 3: Colours

| Element | State | Ref |
|---|---|---|
| Tool row | Move/Crop hidden. Text "Colour tools come next. For now, Auto reduces the composition to sheets." plus an **Auto** button, tooltip "Make the sheets again from the composition (Ctrl+G)", which runs local `generate()` | `window.cpp:225`, `244-248`, `1006-1007` |
| Canvas, no sheets | The composition dimmed: "Not reduced yet" / "Auto (Ctrl+G) reduces the composition to sheet colours." Click drags pan | `window_canvas.cpp:134-139`, `384-388` |
| Canvas, with sheets | The **Assembled** sheets, the same as in Sheets but **without** red floating pieces (`.floating = step == sheets`, `window_canvas.cpp:96`) and without the view switch (`window.cpp:1008`) | – |
| Right panel | The **Artwork** list and panel buttons, as in Arrange | `1033-1035` |
| Properties | Image page if an image is selected (placement fields editable, canvas not), else Shadowbox | `1013-1017` |
| Keys | Delete does nothing (the Remove button still works); V/C flash; arrows do nothing | `window_canvas.cpp:676`, `686` |

Auto with AI **ends here** (`auto_loop.cpp:357`).

### 2.5 Step 4: making sheets

| Route | Calls | Lands in |
|---|---|---|
| Toolbar Auto, Ctrl+G | `auto_button()`: depends on Settings | Local: Sheets. AI loop: Colours. Template draw: Send dialog, then review |
| Auto ▾ ▸ Auto | `auto_button()` | as above |
| Auto ▾ ▸ Local only | `generate()` | Sheets |
| Guidance **Auto** ("Arrange your images, then Auto makes the sheets (Ctrl+G).", or "Design changed: make the sheets again before exporting.") | `generate()` | Sheets |
| Tool-row **Auto** (Colours, Sheets) | `generate()` | Sheets |
| AI ▸ Use my own AI app ▸ Import flat illustration… | `apply_illustration`, `r.step = sheets` (`window.cpp:1419-1443`) | Sheets |
| AI ▸ Use my own AI app ▸ Import sheet images… | Masks replace the sheets (`1518-1530`) | Sheets |

The result text built in `generate()` ("Made 7 sheets. 3 had nothing reaching
the frame…", `1572-1578`) is **never shown** (F2).

### 2.6 Step 5: Sheets

| Element | Shown as | Does | Ref |
|---|---|---|---|
| Tool row | "Select a sheet to highlight it in the stack. Floating pieces show in red." + **Auto** (local) | – | `226`, `244-248` |
| List "SHEETS — front to back" | tick · thumbnail · "Sheet n · front/backing" · red issue ("frame only", "n floating") | Click selects and highlights it in Assembled. The tick hides it from the preview only, every sheet is still exported, and the tick is undoable but doesn't mark stale (`window_parts.cpp:319-328`). No context menu, no reorder, no panel buttons (`window.cpp:1035`) | `317-332` |
| Properties "Sheet n" | "Sheet i of n, the front. Shown in the stack. Every piece reaches the frame.\nDesign Space size: W × H mm." + "Ticks choose what the Assembled view stacks; every sheet is exported." | Read-only. The Shadowbox knobs are unreachable while a sheet is selected, and one always is after Auto (`selected_cut = 0`, `1561`) | `1018-1030`, `526-530` |
| Bottom bar | **Assembled** "(0)" · **Single sheet** "(1–9, Page Up/Down)" toggles | Views | `561-570` |
| Keys | 0 assembled; 1–9 single sheet n (sheets 10–12 only by Page Up/Down); PgUp/PgDn step and switch to Single | – | `window_canvas.cpp:694-700`, `723-733` |
| Canvas | Click drags pan; no picking a sheet or piece on the canvas | – | `384-388` |
| Guidance | Stale › "Sheet n has nothing reaching the frame: Touch bottom on the subject, then Auto again." (no action button) › "Sheet n has k floating pieces…" (button **Show sheets** only outside Sheets) › "Ready to export." + **Export…** | – | `guidance.cpp:19-31` |

There is no fix action anywhere for floating pieces or empty sheets (design §6
Push back / Fix all are not built). The only levers are the Shadowbox knobs,
which a selected sheet hides, and AI.

### 2.7 AI controls

**Auto ▾ menu** (`window_ai.cpp:1220-1228`). Items run after the menu closes.

| Item | Does | Enabled |
|---|---|---|
| **Auto** (Ctrl+G) | `auto_button()` | Not busy and there are images |
| **Local only** | `generate()` | same |
| **Plan only…** | `auto_with_ai(plan_only)` | same **and** a planner is configured. When disabled, nothing says why. The explanatory flash (`1279`) can't be reached from the menu |
| **Arrange for me…** | `auto_with_ai(good, arrange)` | same |
| ─ | | |
| **Options… (<Until>, n rounds)** | Auto options dialog | Not busy |

**Auto options dialog** (`window_ai.cpp:1653-1699`): Until [Auto until good |
Ask after each round] · Rounds 1–5 (default 3, `project.h:204`) · Your
instructions (combo, last ten) · note naming the two Settings roles · OK/Cancel.
It sets the project dirty, isn't undoable, and can't revoke "Don't ask again".

**Consent dialog "Auto with AI / Plan with AI / Arrange for me with AI — Offcut"** (`window_ai.cpp:1344-1396`)

| Control | Notes |
|---|---|
| Plans and reviews: "<entry> · <reasoning model> · <host>" + "sees: …" | Read-only |
| Draws: entry · model · host, or "Nothing draws: Offcut arranges the picture itself" | Read-only |
| Thumbnails + "n images, k KB / exactly what is uploaded" | – |
| Your instructions (combo) | Tooltip "This run only…" |
| Until [Auto until good / Ask after each round / Plan only] · Rounds 1–5 | **Disabled for Arrange for me** with no tooltip (`1384`, `1387`) |
| Ceiling line, e.g. "Up to 3 drawings, 7 reasoning calls, about 1–4 min." (`auto_loop.cpp:510-521`) | Updates live |
| ☐ Don't ask again for this project and these providers | Stored in the project (`1443`). No UI clears it (F11) |
| **Start** / Cancel | Cancel flashes "Nothing was sent." |

**AI menu** (`window.cpp:716-751`)

| Item | Does | Enabled |
|---|---|---|
| **Reimagine as shadowbox…** | No providers: the "No AI provider yet" dialog with **Open Settings**. Otherwise the Send dialog | Ready, has images, Windows |
| **Refine with AI…** | Send dialog (refine) on the current version | Selected image has versions |
| **Fix with AI…** | Send dialog (fix_support): a template, not the director critique design §6 describes | Selected image's version ≠ 0 |
| Cancel AI request | Sets the cancel flag | An AI job is running |
| Use my own AI app ▸ **Copy AI prompt** · **Export AI request…** · **Import flat illustration…** · **Import sheet images…** | Clipboard + flash / folder `offcut-ai-request` / import into Sheets | Ready (even with no images; Export AI request then fails, `export.cpp:220-221`) |
| **AI providers…** | Settings ▸ AI providers | Always |

**Send to AI dialog** (`window_ai.cpp:373-453`): "Draws" drop-down (entries,
default first) · "Sends to" host · model · size · "Sees" · "Plans and reviews:
No reasoning model: Offcut sends a template prompt…" (**static, even when a
planner is configured**, `381`) · thumbnails · Your instructions · Until
["Review each drawing"] and Rounds, **always disabled** (`422-428`) · ▸ Full
prompt (read-only text, Copy) · "Nothing is sent until Send…" · **Send** /
Cancel.

**Review bar** (replaces the whole guidance bar, zoom and view switch
included; `window.cpp:581-622`, logic `window_ai.cpp:581-640`). It shows while
the **selected** image's current version is pending, or a follow-up is running.

| Control | Tooltip | Does |
|---|---|---|
| Status, e.g. "Result 3 · 2 issues · 48 s" / "Auto · best of 3 · …" | – | – |
| Question / explanation / "Pending: …" | Pending instruction in the tooltip | – |
| ✓ Use this | "Keep this version as the item's current one" | Marks it used. It is already current, so nothing visible changes except the bar giving way (`764-779`) |
| ↻ Try again | "The same prompt again…" | Follow-up through the template path |
| Support ▾ · Likeness ▾ · Detail ▾ · Colours ▾ | – | Checkable chips (`data/prompts/review-chips.txt`). "Use…" and "Lost a feature…" ask for a word in a small dialog (`641-691`) |
| ✎ Review… | "Write a review…" | Modeless dialog with text, a **Mark** button that is always disabled ("…comes with the next phase", `831`), Send |
| Send | "Send the chosen answers as one refinement" | Shown when chips are chosen. Goes through the director if the version came from an Auto run (`1595-1652`), else the template |
| Show plan | "The plan, prompt and record behind this result" | The Plan dialog, or the record dialog when there is no plan |
| ✕ Discard | "Remove this result; the version before it is current again" | A job; undoable |
| ▶ Continue · ■ Stop · Show plan | "Ask after each round" | Next round / best round |
| Cancel | – | While a follow-up runs |

**Versions ⋯ menu** (`window_ai.cpp:1090-1137`): "Version n" (header) · Show
plan and prompt · Refine… · Try again (if the version isn't current: flash
"Click the version first, then Try again.") · Discard.

**Plan dialog** (modeless, `window_ai.cpp:1959-2045`): summary · Sheets table
(read-only) · Features list · "Selected feature" [Own sheet | Hole | Merged
with a neighbour] on sheet [▾] · Scene directions (editable) · avoid/risks
(read-only) · status · **Copy** · **Prompt and record…** · **Re-run from plan**
· **Close**. Edits are lost on Close without a warning.

### 2.8 Step 6: Export (`window.cpp:1643-1723`)

| Control | Shown as | Does |
|---|---|---|
| Entry | Toolbar Export (disabled until there are sheets), Ctrl+E (with no sheets: flash), guidance **Export…** (only when there are no issues) | – |
| Preflight group | "• The design changed after the sheets were made: Auto makes them again. **Export uses the sheets as they are.**" / "• n floating pieces would fall out…" / "No problems found." | Text |
| Cut list | "01.svg  Sheet 1 (front) · 2 floating  W × H mm", selectable | Text |
| Note | "Writes numbered SVG sheets, black-on-white PNG masks, a preview and ASSEMBLY.txt into a new folder." | – |
| OK | **"Export SVGs…"**, or when stale **"Make sheets, then export"** | Not stale: folder picker → job "Tracing SVG contours…". Stale: `generate()` **only**, and the dialog is gone (F3) |
| Folder picker | "Choose a folder for numbered SVG sheets" | Writes `offcut-layers`, `offcut-layers-2`, … under it. `last_export_parent_` is stored but never used as the start folder (`1715`) |
| After | – | `r.activity = "Exported to <folder>"` is **never displayed** (F2) |

There are no export options (design §9: one SVG vs many, only changed sheets,
mat size).

### 2.9 Settings (`settings.cpp:130-197`, `ai_providers_page.cpp:958-1198`)

Sidebar tabs **General** (Appearance: Follow system / Light / Dark, previewed
live, kept on OK) and **AI providers**; **OK** / **Cancel** at the bottom.

AI providers page:

| Group / control | Notes |
|---|---|
| Configured list: Name · Provider · Can · Model · Status (checks every entry when the page opens) | Double-click = rename; right-click: Rename · Duplicate · ─ · Draw with this · Plan and review with this · ─ · Remove… (`916-932`) |
| Name (placeholder "How the list and **Generate with AI** show it") · Duplicate · Remove | Saves immediately |
| Model (drop-down, or a combo for compatible servers) | Saves immediately |
| Reasoning model (combo) | **No suggestions for key entries** (`386`). Typed text saves on every change (`944-953`) |
| Draws with ▾ (tooltip "…Auto and **Generate with AI** draw with") · Plans and reviews with ▾ (first item "Nothing: Auto uses template prompts") | Disabled when there is ≤ 1 choice |
| Roles note, e.g. "Auto plans and reviews with A, and draws with B." (`352-362`) | The only place in the app that says what Auto will do |
| Add provider: Provider ▾ (OpenAI · OpenAI (Sign in with ChatGPT) · Pollinations · Local OpenAI-compatible server · Custom OpenAI-compatible, `ai_provider.cpp:114-147`) · Server URL · API key (password) + hint + "Make a key on …" link · or **Sign in with ChatGPT…** / Stop · Name (placeholder "…Generate with AI…") · **Add** / Stop · status · OpenAI verification link | Add is enabled once a key is typed |
| Footer | "…Images are uploaded only when you choose **Generate with AI** and confirm." | There is no "Generate with AI" command, and with "Don't ask again" there is no confirmation |

Every provider change is written to disk as it is made (`save()` at `605`, `849`,
`862`, `881`, `910`, `940`, `950`, `837`). **Cancel doesn't undo them**; only
Appearance reverts (`settings.cpp:179-180`).

---

## 3. Findings

### Blockers

**F1. Floating card is deleted by default and reported as "Every piece reaches the frame."** (blocker)
Evidence: "Remove floating pieces" defaults on (`project.h:150`,
`window.cpp:407`). `make_sheets` → `simplified` removes every unsupported
component when `o.connect` is set (`transform.cpp:162-165`) and returns them in
`sheet_result.removed`. `generate()` keeps only `.layers` (`window.cpp:1560`)
and then writes "Every piece reaches the frame." (`1578`).
Why it matters: an eye, a sun or a lettering counter vanishes from the cut, and
the only message (which isn't shown anyway, F2) says all is well. This breaks
design §1, "Offcut never deletes material silently".
Fix: default `connect` to off for local Auto, so floating pieces show red in
Sheets as they already do for AI results. If removal stays as an option, report
"Removed n floating pieces (sheet k: …)" in the guidance bar with Undo, and list
them in the export preflight.

**F2. Job results are never shown: export location, "Made n sheets…", "Project opened."** (blocker)
Evidence: every job writes its outcome to `project::activity` (`window.cpp:1544`,
`1572-1578`, `1614`, `1720`, `1741`; `window_ai.cpp:810`, `931`, `1550`).
`guidance_for` shows `activity` only while busy (`guidance.cpp:9-10`), and once
the job ends `sync_guidance` shows the next-step text instead
(`window.cpp:1373-1394`). Only Auto's cancelled and arranged outcomes are
flashed (`window_ai.cpp:1566-1567`).
Why it matters: after Export the user isn't told that their files went into a
**new subfolder** `offcut-layers-n` (`export.cpp:192`), so the result can look
missing. "3 had nothing reaching the frame" warnings vanish the same way.
Fix: in `application::task`'s completion, `flash(p->activity)` on success.
After export, show "Exported 7 sheets to …\offcut-layers-2" with an **Open
folder** action in the guidance bar.

**F3. The stale Export button says "Make sheets, then export" but doesn't export; the preflight text is false.** (blocker)
Evidence: the preflight says "Export uses the sheets as they are." (`window.cpp:1656`).
The OK button is "Make sheets, then export" (`1684`), but on OK it calls only
`generate()` (`1694-1695`). `export_layers` would refuse stale sheets anyway
("The design has changed. Generate or import layers again…", `export.cpp:190-191`).
Why it matters: the user clicks Export, sheets are remade, nothing is written,
and the dialog is gone. It's a loop with no feedback (F2).
Fix: chain the export in `generate`'s finished callback (`app_.task(..., finished)`).
Or follow design §9: offer **Export anyway** (lift the stale throw) and
**Make sheets first**. Rewrite the preflight line to say what each does.

**F4. Three controls called "Auto" do different things, and one tooltip names a shortcut that does something else.** (blocker for anyone with AI set up; confusing otherwise)
Evidence: the toolbar Auto and Ctrl+G → `auto_button()`, which routes to the AI
loop, a template drawing, Arrange for me or local (`window_ai.cpp:1230-1260`).
The guidance **Auto** → `generate()` (`window.cpp:1380-1383`). The tool-row
**Auto** in Colours/Sheets → `generate()`, with tooltip "…(Ctrl+G)" (`245`).
Canvas and flash texts all say "Auto (Ctrl+G)" (`window_canvas.cpp:126`, `138`;
`window.cpp:1650`). The Auto ▾ menu also lists both "Auto" and "Local only".
Why it matters: a user who set up providers clicks the guidance bar's
prominent **Auto** and silently gets local sheets. A user without providers
never learns that Auto could be AI. Re-running from the tool row after an AI
result runs the local splitter, not the loop.
Fix: give every "Auto" button `auto_button()`. Call the local action
**Make sheets (local)** everywhere it's meant (tool row, stale guidance,
preflight). Make the toolbar tooltip state the route, as design §10 specifies:
"Auto: AI plans with A and draws with B (Ctrl+G)" / "Auto: on this computer
(Ctrl+G)".

### Confusing

**F5. Three ways to start a project give three different frames, and the advertised one skips setup.** (confusing, high)
Evidence: Ctrl+N/New → dialog, 8×10" oriented to the image, placement detected
(`window.cpp:1472-1485`). Drop on an empty project → the same defaults, no
dialog (`674`). **Add images** (guidance button, empty-canvas text, toolbar +,
panel +, Ctrl+I) into the empty project → `import_paths` with no `setup`
(`1463-1466`): 200×200 mm "Custom", Fit placement, no subject detection
(`project.h:148-157`). The tab-bar new tab does the same (`631`). The empty
canvas recommends Add images and Open, but not New (`window_canvas.cpp:125`).
Why it matters: the route the UI promotes produces a square 20 cm frame unlike
any preset, and the frame size is then only reachable by deselecting to reveal
the Shadowbox properties (F7).
Fix: when the target project is empty, run Add images like a drop
(`new_project_options` from the first image). Either show the New project
dialog for every first import, or show none and put a one-line "Frame: 8×10 in
landscape · Change…" in the guidance bar after the first import. Mention
Ctrl+N in the empty state.

**F6. The AI loop is undiscoverable, and its setup uses names the app doesn't have.** (confusing, high)
Evidence: nothing in the main window says AI is available or set up: the Auto
tooltip is static (`window.cpp:196`). Plan only… and Arrange for me… are greyed
out with no reason (`window_ai.cpp:1223-1224`). The only explanatory flash is
unreachable from the menu (`1279`). Design §10's "…or set up AI" guidance line
isn't built. On the providers page, a key entry's **Reasoning model** combo has
no suggestions (`ai_providers_page.cpp:386`), so an OpenAI-key user must already
know a model id to get the loop. The page refers to "Generate with AI" four
times (`1014`, `1070`, `1167`, `1187`), a command that doesn't exist (the app
says Auto / Reimagine). The "No AI provider yet" dialog is titled "Send to AI —
Offcut" (`226`), another name that doesn't appear in any menu.
Fix: per-route Auto tooltip (F4). Disabled menu items keep their label but add
the reason ("Plan only… — needs a planner (Settings ▸ AI providers)") or open
Settings. After a local Auto with no providers, add the guidance "…or set up AI
for better results" once per project. Fill the reasoning-model combo from the
listed chat models for OpenAI/Pollinations entries. Replace "Generate with AI"
with "Auto".

**F7. The sheet-making knobs (Sheets, Smoothing, Remove floating) hide whenever anything is selected, and AI results ignore two of them.** (confusing, high)
Evidence: Properties shows the image page whenever an image is selected outside
Sheets, and the sheet page whenever a sheet is selected in Sheets
(`window.cpp:1012-1031`). Adding images selects the last one (`1540`). Making
sheets selects sheet 1 (`1561`). The Shadowbox page is reachable only by
clicking empty canvas in Arrange or pressing Esc (`window_canvas.cpp:422-426`,
`665-666`), neither of which is advertised. For an AI illustration,
`make_sheets` overrides **Sheets** with the palette size and forces **Remove
floating pieces** off (`transform.cpp:1363-1377`), with no indication in the UI.
Frame, sheet-count, placement-defaults and AI-style knobs all share one page
called "Shadowbox".
Why it matters: the most likely next move after seeing the sheets ("fewer
sheets", "smoother") has no visible control in Sheets. After an AI run, the
visible controls do nothing.
Fix: show a **Sheets** section (count, smoothing, floating) in the Sheets stage
whatever is selected, or a pinned "Shadowbox" row at the top of the list that
selects the document. Disable those fields for AI results with "Set by the AI
plan (n colours)". Move "New images" and the edge checks into Arrange's image
section.

**F8. The Colours stage is a placeholder that Auto lands in.** (confusing)
Evidence: the tool row reads "Colour tools come next…" (`window.cpp:225`). With
sheets, the canvas shows the Assembled stack without floating marks or a view
switch (`window_canvas.cpp:96`, `window.cpp:1008`). Auto with AI finishes with
`p.step = work_step::colours` (`auto_loop.cpp:357`), while local Auto and the
imports finish in Sheets (`window.cpp:1565`, `1439`, `1528`). The stage switch
gives Colours a ✓ as soon as sheets exist (`window_canvas.cpp:224`).
Why it matters: after the AI run the user is told this stage's tools don't
exist yet, the floating pieces the review mentions aren't drawn, and the view
controls are missing. The three-step switch suggests a step that has nothing
to do.
Fix: until Colours has tools, finish Auto in Sheets and either hide Colours or
label it "2 Colours (soon)". Or make Colours an honest view of the reduced
flat colours with the floating overlay on.

**F9. The review bar depends on the selection and takes the bottom bar's tools with it.** (confusing)
Evidence: it shows only while `selected_item()`'s current version is pending
(`window_ai.cpp:586-591`). Clicking empty canvas or another image hides it, and
"⚑ to review" survives only in the list row (`window_parts.cpp:219`). While it
shows, the guidance stack's zoom −/+/Fit, the Assembled/Single switch and the
guidance action (e.g. Export…) are gone (`window.cpp:548-624`, one `stack`).
It has up to 10 buttons (`585-602`). "✓ Use this" changes nothing visible,
because the version is already current (`764-779`), but it's needed to get the
guidance bar back.
Fix: keep zoom and view controls outside the stack, or in both bars. Show the
bar for any pending result in the project, with "Result for <item>", and select
the item when it's clicked. Treat continuing to edit or export as "Use this",
or rename it "Done reviewing". Fold the four chip menus into one **Answer ▾**
menu to cut the width.

**F10. Settings' Cancel doesn't cancel provider changes.** (confusing)
Evidence: every provider edit saves at once (`ai_providers_page.cpp:267-281`,
callers listed in 2.9). The dialog has OK/Cancel (`settings.cpp:169`), and
Cancel reverts only Appearance (`179-180`).
Fix: give Settings a single **Close** button and preview Appearance live. Or
stage provider edits until OK (harder: keys go to Credential Manager on Add).

**F11. "Don't ask again" can't be undone, and it also removes the per-run instructions and Until/Rounds prompt.** (confusing, privacy-relevant)
Evidence: the only write to `auto_consent` is `press_start` (`window_ai.cpp:1443`).
With it set, the dialog never opens again (`1301-1305`). Options can't clear it
(`1653-1699`). The providers page footer still promises uploads happen only
"when you … confirm" (`ai_providers_page.cpp:1186-1187`).
Fix: add "☐ Ask before each run" to Auto Options, showing which providers it
applies to. Make the footer accurate.

**F12. Two AI paths for the same words: "Refine"/"Fix with AI"/"Try again" use templates even when a director is configured.** (confusing)
Evidence: AI ▸ Refine with AI…, AI ▸ Fix with AI…, the strip's ✦ Refine… and
⋯ Refine… all open the template Send dialog (`window.cpp:722-727`, `456`;
`window_ai.cpp:274-293`). The review bar's chips and Review… go to the director
for Auto versions (`1595-1652`). The Send dialog says "No reasoning model:
Offcut sends a template prompt…" and disables Until/Rounds with "…need a
reasoning model (Settings → AI providers)", even when one is configured
(`381`, `422-428`). Design §6 defines Fix with AI as director critique.
Fix: route Refine and Fix through `review_through_director` when a planner
exists. Otherwise word the Send dialog line by state ("Planner not used for
this request" vs "No planner configured"), and drop the permanently disabled
Until/Rounds row.

**F13. No Save As; Ctrl+Shift+S silently saves in place.** (confusing)
Evidence: `key()` maps Ctrl+S with or without Shift to `save()`
(`window_canvas.cpp:587-589`). There's no Save As in the toolbar or the tab
menu (`window.cpp:682-715`). Design §11 lists Ctrl+Shift+S.
Fix: add Save As… to the tab menu and Ctrl+Shift+S.

**F14. Drag-and-drop and command-line `.offcut` files are treated as images.** (confusing)
Evidence: `on_files_dropped` and `main.cpp:79-83` → `read_image` → "Unsupported
or invalid image: x.offcut" (`image_io.cpp:21-22`).
Fix: route `.offcut` paths to the open-project code (`window.cpp:1732-1742`).

**F15. Naming isn't consistent within one flow.** (confusing)

| Concept | Names used | Where |
|---|---|---|
| Card sheets | Sheets (stage, list, count); **layers** (export folder `offcut-layers`, ASSEMBLY "experimental cut layers", error "Generate or import layers again"); **Cut list**; "cardstock" | `export.cpp:191-212`, `window.cpp:1411`, `1682` |
| Making sheets | Auto, Local only, Make sheets, Generate, Reimagine | F4, F6 |
| Fitting into the opening | "Fit" (tool row), "Fit to frame" (Properties, context menu), tooltip "inside the opening", "Fit whole image" (Place) | `234`, `494`, `782`, `786` |
| Touch | Tool row tooltip "Sink the subject into the bottom border…" vs Properties "Move the image so its subject overlaps this edge of the opening…"; menu "Touch edges (**as in Shadowbox**)" refers to a Properties page name | `232`, `157`, `788` |
| Images | Artwork (panel), image, item ("About this item"), source, composition | `269`, `524` |
| Colours | Stage 2 "Colours" and the review chip menu "Colours ▾" | `590` |
| AI answer | Version, Result n, round, AI result, "Use AI result" | `window_ai.cpp:614`, `776` |
| Plan view | "Show plan" (shows a record when there's no plan), "Show plan and prompt", "Prompt and record…" | `593`, `1101`, `2001` |
| Writing feedback | "✎ Review…" (button) vs "Write a review" (dialog) vs "Refine…" | `591`, `827` |

Fix: one glossary. Sheets (never layers or cuts in the UI), Make sheets (local)
vs Auto, "Fit to opening", "Image" in the UI with "item" kept for docs. Rename
the chip menu "Colour", or move the chips under one menu (F9).

**F16. Arrange controls stay live in Colours, where the canvas is frozen.** (confusing)
Evidence: the Artwork panel buttons (Add, Remove, Forward, Backward, Flatten)
and the image placement fields show in Colours (`window.cpp:1033-1035`,
`1013-1017`). The canvas pans instead of editing (`window_canvas.cpp:305`,
`384-388`). Delete does nothing in Colours though the Remove button's tooltip
says "(Delete)" (`676`, `338`). Ctrl+[ / ] reorder in any stage (`623-628`).
Fix: show the placement section collapsed or read-only outside Arrange, with
"Edit in Arrange (Ctrl+1)".

**F17. Disabled controls never say why.** (confusing → polish)
Evidence: Auto and Auto ▾ (no images), Export (no sheets), tool-row Touch
bottom/Fit/Reset (no selection), Plan only/Arrange for me (no planner), consent
Until/Rounds (Arrange for me), the Send dialog's Until/Rounds, Review's **Mark**
(`831`). Ctrl+E alone explains itself (`window.cpp:1650`).
Fix: a tooltip with the condition on each ("Add an image first", "Make sheets
first"). Hide controls that are disabled forever (Mark, the Send dialog's
Until/Rounds).

### Polish

**F18. Unlabelled edge checkboxes.** "Bottom Top Left Right" sit under the form
with no label or tooltip (`window.cpp:401-406`), and are only enabled for Touch
edges. Fix: put them in the form as "Touch edges: ☑Bottom…" under New images,
or hide them unless Touch edges is chosen.

**F19. Changing "New images" or its edges marks the sheets stale.**
`edit_options()` commits with `design = true` (`window.cpp:1119`, `1043`) for
every Shadowbox change, including ones that move nothing. The guidance then
demands "make the sheets again". Fix: pass `design = false` when only
`placement`/`touch_edges` changed.

**F20. Smoothing has no tooltip or unit.** (`window.cpp:390`) Fix: "Rounds off
small wiggles and specks; higher is smoother and loses detail."

**F21. Flatten deletes hidden images without asking** (`window.cpp:1607`).
It's undoable, but the tooltip says "Merge the visible images" without
mentioning that hidden ones go. Fix: say so in the tooltip, or keep hidden
images.

**F22. Version strip interactions.** Right-click only flashes a hint
(`window_ai.cpp:1077-1083`). ⋯ ▸ Try again refuses unless the version was
clicked first (`1107-1112`), though ⋯ already targets the focused version.
Clicking a version runs a job and adds an undo step. Fix: when the toolkit
allows, open the ⋯ menu on right-click. Let Try again switch the version
first.

**F23. Plan dialog edits are lost on Close** (`window_ai.cpp:2035-2040`) with
no warning. Edits made after Plan only are kept only by Re-run. Fix: ask, or
store the edited plan on the version.

**F24. Settings opens on General, which holds only Appearance** (`window.cpp:205`,
`window_canvas.cpp:640`). The page users need is the second tab. Fix: open on
AI providers when none is configured.

**F25. Close is blocked while a job runs, with no Cancel.** "Wait for the
current operation to finish…" (`window.cpp:1802-1806`). AI runs take minutes.
Fix: offer "Cancel and close".

**F26. Undocumented gestures and keys.** Ctrl+T, arrow nudge (1/10 mm),
Shift-rotate 15°, middle/Space-drag pan, Esc deselect, Ctrl+Shift+Z. Keys 1–9
can't reach sheets 10–12 (up to 12 sheets, `window.cpp:389`). Fix: add them to
the tooltips (Move tool tooltip, zoom tooltip) or a Help ▸ Keys sheet.

**F27. Auto options, instructions and consent bypass undo and can lose the
dirty flag.** They set `p->dirty = true` directly (`window_ai.cpp:1444`, `1693`)
and aren't in the history state (`history.cpp:114-116`). The next undoable
edit recomputes `dirty = !at_saved()` (`window.cpp:1047`), so a later
edit-then-undo can clear dirty and the close prompt won't save the new
options. It's an edge case. Fix: include them in `same_document`, or OR the
flag.

**F28. Crop "source pixels" are of the downscaled copy.** Imports are scaled to
1024 px on the long side (`image_io.cpp:24`). The info line and crop fields
show those numbers, and nothing says the image was reduced. Fix: say "(working
copy, scaled to 1024 px)" in the info line.

**F29. The New project dialog shows placement as a fact it can't change, and
Cancel is silent** (`window.cpp:107-110`, `116-135`). Square images default to
Landscape (`transform.cpp:107`). Fix: make placement a drop-down there, and
default a square image to a square preset (8×8").

**F30. The export folder isn't remembered** (`last_export_parent_` is written at
`window.cpp:1715` and never read), and the folder picker title doesn't say a
subfolder will be created. Fix: pass it as `initial_path`. Title: "Choose where
to create the export folder".

**F31. Sheets list ticks are preview-only but look like export selection.** The
explanation sits in the sheet properties text (`window.cpp:529`), not on the
tick. Fix: tooltip on the tick column, "Show in Assembled view (all sheets are
exported)".

---

## 4. Minimum clicks to a result

### 4.1 Manual, no AI configured

Fastest route (drop):

| # | Action | Clicks | Decision |
|---|---|---|---|
| 1 | Drag a picture onto the window | 1 gesture | – |
| 2 | Guidance **Auto** (or Ctrl+G / toolbar Auto) | 1 | – |
| 3 | Guidance **Export…** (if any sheet has an issue it isn't offered, so use the toolbar Export, same count) | 1 | – |
| 4 | Export dialog **Export SVGs…** | 1 | – |
| 5 | Folder picker: choose a folder, **Select folder** | ≥1 + navigation | where |
| | **Total** | **5 + folder navigation**, 1 decision | |

Save adds Ctrl+S + a save dialog (2+). The user isn't told where the export
went (F2), and floating pieces may be gone (F1).

Via **New** (the only route with a frame choice): New (1) → pick file + Open (2)
→ frame preset (0–2) + orientation (0–1) + **Create project** (1) → Auto (1) →
Export (1) → Export SVGs… (1) → folder (≥1): **8–11 clicks, 2–3 decisions**.

Via the promoted **Add images…**: 2 to import, then fixing the 200×200 frame
means discovering deselect (1) + Frame size (2) before Auto/Export (4+):
**9–10 clicks**, and one of them is undiscoverable.

Could be cut:
- Make Add images behave like drop (F5): every route becomes the 5-click one.
- After a successful local Auto, offer **Export…** in the guidance even with
  warnings (export already allows floating pieces), saving the trip to the
  toolbar.
- Merge the Export preflight dialog and the folder picker when there are no
  problems (−1), remember the folder (F30), and end with **Open folder**.

### 4.2 Auto with AI, first time

Setup, once:

| # | Action | Clicks |
|---|---|---|
| 1 | Find it: **AI ▾ ▸ AI providers…** (nothing in the main flow points there, F6) | 2 |
| 2 | Drawer: Provider ▾ → Pollinations (or OpenAI) | 2 |
| 3 | Paste the key (from the "Make a key on …" link: browser round trip) | typing + external |
| 4 | **Add** | 1 |
| 5 | Planner: Provider ▾ → OpenAI (Sign in with ChatGPT), **Sign in with ChatGPT…**, approve in the browser; or select the key entry and type a reasoning model id with no list to pick from | 3 + browser, or typing + prior knowledge |
| 6 | **OK** (or Cancel: it makes no difference, F10) | 1 |
| | **Setup total** | **≈ 9 clicks**, two browser trips, one piece of outside knowledge if not using ChatGPT |

Each run:

| # | Action | Clicks |
|---|---|---|
| 1 | Drop a picture | 1 gesture |
| 2 | **Toolbar** Auto or Ctrl+G (the guidance's Auto would run locally, F4) | 1 |
| 3 | Consent: **Start** (optionally instructions, Until, Rounds, Don't ask again) | 1 |
| 4 | Wait about 2–8 min. With "Ask after each round": Continue/Stop each round | 0 (+1/round) |
| 5 | Review bar **✓ Use this** (needed to get the guidance bar and zoom back, F9) | 1 |
| 6 | Toolbar **Export…** (stage is Colours; guidance often shows a floating-piece problem with no Export button) | 1 |
| 7 | **Export SVGs…** + folder | ≥2 |
| | **Run total** | **≈ 7 clicks**, 1 decision (consent) |

Could be cut:
- Auto's tooltip and empty-state guidance point to setup (F6): no hunting.
- Fill the reasoning model for key entries: step 5 drops to 1 click.
- With consent remembered, `Use this` implicit, landing in Sheets with
  **Export…** in the guidance: run total ≈ 4 clicks (drop, Auto, Export, Export
  SVGs + folder).

---

## 5. Top 10 recommendations (in priority order)

1. **Stop silent deletion** (F1): default "Remove floating pieces" off, or report
   what was removed with Undo. Never say "Every piece reaches the frame" after
   removing pieces.
2. **Show every job's outcome** (F2): flash `p->activity` when a task finishes.
   After export, name the created folder and offer **Open folder**.
3. **Fix the stale Export dead end** (F3): "Make sheets, then export" must
   export, or offer **Export anyway**. Correct the preflight sentence.
4. **One "Auto"** (F4): every Auto control calls `auto_button()`. Rename the
   local action "Make sheets (local)". Make the Auto tooltip state its route.
5. **One way to start** (F5): Add images into an empty project uses the image's
   defaults like a drop, and the frame is visible and changeable after the first
   import. Mention Ctrl+N in the empty state.
6. **Make AI discoverable and its setup finishable** (F6, F11): give disabled
   Plan only/Arrange for me a reason and a route to Settings, add a "set up AI"
   guidance line, list reasoning models for key entries, remove "Generate with
   AI", and add a way to revoke "Don't ask again".
7. **Put sheet knobs where sheets are judged** (F7): a Sheets section (count,
   smoothing, floating) visible in the Sheets stage whatever is selected,
   disabled with a reason when an AI plan overrides it.
8. **Resolve the Colours stage** (F8): land Auto in Sheets, and hide or
   honestly label Colours until its tools exist.
9. **Make the review bar non-modal** (F9): keep zoom and the view switch
   visible, follow the pending result rather than the selection, and make Use
   this implicit or call it "Done reviewing".
10. **Consistent words and honest dialogs** (F10, F12, F13, F15): a single
    glossary (Sheets, Fit to opening, Image), Settings with one Close button,
    template-vs-director wording in the Send dialog, and a real Save As.

---

## 6. Not verifiable from code

- Whether Win32 toolbar `tool_button`s show their text or only an icon (Rapport
  shows the label "only if the toolkit does", `layout.h:190`). If icon-only,
  Auto, Export and Add images are unlabelled icons, which would be a further
  confusing finding.
- Whether the tab bar draws a visible "+" for `on_new` (`window.cpp:631`).
- Whether a single-selection `list` lets the user clear the selection by
  clicking empty space. If so, deselecting a sheet would reveal the Shadowbox
  page in Sheets (F7 assumes not, since the code never deselects it).
- Whether the Versions strip's third branch row is clipped: canvas 376 px tall
  in a 270 px horizontal-only scroll (`window.cpp:461-469`).
- Whether the OS folder picker remembers the last export folder on its own (F30).
- How `key_event::codepoint` arrives for Ctrl chords and for Shift/Caps letters
  on Windows. The code matches lower-case `'v'`, `'c'`, `'n'` and so on only.
- Typical Auto wall-clock times: the ceiling text gives 1–8 min
  (`auto_loop.cpp:517-520`). Real durations depend on the provider.
