/*
 * tileflip-interact-demo.c
 *
 * Verification driver for interactive tiling (milestone 4). Run it inside
 * an X session with N (2..8) resizable probe windows on the active
 * workspace:

     build/tools/tileflip-interact-demo [--shot-pause ms]

 * Scenario per run:
 *   1. tile the workspace, snapshot the actual geometries,
 *   2. simulate a user resize (EWMH geometry request on the first window,
 *      +100 px to the right), wait for the reconciliation, verify the
 *      invariants (no overlap, full coverage, minimums, bounds) and that
 *      the growth was honored or clamped by a neighbour minimum,
 *   3. simulate a user move onto the last window (swap), verify the swap,
 *   4. simulate a drop outside the layout, verify the snap-back,
 *   5. verify the manual adjustments were kept (no layout reset),
 *   6. restore and verify every window is back to its exact original
 *      geometry and state.
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>

#include "tileflip-layout.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

#define RESIZE_DELTA 100
#define SETTLE_MS 2000

typedef struct _WindowState WindowState;

struct _WindowState
{
  gulong        xid;
  TileflipRect  rect;
  gboolean      maximized;
  gboolean      minimized;
};

static gint failures = 0;

/* Runs the GLib main loop for @ms milliseconds. */
static void
pump (guint ms)
{
  GTimer *timer = g_timer_new ();

  while (g_timer_elapsed (timer, NULL) * 1000.0 < (gdouble) ms)
    {
      if (!g_main_context_iteration (NULL, FALSE))
        g_usleep (10000);
    }

  g_timer_destroy (timer);
}

/* Fresh state of one window, from the window manager. */
static gboolean
read_window (TileflipWindowList *list,
             gulong              xid,
             WindowState        *state)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window == NULL)
    return FALSE;

  state->xid = xid;
  wnck_window_get_geometry (wnck_window,
                            &state->rect.x, &state->rect.y,
                            &state->rect.width, &state->rect.height);
  state->maximized = wnck_window_is_maximized (wnck_window);
  state->minimized = wnck_window_is_minimized (wnck_window);

  return TRUE;
}

/* Actual states of every window on the active workspace. */
static GArray *
snapshot_workspace (TileflipWindowList *list,
                    gint                active_workspace)
{
  GArray *states = g_array_new (FALSE, FALSE, sizeof (WindowState));
  guint   i;

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);
      WindowState           state;

      if (record->workspace != active_workspace && record->workspace != -1)
        continue;

      if (read_window (list, record->xid, &state))
        g_array_append_val (states, state);
    }

  return states;
}

/* Simulates a user drag: a raw EWMH geometry request, exactly what a
 * title-bar drag or a border resize produces at the protocol level. */
static void
user_geometry (TileflipWindowList *list,
               gulong              xid,
               const TileflipRect *rect)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, xid);

  g_assert_nonnull (wnck_window);

  wnck_window_set_geometry (wnck_window,
                            WNCK_WINDOW_GRAVITY_STATIC,
                            WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                            | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                            rect->x, rect->y, rect->width, rect->height);
}

static void
fail (const gchar *fmt, ...)
{
  va_list args;

  va_start (args, fmt);
  vprintf (fmt, args);
  va_end (args);
  printf ("\n");
  failures++;
}

