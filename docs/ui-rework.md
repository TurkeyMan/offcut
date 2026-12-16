# Offcut: the UI rework

A proposal for the whole window, to present the flow in docs/flow.md: five
stages, each arriving with a good automatic result and the controls to
negotiate it. It replaces the window, stages, panels and Auto of
docs/ux-design.md sections 3–8 once agreed. Wireframes are schematic.

## 1. Principles

1. **The stages are the app.** One strip of five numbered stages across the
   top. Each stage owns the canvas view and the side panel while it's open;
   nothing from another stage is on screen.
2. **One obvious next step.** The bar at the bottom always says what's next
   or what's wrong, and its primary button does it. A novice presses it five
   times and has templates.
3. **Next does the default work.** Going to a stage runs that stage's
   automatic first result (with AI if set up), so every stage opens already
   done.
4. **Negotiation lives where it belongs.** Every control for a stage is on
   that stage's panel and nowhere else. Advanced controls are folded away
   under the stage's own "More".
5. **Going back is normal.** Any stage opens at any time. An earlier change
   marks later stages out of date on the strip; they rebuild when you reach
   them, keeping decisions that still apply.
6. **AI is visible and optional.** It shows where it works, says what it's
   doing, and every stage works without it.

## 2. The window

```
┌───────────────────────────────────────────────────────────────────────────┐
│ ☰  ↶ ↷   ① Box ✓ ─ ② Picture ✓ ─ ③ Layers ● ─ ④ Templates   AI ● ⚙ │
├───────────────────────────────────────────────────────┬───────────────────┤
│                                                       │                   │
│                                                       │   the stage's     │
│                  canvas: the stage's view             │   panel           │
│                                                       │                   │
│                                                       │                   │
│          [view switches for this stage]               │   ▸ More          │
├───────────────────────────────────────────────────────┴───────────────────┤
│ ● What's next or wrong, in one sentence.          [ secondary ] [ Next ▸ ] │
└───────────────────────────────────────────────────────────────────────────┘
```

- **☰** holds the file commands: New, Open, Save, Save as, recent projects.
  Tabs for several projects stay as they are.
- **The stage strip.** Each stage shows its state: ✓ done, ● current,
  ⟳ out of date (an earlier change), ! a problem, blank not reached yet.
  Ctrl+1…4 opens a stage.
- **AI ●** shows the provider in use and its state (connected, working, not
  set up). Clicking opens Settings ▸ AI providers.
- **The bottom bar** replaces the guidance bar and the Auto button. While a
  job runs it shows progress and Stop. Its primary button is always the next
  step: "Next: Picture ▸", "Make layers with AI ▸", "Fix 2 problems",
  "Export ▸".
- The toolbar of today (Auto, Add images, AI menu, Export, tool buttons) goes:
  each command moves to the stage it belongs to.

## 3. First run

The app opens at ① Box, with defaults already set, and the canvas reading
"Drop a picture here". Dropping a picture at any stage puts it in ② Picture
and opens it. The bar says "Choose your box size, then add a picture."

## 4. ① Box

```
canvas: the box to scale              panel
┌─────────────────┐  ┌──┐             Size      [ Fits A4 page ▾ ]
│ ┌─────────────┐ │  │▏▏│             Width     [ 190 ] mm
│ │             │ │  │▏▏│             Height    [ 260 ] mm
│ │   opening   │ │  │▏▏│             Border    [  12 ] mm
│ │             │ │  │▏▏│             Card      [ 300 gsm white ▾ ]
│ └─────────────┘ │  │▏▏│             Spacer    [ 3 mm foam ▾ ]
└─────────────────┘  └──┘             Lighting  ( ) Front ( ) Back (•) Both
   front                side          Made by   (•) Print and cut by hand
                                                ( ) Cutting machine
                                      ▸ More: separate borders, Min. width
```

- The canvas shows the box from the front and from the side, to scale, so
  the size and depth are physical, not numbers.
- The layer count isn't here: it's chosen in ③, where its effect can be seen.
- Bar: "Next: Picture ▸".

## 5. ② Picture

