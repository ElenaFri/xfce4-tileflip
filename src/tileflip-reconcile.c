/*
 * tileflip-reconcile.c
 *
 * Implementation of the interactive-tiling geometry reconciliation.
 * See tileflip-reconcile.h for the semantics.
 *
 * The layout is modelled as separation LINES, not as pairwise shared
 * edges: moving one edge of a window moves the whole boundary line it
 * lies on. Windows on the shrinking side of the line give space (down to
 * their minimum), windows on the growing side take it. This keeps the
 * tiling gapless and non-overlapping for every drag, including corner
 * drags whose result reshapes two lines at once.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tileflip-reconcile.h"

/*
 * TRUE when @a and @b are within the boundary-matching tolerance,
 * widened by the layout spacing: with a gap, the two sides of a shared
 * boundary line are `gap` px apart and must still be matched as one
 * line (the gap itself is preserved by every move).
 */
static gboolean
near (gint a, gint b, gint gap)
{
  return ABS (a - b) <= gap + TILEFLIP_RECONCILE_TOLERANCE_PX;
}

static gboolean
rect_equal (const TileflipRect *a,
            const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

static gboolean
point_in (const TileflipRect *rect,
          gint               px,
          gint               py)
{
  return px >= rect->x && px < rect->x + rect->width
         && py >= rect->y && py < rect->y + rect->height;
}

static gboolean
overlaps_vertically (const TileflipRect *a,
                     const TileflipRect *b)
{
  return a->y < b->y + b->height && b->y < a->y + a->height;
}

static gboolean
overlaps_horizontally (const TileflipRect *a,
                       const TileflipRect *b)
{
  return a->x < b->x + b->width && b->x < a->x + a->width;
}

/*
 * Slack of the shrinking side of a vertical line move: the windows whose
 * left edge sits on the line (they shrink when it moves right), or whose
 * right edge sits on it (they shrink when it moves left). Every window on
 * the shrinking side loses the same shift, so the binding constraint is
 * the smallest individual slack.
 *
 * Returns -1 when the shrinking side is empty (free move), otherwise the
 * smallest slack, possibly 0 (the line cannot move at all).
 */
static gint
vertical_line_slack (const TileflipRect *rects,
                     guint               n,
                     guint               moved,
                     gint                line_x,
                     gint                delta,
                     gint                min_width,
                     gint                gap)
{
  gint  best = -1;
  guint i;

  for (i = 0; i < n; i++)
    {
      gint slack = -1;

      if (i == moved)
        continue;

      /* Same slack whichever edge is dragged: what the window can give up
       * is its size minus its minimum, the conditions only pick WHICH of
       * its edges the dragged line must touch. */
      if ((delta > 0 && near (rects[i].x, line_x, gap))
          || (delta < 0 && near (rects[i].x + rects[i].width, line_x, gap)))
        slack = rects[i].width - min_width;

      if (slack >= 0)
        best = (best < 0) ? slack : MIN (best, slack);
    }

  return best;
}

/* Same for a horizontal line (top/bottom edges). */
static gint
horizontal_line_slack (const TileflipRect *rects,
                       guint               n,
                       guint               moved,
                       gint                line_y,
                       gint                delta,
                       gint                min_height,
                       gint                gap)
{
  gint  best = -1;
  guint i;

  for (i = 0; i < n; i++)
    {
      gint slack = -1;

      if (i == moved)
        continue;

      if ((delta > 0 && near (rects[i].y, line_y, gap))
          || (delta < 0 && near (rects[i].y + rects[i].height, line_y, gap)))
        slack = rects[i].height - min_height;

      if (slack >= 0)
        best = (best < 0) ? slack : MIN (best, slack);
    }

  return best;
}

/*
 * Limits a line shift to what the shrinking side can give.
 * @slack: from vertical_line_slack()/horizontal_line_slack(); -1 = free.
 */
static gint
clamp_shift (gint delta,
             gint slack)
{
  if (slack < 0 || delta == 0)
    return delta;

  /* Shifting into the shrinking side: at most its slack. */
  if (delta > 0)
    return MIN (delta, slack);

  return MAX (delta, -slack);
}

/*
 * Moves the vertical line x == line_x by @delta: windows with an edge on
 * the line follow it (the ones on the shrinking side lose the shift, the
 * others gain it). The moved window itself is excluded: it is adjusted
 * separately from its own four edges.
 */
static void
shift_vertical_line (TileflipRect *rects,
                     guint         n,
                     guint         moved,
                     gint          line_x,
                     gint          delta,
                     gint          gap,
                     gboolean     *out_changed)
{
  guint i;

  if (delta == 0)
    return;

  for (i = 0; i < n; i++)
    {
      if (i == moved)
        continue;

      /* Two independent ifs: a window can have its left edge on this
       * line and its right edge on another moved line at the same time. */
      if (near (rects[i].x, line_x, gap))
        {
          rects[i].x += delta;
          rects[i].width -= delta;
          out_changed[i] = TRUE;
        }

      if (near (rects[i].x + rects[i].width, line_x, gap))
        {
          rects[i].width += delta;
          out_changed[i] = TRUE;
        }
    }
}

/* Same for the horizontal line y == line_y. */
static void
shift_horizontal_line (TileflipRect *rects,
                       guint         n,
                       guint         moved,
                       gint          line_y,
                       gint          delta,
                       gint          gap,
                       gboolean     *out_changed)
{
  guint i;

  if (delta == 0)
    return;

  for (i = 0; i < n; i++)
    {
      if (i == moved)
        continue;

      if (near (rects[i].y, line_y, gap))
        {
          rects[i].y += delta;
          rects[i].height -= delta;
          out_changed[i] = TRUE;
        }

      if (near (rects[i].y + rects[i].height, line_y, gap))
        {
          rects[i].height += delta;
          out_changed[i] = TRUE;
        }
    }
}

gboolean
tileflip_reconcile_resize (TileflipRect        *rects,
                           guint                n,
                           guint                moved,
                           const TileflipRect  *user_rect,
                           const TileflipRect  *area,
                           gint                 min_width,
                           gint                 min_height,
                           gint                 gap,
                           gboolean            *out_changed)
{
  TileflipRect  a;
  gint          dl, dr, dt, db;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || moved < n, FALSE);
  g_return_val_if_fail (user_rect != NULL, FALSE);
  g_return_val_if_fail (area != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  if (n == 0)
    return FALSE;

  memset (out_changed, 0, n * sizeof (gboolean));

  a = rects[moved];

  if (rect_equal (&a, user_rect))
    return FALSE;

  /* The per-edge shifts requested by the user. */
  dl = user_rect->x - a.x;
  dr = (user_rect->x + user_rect->width) - (a.x + a.width);
  dt = user_rect->y - a.y;
  db = (user_rect->y + user_rect->height) - (a.y + a.height);

  /* Clamp to the available area: only extending beyond it is limited. */
  if (dl < 0)
    dl = MAX (dl, area->x - a.x);
  if (dt < 0)
    dt = MAX (dt, area->y - a.y);
  if (dr > 0)
    dr = MIN (dr, (area->x + area->width) - (a.x + a.width));
  if (db > 0)
    db = MIN (db, (area->y + area->height) - (a.y + a.height));

  /*
   * An edge that sits on the workarea boundary is special: there is no
   * window beyond it to hand the freed space to, so the neighbours
   * sharing that area edge must NOT follow the move — following would
   * detach them from the screen edge and leave a strip belonging to
   * nobody, so the tiling would stop filling the workarea (this is how
   * a window whose size hints clamp its slot used to leave a permanent
   * gap). Interior lines move as a whole, as before.
   */
  if (!near (a.x, area->x, gap))
    dl = clamp_shift (dl, vertical_line_slack (rects, n, moved, a.x, dl, min_width, gap));
  if (!near (a.x + a.width, area->x + area->width, gap))
    dr = clamp_shift (dr, vertical_line_slack (rects, n, moved, a.x + a.width, dr, min_width, gap));
  if (!near (a.y, area->y, gap))
    dt = clamp_shift (dt, horizontal_line_slack (rects, n, moved, a.y, dt, min_height, gap));
  if (!near (a.y + a.height, area->y + area->height, gap))
    db = clamp_shift (db, horizontal_line_slack (rects, n, moved, a.y + a.height, db, min_height, gap));

  /* Move the four boundary lines. */
  if (!near (a.x, area->x, gap))
    shift_vertical_line (rects, n, moved, a.x, dl, gap, out_changed);
  if (!near (a.x + a.width, area->x + area->width, gap))
    shift_vertical_line (rects, n, moved, a.x + a.width, dr, gap, out_changed);
  if (!near (a.y, area->y, gap))
    shift_horizontal_line (rects, n, moved, a.y, dt, gap, out_changed);
  if (!near (a.y + a.height, area->y + area->height, gap))
    shift_horizontal_line (rects, n, moved, a.y + a.height, db, gap, out_changed);

  /* The moved window itself: its edges sit on the four moved lines, and it
   * ends up between its old and requested rectangles, which both satisfy
   * the minimum, so it does too. */
  rects[moved].x = a.x + dl;
  rects[moved].width = a.width - dl + dr;
  rects[moved].y = a.y + dt;
  rects[moved].height = a.height - dt + db;
  out_changed[moved] = TRUE;

  return TRUE;
}

/*
 * Adopts the real geometry of a window the window manager persistently
 * refused to size as its slot asked. See tileflip-reconcile.h.
 */
gboolean
tileflip_reconcile_adopt (TileflipRect       *rects,
                          guint               n,
                          guint               adopted,
                          const TileflipRect *actual,
                          const TileflipRect *area,
                          gint                min_width,
                          gint                min_height,
                          gint                gap,
                          gboolean           *out_changed)
{
  TileflipRect a;
  gint         dl, dt, dr, db;
  gboolean     changed = FALSE;
  guint        i;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || adopted < n, FALSE);
  g_return_val_if_fail (actual != NULL, FALSE);
  g_return_val_if_fail (area != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  if (n == 0)
    return FALSE;

  a = rects[adopted];

  memset (out_changed, 0, n * sizeof (gboolean));

  /* Reality first: the window keeps exactly what the WM gave it. */
  rects[adopted] = *actual;

  /*
   * 1. Interior edges: the neighbour on the moved line absorbs the
   *    difference — the same redistribution a user resize gets.
   */
  dl = actual->x - a.x;
  dt = actual->y - a.y;
  dr = (actual->x + actual->width) - (a.x + a.width);
  db = (actual->y + actual->height) - (a.y + a.height);

  if (!near (a.x, area->x, gap))
    {
      dl = clamp_shift (dl, vertical_line_slack (rects, n, adopted, a.x,
                                                 dl, min_width, gap));
      shift_vertical_line (rects, n, adopted, a.x, dl, gap, out_changed);
    }

  if (!near (a.x + a.width, area->x + area->width, gap))
    {
      dr = clamp_shift (dr, vertical_line_slack (rects, n, adopted,
                                                 a.x + a.width, dr, min_width, gap));
      shift_vertical_line (rects, n, adopted, a.x + a.width, dr, gap, out_changed);
    }

  if (!near (a.y, area->y, gap))
    {
      dt = clamp_shift (dt, horizontal_line_slack (rects, n, adopted, a.y,
                                                   dt, min_height, gap));
      shift_horizontal_line (rects, n, adopted, a.y, dt, gap, out_changed);
    }

  if (!near (a.y + a.height, area->y + area->height, gap))
    {
      db = clamp_shift (db, horizontal_line_slack (rects, n, adopted,
                                                   a.y + a.height, db, min_height, gap));
      shift_horizontal_line (rects, n, adopted, a.y + a.height, db, gap, out_changed);
    }

  /*
   * 2. Area-boundary edges: a window sitting on the right or bottom
   *    workarea boundary that the window manager landed short of it would
   *    leave a strip no neighbour can take (the neighbours are on the
   *    other side). Re-anchor the window against that boundary; its
   *    interior edge then moves and the neighbour there absorbs the
   *    residue. The shifted line only makes the neighbour gain space, so
   *    no minimum can be violated and no slack is needed.
   *
   *    The left/top boundaries need no such handling: applications anchor
   *    their content at the top-left, so a window on the left or top edge
   *    keeps that edge in place and only its interior (right/bottom) edge
   *    falls short — already absorbed by the interior shift above.
   */
  if (near (a.x + a.width, area->x + area->width, gap)
      && !near (a.x, area->x, gap)
      && rects[adopted].x + rects[adopted].width < a.x + a.width)
    {
      gint target = (area->x + area->width) - rects[adopted].width;
      gint line = rects[adopted].x;

      if (target > line)
        {
          shift_vertical_line (rects, n, adopted, line, target - line,
                               gap, out_changed);
          rects[adopted].x = target;
        }
    }

  if (near (a.y + a.height, area->y + area->height, gap)
      && !near (a.y, area->y, gap)
      && rects[adopted].y + rects[adopted].height < a.y + a.height)
    {
      gint target = (area->y + area->height) - rects[adopted].height;
      gint line = rects[adopted].y;

      if (target > line)
        {
          shift_horizontal_line (rects, n, adopted, line, target - line,
                                 gap, out_changed);
          rects[adopted].y = target;
        }
    }

  if (!rect_equal (&a, &rects[adopted]))
    changed = TRUE;

  for (i = 0; i < n; i++)
    if (out_changed[i])
      changed = TRUE;

  /* The model must follow reality even when nothing was re-anchored. */
  out_changed[adopted] = TRUE;

  return changed;
}

/*
 * Length of the boundary ONE neighbour shares with @a on the given side
 * (0 left, 1 right, 2 above, 3 below), 0 when it does not qualify: the
 * neighbour must be adjacent on that side AND its perpendicular range must
 * fit inside @a's — a wider neighbour would swallow space that is not
 * @a's to give.
 */
static gint
side_shared_length (const TileflipRect *neighbour,
                    const TileflipRect *a,
                    gint                side,
                    gint                gap)
{
  const gint tol = TILEFLIP_RECONCILE_TOLERANCE_PX;

  switch (side)
    {
    case 0: /* left neighbour: right edge on a's left edge (gap apart) */
      if (near (neighbour->x + neighbour->width, a->x, gap)
          && overlaps_vertically (a, neighbour)
          && neighbour->y >= a->y - tol
          && neighbour->y + neighbour->height <= a->y + a->height + tol)
        return MIN (a->y + a->height, neighbour->y + neighbour->height)
               - MAX (a->y, neighbour->y);
      break;

    case 1: /* right neighbour: left edge on a's right edge (gap apart) */
      if (near (neighbour->x, a->x + a->width, gap)
          && overlaps_vertically (a, neighbour)
          && neighbour->y >= a->y - tol
          && neighbour->y + neighbour->height <= a->y + a->height + tol)
        return MIN (a->y + a->height, neighbour->y + neighbour->height)
               - MAX (a->y, neighbour->y);
      break;

    case 2: /* neighbour above: bottom edge on a's top edge (gap apart) */
      if (near (neighbour->y + neighbour->height, a->y, gap)
          && overlaps_horizontally (a, neighbour)
          && neighbour->x >= a->x - tol
          && neighbour->x + neighbour->width <= a->x + a->width + tol)
        return MIN (a->x + a->width, neighbour->x + neighbour->width)
               - MAX (a->x, neighbour->x);
      break;

    default: /* 3: neighbour below: top edge on a's bottom edge (gap apart) */
      if (near (neighbour->y, a->y + a->height, gap)
          && overlaps_horizontally (a, neighbour)
          && neighbour->x >= a->x - tol
          && neighbour->x + neighbour->width <= a->x + a->width + tol)
        return MIN (a->x + a->width, neighbour->x + neighbour->width)
               - MAX (a->x, neighbour->x);
      break;
    }

  return 0;
}

/*
 * Total length of the boundary the neighbours share with @a, for the
 * neighbours on the given side. 0 when no neighbour qualifies.
 */
static gint
shared_boundary_length (const TileflipRect *rects,
                         guint               n,
                         guint               moved,
                         const TileflipRect *a,
                         gint                side,
                         gint                gap)
{
  gint  total = 0;
  guint i;

  for (i = 0; i < n; i++)
    {
      if (i != moved)
        total += side_shared_length (&rects[i], a, side, gap);
    }

  return total;
}

gboolean
tileflip_reconcile_add (TileflipRect       *rects,
                        guint               n,
                        gint                min_width,
                        gint                min_height,
                        gint                gap,
                        TileflipRect       *out_new_rect,
                        guint              *out_split_index,
                        gboolean            *out_changed)
{
  gint  largest = -1;
  glong largest_area = 0;
  guint i;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_new_rect != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_split_index != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  memset (out_changed, 0, n * sizeof (gboolean));

  if (n == 0)
    return FALSE;

  /* The largest rectangle gives the space; ties go to the lowest index. */
  for (i = 0; i < n; i++)
    {
      glong area = (glong) rects[i].width * rects[i].height;

      if (largest < 0 || area > largest_area)
        {
          largest = (gint) i;
          largest_area = area;
        }
    }

  /* Split along the long axis, when the minimums allow it. The layout
   * spacing is kept between the donor and the newcomer. */
  if (rects[largest].width >= rects[largest].height
      && rects[largest].width >= 2 * min_width + gap)
    {
      gint half = rects[largest].width / 2;

      out_new_rect->x = rects[largest].x + half + gap / 2;
      out_new_rect->y = rects[largest].y;
      out_new_rect->width = rects[largest].width - half - gap / 2;
      out_new_rect->height = rects[largest].height;
      rects[largest].width = half - gap / 2;
    }
  else if (rects[largest].height >= 2 * min_height + gap)
    {
      gint half = rects[largest].height / 2;

      out_new_rect->x = rects[largest].x;
      out_new_rect->y = rects[largest].y + half + gap / 2;
      out_new_rect->width = rects[largest].width;
      out_new_rect->height = rects[largest].height - half - gap / 2;
      rects[largest].height = half - gap / 2;
    }
  else
    return FALSE;

  *out_split_index = (guint) largest;
  out_changed[largest] = TRUE;

  return TRUE;
}

gboolean
tileflip_reconcile_remove (TileflipRect        *rects,
                           guint                n,
                           guint                removed,
                           gint                 gap,
                           gboolean            *out_changed)
{
  gint best_side = -1;
  gint best_len = 0;
  gint side;
  guint i;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || removed < n, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  memset (out_changed, 0, n * sizeof (gboolean));

  if (n <= 1)
    return FALSE;

  /* The neighbour sharing the longest boundary swallows the freed space.
   * Exact ties go to the left, then above, then right, then below. */
  for (side = 0; side < 4; side++)
    {
      gint len = shared_boundary_length (rects, n, removed, &rects[removed],
                                         side, gap);

      if (len > best_len)
        {
          best_len = len;
          best_side = side;
        }
    }

  if (best_side < 0 || best_len <= 0)
    return FALSE;

  for (i = 0; i < n; i++)
    {
      const TileflipRect *a = &rects[removed];

      if (i == removed)
        continue;

      /* Only qualifying neighbours extend, each over its own stretch. */
      if (side_shared_length (&rects[i], a, best_side, gap) <= 0)
        continue;

      switch (best_side)
        {
        case 0: /* left neighbour extends right, over the gap and the rect */
          rects[i].width += a->width + gap;
          out_changed[i] = TRUE;
          break;

        case 1: /* right neighbour extends left, over the gap and the rect */
          rects[i].x = a->x;
          rects[i].width += a->width + gap;
          out_changed[i] = TRUE;
          break;

        case 2: /* neighbour above extends down, over the gap and the rect */
          rects[i].height += a->height + gap;
          out_changed[i] = TRUE;
          break;

        default: /* 3: neighbour below extends up, over the gap and the rect */
          rects[i].y = a->y;
          rects[i].height += a->height + gap;
          out_changed[i] = TRUE;
          break;
        }
    }

  return TRUE;
}

gboolean
tileflip_reconcile_move (TileflipRect        *rects,
                         guint                n,
                         guint                moved,
                         const TileflipRect  *user_rect,
                         gboolean            *out_changed)
{
  gint   cx, cy;
  guint  i, target = G_MAXUINT;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || moved < n, FALSE);
  g_return_val_if_fail (user_rect != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  if (n == 0)
    return FALSE;

  memset (out_changed, 0, n * sizeof (gboolean));

  if (rect_equal (&rects[moved], user_rect))
    return FALSE;

  /* Drop point: the centre of the moved window. */
  cx = user_rect->x + user_rect->width / 2;
  cy = user_rect->y + user_rect->height / 2;

  for (i = 0; i < n; i++)
    {
      if (i != moved && point_in (&rects[i], cx, cy))
        {
          target = i;
          break;
        }
    }

  if (target == G_MAXUINT)
    {
      /* Dropped outside the layout: snap back to the model. */
      out_changed[moved] = TRUE;
      return TRUE;
    }

  /* Swap the two windows. */
  {
    TileflipRect swap = rects[moved];

    rects[moved] = rects[target];
    rects[target] = swap;
  }

  out_changed[moved] = TRUE;
  out_changed[target] = TRUE;

  return TRUE;
}
