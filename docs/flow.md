# Offcut: the flow, and what a shadowbox is

The target design: how a person gets from a picture to a set of shadowbox
templates, and the knowledge of what makes a good shadowbox that every stage
and every AI prompt works from. Where docs/ux-design.md (sections 1, 2 and 8)
or data/prompts/ disagree with this, this is the newer intent; the app and the
prompts are to be brought to it. Written from the conversation of 6–9 Dec 2026;
it is a draft to be argued with.

## 1. What a shadowbox is

This section is the knowledge base. It is written for people and for prompts:
the director, the image model and the reviewers all need it (section 6).

### The object

- A stack of sheets (card or paper) held apart by spacers inside a frame. The
  front sheet carries the border; the last is the backing.
- Each sheet is cut to a shape. Its edge is visible because something lies
  further back behind it.
- It is seen two ways, often both:
  - **Front-lit**: you see each sheet's visible surface, the edges, and the
    shadows each sheet casts on the one behind across the spacer gap.
  - **Backlit** (a light box): light passes through the stack. Where more
    sheets lie in the line of sight, it is darker; where there are holes, it
    is bright. A shape on a rear sheet that is completely hidden from the
    front still shows, as a shade, when lit from behind.
- So a sheet's hidden parts are not wasted or irrelevant: they are structure,
  and in light they are picture.

### What a sheet can do

Every sheet has visible surface (the part seen from the front) and hidden
surface (behind nearer sheets). The art of a shadowbox is mostly in deciding
what each sheet does with both. A sheet can, in any mix:

- **Show a surface**: its visible regions are the picture at that depth.
- **Be a backing**: keep a full surface so its colour shows through every hole
  in the sheets in front.
- **Echo an edge**: follow the edge of a nearer sheet, matched or offset, for
  effect (a rim, a halo, a stepped contour).
- **Carry hidden detail**: shapes behind nearer sheets that read as shading
  when backlit, or as cast shadow when front-lit.
- **Stay open**: by default a rear sheet does not fill space it doesn't need,
  because card blocks light. Open sheets keep the box bright and the depth
  legible.
- **Shape the light on purpose**: fill an area to dim it (more layers in the
  line of sight) or to tint it (a coloured or translucent sheet).
- **Hold things up**: hidden material that connects a piece to its sheet or
  the frame, behind nearer sheets, where no one sees it.

### Valid and good

Two different judgements, kept apart everywhere:

- **Valid** (checkable by rules): every piece of every sheet reaches the frame
  through its own sheet; nothing is thinner than Min. width; every hole shows
  something behind it; nearer sheets overlap enough to hide edges at a 45°
  view; the stack fits the box.
- **Good** (judgement, by the AI reviewer and the person): the depth reads
  right from the front; the subject keeps its likeness; each sheet has a clear
  role; light falls where the picture wants it; support comes from the scene,
  not from visible struts.

Support comes from the scene, in this order (unchanged from ux-design.md):
subjects meet the frame or the ground; subjects overlap same-sheet shapes;
hidden material behind nearer sheets; invented scenery that suits the picture
(grass, reeds, foliage, a cloud); recomposing. Thin bridges and struts are
never acceptable; a drawn support is the last resort and is labelled.

## 2. Terms

Used with these meanings only, in the app, the docs and the prompts.

- **Box**: the physical frame: opening size, sheet thickness, spacer depth,
  how it's made (printed or cut), how it's lit.
- **Picture**: a source image placed in the opening.
- **Draft**: one flat image of the whole composition in which every visible
  pixel belongs to exactly one **region**, and every region to one **layer**
  (1 = front … N = back). It shows only what is visible from the front.
- **Sheet**: one physical layer: its visible regions from the draft, plus its
  hidden surface (fill-in, hidden detail, support), plus its role (section 1).
- **Role**: what a sheet is for: surface, backing, edge echo, hidden detail,
  open, light shaping, support. A sheet usually has more than one.

## 3. The stages

Every stage arrives with a good automatic result and the controls to
negotiate it. A novice presses Next five times and still passes through every
stage in order; an expert stops and negotiates at the same places. The stages
are views of one document, not wizard pages: an earlier change marks later
stages out of date, and going back is a normal move.

### Stage 1: Box
- In: nothing. Out: the box.
- Default: a size that fits an A4/Letter page, 7 layers, the usual card and
  spacer, front-lit.