```
canvas: the opening with the picture   panel
┌─────────────────────────┐            [ Fit ] [ Fill ] [ Reset ]
│        ┌───────┐        │            Rests on   ▣ bottom ☐ top
│        │  🐈   │        │                       ☐ left   ☐ right
│        │       │        │            Crop       [ Crop… ] (C)
│  ══════╧═══════╧══════  │            About this picture
└─────────────────────────┘            [ Mochi, a tabby; keep the white bib ]
  drag to move, corners scale          ▸ More: exact position, rotation,
  edges it rests on are marked           add another picture
```

- Placed automatically: subject found, fitted, resting on the bottom edge.
- "Rests on" replaces the Touch buttons: the edges are marked on the canvas.
- More than one picture is under More: it adds a picture list to the panel.
- Bar: "Next: Make layers ▸" (with AI) or "Next: Layers ▸" (without).

## 6. ③ Layers: the draft

```
canvas: the draft                        panel
┌─────────────────────────┐              Layers  [====●======] 7
│ ▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒ │              ① ■ frame, grass
│ ▓▓▓▓▓▓▓▓🌳▓▓▓▓▓▓▓▓▓▓▓▓▓ │              ② ■ cat
│ ░░░░░░░🐈░░░░░⚠12░░░░░░ │              ③ ■ tree
│ ███████████████████████ │              …
└─────────────────────────┘              ⑦ ■ sky (backing)
 [ Draft | Regions | Depth ]  ☑ Can it be built?
 ┌────┐┌────┐┌────┐┌────┐                 Region 12: no support
 │ A ✓││ B  ││ C  ││ D  │  candidates      [ Move back ] [ Merge… ]
 └────┘└────┘└────┘└────┘                 Notes for a redraw
                                         [ make the moon touch the frame ]
                                         [ Redraw with AI ]
```

- Arriving here makes the draft: the bake with AI (several candidates, the
  best one chosen, already valid at ④), or the local split without.
- **The layer slider** previews live with the local split; letting go asks
  for AI drafts at that count, if AI is in use.
- **Candidates** sit under the canvas: click one to use it. ✓ marks the one
  in use; each shows how many problems it has.
- **Views:** Draft (the flat picture), Regions (numbered outlines), Depth
  (layers as shades, front light to back dark).
- **Click a region:** it highlights, and the panel shows its layer with Move
  forward / Move back, Merge with a neighbour, Split (draw a line).
- **"Can it be built?"** overlays the bake's checks: problems marked on the
  canvas with numbers, each listed in the panel with its fix.
- **Without AI** the panel says once: "Layers are best imagined by AI. [Set
  up a provider] or continue with the local split."
- Bar: "Next: Build sheets ▸", or "Fix 1 problem" while something can't be
  built.

## 7. Sheets: now part of ③

**Merged into ③ Layers (December 2026).** The split already makes the real
sheets, so ③ and ④ listed the same things twice. ③ now has the one list, with
the preview ticks, the selected sheet's details and the Stack / This sheet
views; Templates is ④. Below is the original plan for the per-sheet work
(roles, edges, hidden surfaces), which would go into ③. Elsewhere in this
document, ④ still means this stage and ⑤ means Templates.

```
canvas                                       panel: Sheet 3 · tree
┌─────────────────────────┐ ┌──┐ ① frame     Roles  ☑ Surface  ☐ Backing
│                         │ │▉▉│ ② cat               ☑ Hidden detail
│     the stack, or one   │ │▉▉│ ③ tree ●            ☐ Open    ☐ Echo…
│     sheet, front-lit    │ │▉▉│ ④ hills             ☐ Shape light…
│     or backlit          │ │▉▉│ ⑤ …        Card   [ 300 gsm, warm grey ▾ ]
│                         │ │▉▉│ ⑦ backing  Edges  ↔ echoes sheet 2 by 2 mm
└─────────────────────────┘ └──┘                  ⚑ moved by hand: follow?
 [ Stack | This sheet | Tilted ]  [ Front | Back light ]
                                            Hidden surface
                                            [ Paint with AI… ]  [ Support ▾ ]
                                            Problems
                                            Region 12 floats  [ Fix in the draft ]
```

- Arriving here builds the sheets from the draft with default roles, already
  valid from the bake.
- **The sheet list** runs front to back beside the canvas, each sheet with its
  colour and status. Selecting one shows it alone or highlighted in the stack.
- **Views:** Stack, This sheet, Tilted (45°), each Front-lit or Back-lit.
- **Roles** are ticks; each role that needs settings opens them (Echo which
  edge, how far; Shape light how much).