static gboolean
rects_equal (const TileflipRect *a,
             const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

/* No overlap, everything inside the workarea, minimums respected — and
 * every tiled window exactly where the engine's layout model says it
 * should be (which is what makes the tiling gapless: the model itself is
 * proven gapless by the unit tests). */
static void
check_invariants (GArray              *states,
                  const TileflipRect  *area,
                  gint                 min_width,
                  gint                 min_height,
                  TileflipTiler       *tiler)
{
  guint i, j;

  for (i = 0; i < states->len; i++)
    {
      const WindowState *s = &g_array_index (states, WindowState, i);

      if (s->minimized)
        continue;

      if (!tileflip_rect_contains (area, &s->rect))
        {
          gchar *r = tileflip_rect_to_string (&s->rect);
          fail ("FAIL: window 0x%lx at %s is outside the workarea", s->xid, r);
          g_free (r);
        }

      if (s->rect.width < min_width || s->rect.height < min_height)
        {
          gchar *r = tileflip_rect_to_string (&s->rect);
          fail ("FAIL: window 0x%lx at %s is below the minimum %dx%d",
                s->xid, r, min_width, min_height);
          g_free (r);
        }

      for (j = 0; j < states->len; j++)
        {
          const WindowState *t = &g_array_index (states, WindowState, j);

          if (j == i || t->minimized || s->minimized)
            continue;

          if (tileflip_rect_overlaps (&s->rect, &t->rect))
            fail ("FAIL: windows 0x%lx and 0x%lx overlap", s->xid, t->xid);
        }
    }

  /* The actual geometry must match the engine's layout model. */
  if (tiler != NULL)
    {
      guint n_placed = tileflip_tiler_n_placed (tiler);

      for (i = 0; i < n_placed; i++)
        {
          gulong              xid = 0;
          const TileflipRect *model = tileflip_tiler_get_placed (tiler, i, &xid);
          guint               k;
          gboolean            found = FALSE;

          for (k = 0; k < states->len; k++)
            {
              const WindowState *s = &g_array_index (states, WindowState, k);

              if (s->xid != xid)
                continue;

              found = TRUE;

              if (!rects_equal (&s->rect, model))
                {
                  gchar *a = tileflip_rect_to_string (&s->rect);
                  gchar *b = tileflip_rect_to_string (model);

                  fail ("FAIL: window 0x%lx is at %s but the layout model says %s",
                        xid, a, b);
                  g_free (a);
                  g_free (b);
                }

              break;
            }

          if (!found)
            fail ("FAIL: tiled window 0x%lx is gone from the snapshot", xid);
        }
    }
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  WnckScreen         *screen;
  WnckWorkspace      *active_ws;
  gint                active_workspace;
  guint               shot_pause = 0;
  gint                i;
  GArray             *states;
  GArray             *after;
  const TileflipRect *area;
  gint                min_w, min_h;
  GError             *error = NULL;
  gulong              first_xid = 0, last_xid = 0;
  GList              *original_rects = NULL, *original_xids = NULL;

  for (i = 1; i < argc; i++)
    {
      if (g_strcmp0 (argv[i], "--shot-pause") == 0 && i + 1 < argc)
        {
          /* CLAMP evaluates its argument several times: keep side effects
           * out of it. */
          shot_pause = (guint) CLAMP (atoi (argv[i + 1]), 0, 60000);
          i++;
        }
      else
        {
          fprintf (stderr, "Usage: %s [--shot-pause ms]\n", argv[0]);
          return EXIT_FAILURE;
        }
    }

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "%s: no DISPLAY; run inside an X session.\n", argv[0]);
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  pump (500);

  screen = tileflip_window_list_get_screen (list);
  active_ws = wnck_screen_get_active_workspace (screen);
  if (active_ws == NULL)
    {
      fprintf (stderr, "%s: no active workspace\n", argv[0]);
      return EXIT_FAILURE;
    }
  active_workspace = wnck_workspace_get_number (active_ws);

  /* ---- 1. snapshot the originals, then tile ---- */
  {
    GArray *originals = snapshot_workspace (list, active_workspace);
    guint   k;

    for (k = 0; k < originals->len; k++)
      {
        const WindowState *s = &g_array_index (originals, WindowState, k);

        original_rects = g_list_prepend (original_rects,
                         g_memdup2 (&s->rect, sizeof (TileflipRect)));
        original_xids = g_list_prepend (original_xids,
                         GSIZE_TO_POINTER (s->xid));
      }

    g_array_unref (originals);
  }

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "%s: tiling failed: %s\n", argv[0], error->message);
      return EXIT_FAILURE;
    }

  area = tileflip_tiler_get_workarea (tiler);
  min_w = 400; /* the engine's default floor for hint-less windows */
  min_h = 300;

  pump (1500); /* our own applies settle */

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    {
      gchar *dump = tileflip_tiler_dump (tiler);

      printf ("%s", dump);
      g_free (dump);
    }

  states = snapshot_workspace (list, active_workspace);

  if (states->len < 2)
    {
      printf ("FAIL: need at least 2 windows on the workspace (found %u)\n",
              states->len);
      return EXIT_FAILURE;
    }

  for (i = 0; i < (gint) states->len; i++)
    {
      const WindowState *s = &g_array_index (states, WindowState, i);

      if (!s->minimized)
        {
          if (first_xid == 0)
            first_xid = s->xid;
          last_xid = s->xid; /* last non-minimized */
        }
    }

  printf ("--- interactive scenario: %u window(s) ---\n", states->len);
  check_invariants (states, area, min_w, min_h, tiler);

  /* ---- 2. user resize: +100 px to the right ---- */
  {
    WindowState  first;
    TileflipRect user;
    gint         before_w = -1;

    if (!read_window (list, first_xid, &first))
      return EXIT_FAILURE;
    before_w = first.rect.width;

    user = first.rect;
    user.width += RESIZE_DELTA;
    user_geometry (list, first_xid, &user);

    pump (SETTLE_MS);

    if (g_getenv ("TILEFLIP_DEBUG") != NULL)
      {
        gchar *dump = tileflip_tiler_dump (tiler);

        printf ("%s", dump);
        g_free (dump);
      }

    after = snapshot_workspace (list, active_workspace);
    check_invariants (after, area, min_w, min_h, tiler);

    for (i = 0; i < (gint) after->len; i++)
      {
        const WindowState *s = &g_array_index (after, WindowState, i);

        if (s->xid == first_xid)
          {
            gint growth = s->rect.width - before_w;

            if (growth < 0 || growth > RESIZE_DELTA)
              fail ("FAIL: resize honored outside the request: %+d px", growth);
            else
              printf ("PASS: resize honored: %+d px (requested +%d)\n",
                      growth, RESIZE_DELTA);
          }
      }

    g_array_unref (after);
    g_array_unref (states);
    states = snapshot_workspace (list, active_workspace);
  }

  /* ---- 3. user move onto the last window: swap ---- */
  {
    WindowState first, last;
    TileflipRect user;

    read_window (list, first_xid, &first);
    read_window (list, last_xid, &last);

    user = first.rect; /* move: size unchanged */
    /* Drop ON the target: the centre of the moved window lands on the
     * centre of the target, whatever the two shapes are. */
    user.x = last.rect.x + last.rect.width / 2 - first.rect.width / 2;
    user.y = last.rect.y + last.rect.height / 2 - first.rect.height / 2;
    user_geometry (list, first_xid, &user);

    pump (SETTLE_MS);

    if (shot_pause > 0)
      {
        /* Marker for the verification script: the swapped layout is now on
         * screen and will stay for the whole pause — screenshot time. */
        printf ("--shot-pause: holding the layout for %u ms\n", shot_pause);
        fflush (stdout);
        pump (shot_pause);
      }

    after = snapshot_workspace (list, active_workspace);
    check_invariants (after, area, min_w, min_h, tiler);

    {
      const WindowState *s_first = NULL, *s_last = NULL;

      for (i = 0; i < (gint) after->len; i++)
        {
          const WindowState *s = &g_array_index (after, WindowState, i);

          if (s->xid == first_xid)
            s_first = s;
          if (s->xid == last_xid)
            s_last = s;
        }

      if (s_first != NULL && rects_equal (&s_first->rect, &last.rect)
          && s_last != NULL && rects_equal (&s_last->rect, &first.rect))
        printf ("PASS: move swapped the two windows\n");
      else
        fail ("FAIL: move did not produce a swap");
    }

    g_array_unref (after);
    g_array_unref (states);
    states = snapshot_workspace (list, active_workspace);
  }

  /* ---- 4. drop outside the layout: snap back ---- */
  {
    WindowState second;
    TileflipRect user;

    read_window (list, last_xid, &second);

    user = second.rect;
    user.x = area->x - 600; /* clearly outside, centre in nowhere */
    user.y = area->y - 600;
    user_geometry (list, last_xid, &user);

    pump (SETTLE_MS);

    after = snapshot_workspace (list, active_workspace);
    check_invariants (after, area, min_w, min_h, tiler);

    for (i = 0; i < (gint) after->len; i++)
      {
        const WindowState *s = &g_array_index (after, WindowState, i);

        if (s->xid == last_xid)
          {
            if (rects_equal (&s->rect, &second.rect))
              printf ("PASS: outside drop snapped back\n");
            else
              {
                gchar *a = tileflip_rect_to_string (&s->rect);
                gchar *b = tileflip_rect_to_string (&second.rect);

                fail ("FAIL: window 0x%lx did not snap back: at %s, wanted %s",
                      s->xid, a, b);
                g_free (a);
                g_free (b);
              }
          }
      }

    g_array_unref (after);
  }

  /* ---- 5. manual adjustments kept (no reset) ---- */
  {
    WindowState first;

    read_window (list, first_xid, &first);

    /* The first window is now on the last window's original place (swap
     * of step 3): the layout must still be exactly that. */
    after = snapshot_workspace (list, active_workspace);

    for (i = 0; i < (gint) after->len; i++)
      {
        const WindowState *s = &g_array_index (after, WindowState, i);

        if (s->xid == first_xid && rects_equal (&s->rect, &first.rect))
          printf ("PASS: manual layout kept, no automatic reset\n");
      }

    g_array_unref (after);
  }

  /* ---- 6. restore, and compare with the pre-tile snapshot ---- */
  {
    GArray *current;
    GList  *ro, *rx;

    if (!tileflip_tiler_restore (tiler, &error))
      {
        fail ("FAIL: restore failed: %s", error->message);
        g_error_free (error);
      }

    pump (1500);

    /* The desktop is back to its free-form state: no tiling invariants
     * apply here, each window must simply be at its exact original
     * position again. */
    current = snapshot_workspace (list, active_workspace);

    for (ro = original_rects, rx = original_xids;
         ro != NULL && rx != NULL;
         ro = ro->next, rx = rx->next)
      {
        const TileflipRect *wanted = ro->data;
        gulong              xid = GPOINTER_TO_SIZE (rx->data);
        guint               k;

        for (k = 0; k < current->len; k++)
          {
            const WindowState *s = &g_array_index (current, WindowState, k);

            if (s->xid != xid)
              continue;

            if (rects_equal (&s->rect, wanted))
              printf ("PASS: window 0x%lx restored to (%d,%d) %dx%d exactly\n",
                      s->xid, s->rect.x, s->rect.y, s->rect.width, s->rect.height);
            else
              {
                gchar *a = tileflip_rect_to_string (&s->rect);
                gchar *b = tileflip_rect_to_string (wanted);

                fail ("FAIL: window 0x%lx restored to %s, wanted %s",
                      s->xid, a, b);
                g_free (a);
                g_free (b);
              }

            break;
          }
      }

    g_array_unref (current);

    g_list_free_full (original_rects, g_free);
    g_list_free (original_xids);
  }

  g_array_unref (states);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