- Negotiate: size, layer count, card, spacer, how it's made, how it's lit.
- Done: the user confirms or moves on. Later stages read their limits from
  here (Min. width, overlap at 45°, the output format).

### Stage 2: Picture
- In: box, one image. Out: the placed picture (crop, position, the edges the
  subject rests on).
- Rule: the subject meets the edges it should rest on, normally the bottom.
- Default: subject detected, fitted, resting on the bottom edge.
- Negotiate: crop, position, edges.
- Advanced: composing more than one picture.

### Stage 3: Imagine the layers
- Why it's a stage: an image model can't draw N related images that overlap
  and fill space, but it can draw one image organised into N depth regions.
- In: placed picture, box. Out: a draft that is a **valid starting point for
  stage 4** (see "The bake" below).
- Rules: every visible pixel has exactly one layer; layer order is physically
  possible (nothing in front of what it rests on); no region thinner than
  Min. width; every region can be supported on its sheet, by the scene or by
  hidden material.
- Default: Auto's bake (below). Without AI, a local split.
- Negotiate: the layer count (previewed live by the local split; AI drafts on
  request), moving a region to another layer, merging and splitting regions,
  redrawing with notes.
- Shown throughout: whether the draft can be built (the same checks the bake
  uses), as an overlay.

**The bake.** Making a stage 3 draft runs, out of sight, through stage 4 and
back:

1. The AI draws a draft.
2. Offcut separates it into sheets and does a first stage 4 pass: the same
   separation and the same validity checks stage 4 uses, so the promise holds
   when the user gets there.