- **Edges** lists the selected sheet's relationships (docs/flow.md section
  7); on the canvas, echoes and shared edges show as dashed lines. A flagged
  relationship asks: Follow / Keep mine.
- **Paint with AI…** asks for the hidden surface inside a mask (the free
  area, or a part painted with a brush), with a description and candidates
  to pick from.
- **Problems** with a fix here are fixed here; structural ones offer "Fix in
  the draft": ③ opens at the problem, with a bar reading "Fixing: region 12
  floats · Back to sheets ▸"; when the redraw is done, ④ rebuilds and shows
  before and after.
- Bar: "Next: Templates ▸".

## 8. ⑤ Templates

```
canvas: the pages                       panel
┌──────┐┌──────┐┌──────┐                Output  (•) Print (PDF)
│ ①    ││ ②    ││ ③    │ …                      ( ) Cutting machine (SVG)
│ ╭──╮ ││ ╭──╮ ││      │                Paper   [ A4 ▾ ]   ☑ alignment marks
│ ╰──╯ ││ ╰──╯ ││      │                        ☑ sheet numbers
└──────┘└──────┘└──────┘                        ☑ assembly page
                                        Checks  ✓ every sheet fits the paper
                                        [ Export… ]
```

- Shows exactly what will be printed or sent to the cutter, page by page.
- Print: one sheet per page at true size, cut lines, marks, an assembly page.
- Cutting machine: one SVG per sheet, as now.
- Bar: "Export ▸".

## 9. AI in the window

- **Where it runs:** making the draft (③), redraws with notes (③), painting
  hidden surface (④), and the reviews behind both. Nothing else.
- **Consent** is asked the first time a project sends pictures, as now, and
  remembered per project and provider.
- **Progress** is in the bottom bar: what it's doing now, the round, elapsed
  time, Stop. Results arrive as candidates, never silently replacing work.
- **History:** each stage keeps its own history: drafts in ③, sheet edits in
  ④. Undo works across the whole project as now.

## 10. What happens to today's controls

| Today | Goes to |
|---|---|
| Toolbar New / Open / Save | ☰ menu |
| Stage strip Arrange · Colours · Sheets | ① to ⑤ |
| Properties: frame size, borders, spacer, card | ① Box |
| Properties: smoothing, Min. width, floating pieces | ① Box ▸ More, and ④'s checks |
| Properties: Sheets count | ③ layer slider |
| Properties: New images, Touch edges | ② Rests on |
| Move / Crop tools, Fit, Reset, Touch buttons | ② |
| Artwork list | ② ▸ More (several pictures) |
| Auto button and menu | the bottom bar's Next, per stage |
| AI menu: Reimagine, Refine, Fix | ③ Redraw, ④ Paint with AI |
| Versions panel, review chips | ③ candidates and history; ③ and ④ problems |
| AI style, Notes for AI | ② About this picture; ☰ Project settings for style |
| Make sheets | the arrival at ③ and ④ |
| Export dialog | ⑤ |
| Guidance bar | the bottom bar |

## 11. Building it

Each phase leaves a working app.

1. **The shell.** The five-stage strip, a panel per stage, the bottom bar
   with Next, ① Box and ② Picture. The existing pipeline does ③ and ④ in one
   step behind them for now; ⑤ shows the existing SVG export. *Done
   (December 2026): ③ holds the layer count, Make layers, the AI menu and
   the versions; ⑤ the checks, cut list and Export.*
2. **Templates.** Printable PDF output with marks and an assembly page.
3. **The draft.** A draft model (regions and layers), the live layer slider
   with the local split, region editing, the "Can it be built?" checks.
4. **Shared edges.** The edge model and relationships (docs/flow.md section
   7), and ④ built on it: roles, operations, the views and back light.
5. **The AI loop.** The bake in ③ with candidates; masked painting in ④;
   renders for the reviewer; the operation language for the director.
6. **The prompts,** rewritten to docs/flow.md sections 1 and 8 alongside
   phase 5.

## 12. Open

- Rapport: the canvas popover for a region, the slider with live preview, the
  side-by-side page previews; check what exists before phase 1.
- Whether ③'s candidates show under the canvas or in the panel at narrow
  window widths.
- The questions in docs/flow.md section 9 (printed or plain card, default
  lighting, roles chosen in ③ or ④).
