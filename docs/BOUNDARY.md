# What belongs in Folio-Sketch, and what belongs in the app

**The library works on one stroke at a time. The app owns the page.**

If something needs to know about other strokes, the user or files, it belongs to the app. The test
for a new feature: would another note app need this exact calculation? If so, it goes in the
library.

| Task | Folio-Sketch (library) | App |
|---|---|---|
| Pen input | Turns samples into a smooth line with width | Reads the pen, rejects palms, converts screen pixels to mm |
| Brushes | Defines them and how they look; converts one to text and back | Toolbar, favorites, where they are saved |
| Drawing | Makes the geometry; `folio_backends` draws it | When to redraw, caching finished strokes, zoom and scrolling |
| Shapes | Recognizes, builds, resizes and fills one shape | Selection handles, grid settings |
| Eraser | Whether it touched a stroke; cutting a stroke | Which strokes to test, deleting them |
| Select and move | Whether a point or area is on a stroke | The selection, moving, copy and paste |
| Page | Nothing | Stroke list, layers, order, undo |
| Files | Nothing | Saving, loading, syncing, export |
| Settings | Takes them as values | Screens for them, remembering the user's choices |

## Cases on the line

- **Grid snapping:** the app owns the grid. The library should let it adjust a snapped shape.
- **Effects that react to other strokes** (snow piling up): the app hands in the strokes, the
  library does the math.
- **Inspector:** it is an app, so it follows the same rule and only uses the library.

## Not there yet

- Cutting a stroke (`StrokeSlicer`) returns bare segments, so the two halves lose pressure, tilt,
  speed and time.
- There is no hook for an app to adjust a snapped shape.
- The inspector includes the library's internal headers. It should use only the public API once
  that exists.