3. A failure that needs the layout to change (a piece with no possible
   support, impossible depth, regions that can't be separated) becomes a
   precise brief for the next draft: what, where, and the preferred fix from
   the support order. Failures stage 4 can fix itself are not sent back.
4. Repeat until the draft is a valid starting point, or it stops improving,
   or the round or spending limit is reached. The best draft so far is kept.

The person sees one stage 3 result that already works at stage 4. While it
runs, the progress line says what it is doing ("Round 2: giving the bird
support"); afterwards one line says what changed ("3 rounds; fixed 2 floating
pieces"). The attempts stay in the image's history for anyone who looks. If it
never fully passes, it shows the best draft with what is still wrong and the
suggested fixes. It never pretends.

The bake makes the draft *valid*, not *finished*: the art happens in stage 4.
It only checks that stage 4 will have a sound starting point.

### Stage 4: Build the sheets
- Why it's a stage: the draft shows only the visible surface. Each sheet also
  needs its hidden surface and its role, and that is where most of the art is.
- In: draft, box. Out: N sheets.
- Rules (valid): as in section 1. Each sheet holds together and reaches the
  frame; every hole shows something; the overlap hides edges at 45°; what is
  visible from the front still matches the draft.
- Work, per sheet, iterated: choose its roles; make its hidden surface (fill-in,
  hidden detail, support, light shaping), by the AI or by hand. The visible
  part is fixed by the draft; the hidden part is free, within the sheet's role
  and the light it should let through.
- Work, across sheets: check each sheet against the others (holes, echoes,
  light through the stack, the 45° view).
- Views: one sheet alone, the stack assembled, tilted, front-lit and backlit.
- Default: a first pass with sensible roles (front sheets surface, last sheet
  backing, the rest open with hidden support), already valid from the bake.
- Structural change found here (not fixable within the sheets) goes back to
  stage 3 as a round trip: "Fix in the draft" opens stage 3 at the problem,
  with a way back; when the redraw is done, stage 4 rebuilds and returns,
  showing before and after. Sheet decisions are tied to regions, so they are
  re-applied where the region still exists and flagged where it changed.

### Stage 5: Templates
- In: sheets, box. Out:
  - printed: a PDF, one sheet per page at true size, with cut lines, the
    sheet number and alignment marks, and an assembly page;
  - cut: an SVG per sheet for a cutting machine.

## 4. Who does what

| Stage | Rules (Offcut, fast) | AI | Person |
|---|---|---|---|
| 1 Box | limits derived from size and card | none | choose, or accept |
| 2 Picture | subject detection, fit, resting edges | none | crop, place |
| 3 Draft | separation, validity checks, briefs from failures | draws drafts; reviews depth and likeness | layer count, regions, notes |
| 4 Sheets | separation, validity, light through the stack | paints each sheet's hidden surface to its role; reviews | roles, hidden surface, approve |
| 5 Templates | layout, marks | none | choose the output |

## 5. What changes from the app today

- Box settings are buried in Properties; there is no stage 1.
- Arrange is stage 2.
- Colours is an empty placeholder: it is where stage 3 belongs.
- Sheets only shows the result: none of stage 4's per-sheet work exists.
- Local Make sheets runs stages 3 and 4 as one step with no hidden surface,
  so failures stage 4 should handle come to the person as a to-do list.
- Auto's director loop is an automatic stage 3 without the hidden stage 4
  checks; its reviews belong to stage 3.
- Export writes SVGs only; there is no printable output.

## 6. Knowledge in the prompts

The prompts must carry section 1, each in the form its reader can use: image
models follow concrete directions and ignore abstract rules, so principles go
to the director, which turns them into directions for one picture.

- `brief.txt` (every request): still describes single-colour card where only
  visible shapes matter, and holes as the only use of depth. It needs the
  object as in section 1 (light, hidden surface, sheet roles), and "valid" and
  "good" kept apart.
- `director-plan.txt` (stage 3): plans depth planes; needs to plan each
  sheet's role as well, so the draft leaves stage 4 room to work.
- `director-critique.txt` (stage 3 reviews): needs the bake's validity
  results as located findings, and to judge "good" separately.
- A new per-sheet prompt (stage 4): paint this sheet's hidden surface, given
  its visible part (fixed), the sheets in front and behind, its role and the
  lighting.
- A new per-sheet review (stage 4): does the sheet do its job against its
  neighbours, front-lit and backlit.

## 7. Keeping edges in sync

The hardest engineering problem. Stage 4 edits one sheet at a time, many
times; the sheets beside it have edges that match or echo its edges. If an
edit moves an edge (an image model redraws it a few pixels off, a re-trace
smooths it differently, the output is shifted or rescaled slightly), the
matching edges elsewhere don't move with it, and the stack loses sync: gaps,
slivers, echoes at the wrong distance. Every pass makes it worse.

The rule that solves it: **edges are shared objects with declared
relationships, owned by Offcut. The AI paints inside them; it never owns
them.**

1. **One edge, many users.** The draft's region boundaries become a shared
   set of curves in one coordinate space (mm). A sheet's outline is built
   from references to those curves (its visible edges) plus curves of its
   own (its hidden edges). Two sheets that meet along an edge use the same
   curve, not two copies that happen to agree.
2. **Relationships, not coincidences.** Every intended match is stored:
   - *shared*: this sheet's edge is that curve;
   - *echo*: this edge is that curve offset by d mm, on this side;
   - *overlap*: this sheet's hidden surface extends past that curve by the
     45° margin;
   - *inside*: this hole lies within that region of the sheet behind.
   Offcut computes the dependent edge from its source. When the source moves,
   every dependent edge is recomputed.
3. **The AI can't move constrained edges.** A stage 4 AI pass on a sheet is
   masked: the visible part is fixed by the draft, and every constrained edge
   is fixed by its relationships. Afterwards Offcut uses the AI's pixels only
   inside the free area: the hidden surface, clipped back from every
   constrained edge. Whatever the model did at the edges is thrown away and
   rebuilt from the shared curves.
4. **Line the result up before using it.** Image models shift and rescale
   their output slightly. Each AI result is aligned to its input, using the
   fixed visible part as the reference, before anything is taken from it; a
   result that can't be aligned within tolerance is rejected, not used.
5. **Re-trace only what changed.** An edit changes part of a sheet. Offcut
   compares the new pixels with the old, re-traces only where they really
   differ, and keeps every other curve exactly as it was. Re-tracing the
   whole sheet each time makes edges drift by a little on every pass.
6. **Check the relationships as rules.** After every edit, each declared
   relationship is measured (how far the edge is from where its relationship
   says it should be). Within tolerance: fine. Beyond it: snapped back
   automatically, or, if the person drew it there on purpose, flagged.
7. **Hand edits are kept, and asked about.** If the person moves a
   dependent edge by hand, the relationship records the change. If its
   source later moves (a stage 4 edit, or a stage 3 redraw), the edge is
   flagged ("this echo was adjusted by hand and its source moved: follow it,
   or keep yours?"), never silently overwritten or left out of sync.

Today's pipeline is the opposite: each sheet is quantised from pixels and
traced on its own, every time, with nothing shared. Section 5's gap list
gains this: the sheets need a shared edge model before stage 4 editing can
work.

## 8. Three makers, three media

Image models paint pixels but can't produce exact geometry, consistent
layers or vectors. Language models reason, plan, judge pictures and write
structured data, but can't draw. Offcut's own code is exact with geometry
but has no taste. None of the three can make a shadowbox alone, so each works
only in its own medium, and Offcut translates between them.

| Maker | Medium | Does | Never does |
|---|---|---|---|
| Image model | pixels | the flat draft (stage 3); a sheet's hidden surface, inside a mask (stage 4) | own an edge, a layer boundary or a vector |
| Language model (director, reviewer) | words and structured data | plan, choose roles, direct edits, judge renders, pick between candidates | draw, or write SVG |
| Offcut | geometry | shared edges, relationships, tracing, the operations, checks, renders | decide what looks good |

How they work together:

1. **A shared vocabulary.** Offcut numbers everything the others need to talk
   about: regions, sheets, edges, problems. It marks the numbers on the images
   it sends. The language model refers to "region 12" and "sheet 4's edge
   along region 7", never to coordinates it would have to guess.
2. **Colour as the image model's protocol.** The image model is asked for
   flat colours that mean something (a palette for layers in the draft;
   agreed colours for roles in a sheet's hidden surface). Offcut snaps the
   output to the palette and reads the meaning back. Pixels in, structure
   out.
3. **The director writes operations, not pictures.** Offcut provides a small
   set of geometric operations on its own model: move a region to another
   layer, merge, split along a line, echo an edge at d mm, extend behind to
   the 45° margin, fill to the frame, open, add support behind region n,
   cut a hole, set a sheet's role, colour or translucency. The language model
   can't draw a support, but it can say "support region 12 from the trunk
   behind sheet 3" and Offcut carries it out exactly. Most stage 4 work is
   operations; the image model is called only where pixels are really needed
   (detail, texture, an invented shape).
4. **Small, masked image requests.** Every image-model request is one small,
   well-defined question: "paint this masked area of sheet 5 as dusk grass,
   given these surroundings", with the mask, the neighbouring sheets as
   guides, and the colours to use. Never "redraw the sheet".
5. **Choose rather than instruct.** Image models follow instructions loosely
   but give variety cheaply. Ask for several candidates; Offcut throws out
   the ones that break the rules; the language model picks the best of the
   rest by taste. Steering by selection is more reliable than steering by
   prompt.
6. **Judge the object, not the parts.** Offcut renders the stack as it will
   be seen (front-lit, backlit, tilted) and that render is what the reviewer
   judges, with Offcut's measurements beside it. Taste is applied to the
   real result, and the reviewer's findings come back as operations or
   masked requests (point 3, point 4).
7. **Procedural where possible.** Patterns that are really geometry (grass
   edges, foliage, stars, hatching to dim the light) can come from Offcut
   generators the director sets parameters for, instead of the image model:
   exact, editable, and always in sync.

The loop at every stage is then: the director plans in operations and
masked requests; Offcut applies the operations and sends the requests; the
image model paints the candidates; Offcut aligns them, snaps them and checks
them; Offcut renders the result; the reviewer judges the render and writes
the next operations. No maker ever works outside its medium.

## 9. Open questions

1. Are sheets printed with their detail, or plain card cut to shape (with
   detail only through light and edges)? This decides what stage 4's hidden
   surface physically is, and stage 5's output.
2. Which lighting is the default: front-lit, backlit, or both? How is the
   card's translucency known (a setting per card)?
3. How the layer count previews live in stage 3 while AI drafts are slow.
4. Who chooses sheet roles first: the director at stage 3 (planned with the
   draft), or stage 4's first pass?
5. Limits for the bake: rounds, time, spending; what the person sees when
   they're reached.

## 10. Worked example (to write)

One picture followed through all five stages, with what each stage actually
outputs, to test the rules above: a cat on grass under a tree, at dusk, in a
backlit 20 × 20 cm box with 7 sheets.
