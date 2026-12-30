/*
 * tileflip-gapresize-demo.c
 *
 * Reproduction driver: resizing a tiled window while a SPACING is set.
 * The interactive reconciliation assumes neighbouring edges touch
 * (shared boundary lines): with a gap, the two sides of the gap are
 * `gap` px apart and the dragged edge's line-shift never reaches the
 * neighbour — the resize corrupts the layout instead of redistributing.
 *
 * Scenario (3 windows, equal split, gap 24):
 *   1. tile, check the 24 px gaps,
 *   2. resize window A's right edge by +100 (a user gesture),
 *   3. after settle: A grew ~100, B shrank ~100, C untouched, the gaps
 *      are preserved, no overlap.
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

#include "tileflip-config.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

#define GAP 24
#define DRAG 100
#define TOLERANCE 8

static gint failures = 0;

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

static void
pass (const gchar *what)
{
  printf ("PASS: %s\n", what);
}

/* printf-style pass, for the few messages with a value. */
static void
passf (const gchar *fmt, ...)
{
  va_list args;

  va_start (args, fmt);
  vprintf (fmt, args);
  va_end (args);
  printf ("\n");
}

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

static gulong
wait_discovered (TileflipWindowList *list, const gchar *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (g_get_monotonic_time () < deadline)
    {
      guint i;

      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          const TileflipWindow *r = tileflip_window_list_get (list, i);

          if (g_strcmp0 (r->title, title) == 0)
            return r->xid;
        }
      pump (200);
    }
  return 0;
}

static TileflipRect
geometry_of (TileflipWindowList *list, gulong xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *w = tileflip_window_list_find_wnck (list, xid);

  if (w != NULL)
    wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);
  return rect;
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  gulong              a, b, c;
  TileflipRect        ra, rb, rc, before_a, before_b, before_c;

  (void) argc; (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  config->gap = GAP;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfgr-a", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfgr-b", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfgr-c", NULL);
  pump (2500);

  a = wait_discovered (list, "tfgr-a");
  b = wait_discovered (list, "tfgr-b");
  c = wait_discovered (list, "tfgr-c");
  g_assert (a && b && c);

  printf ("--- resize with spacing %d ---\n", GAP);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  /* Order-agnostic: identify the left/middle/right slots by position. */
  {
    gulong ids[3] = { a, b, c };
    TileflipRect g[3];
    guint i, j;

    for (i = 0; i < 3; i++)
      g[i] = geometry_of (list, ids[i]);
    for (i = 0; i < 3; i++)
      for (j = i + 1; j < 3; j++)
        if (g[j].x < g[i].x)
          {
            TileflipRect t = g[i]; g[i] = g[j]; g[j] = t;
            gulong id = ids[i]; ids[i] = ids[j]; ids[j] = id;
          }

    before_a = g[0]; before_b = g[1]; before_c = g[2];
    a = ids[0]; b = ids[1]; c = ids[2];
  }

  printf ("  left %dx%d, mid %dx%d, right %dx%d\n",
          before_a.width, before_a.height,
          before_b.width, before_b.height,
          before_c.width, before_c.height);

  /* The user drags the LEFT window's right edge into the middle one. */
  {
    WnckWindow *w = tileflip_window_list_find_wnck (list, a);

    wnck_window_set_geometry (w, WNCK_WINDOW_GRAVITY_STATIC,
                              WNCK_WINDOW_CHANGE_WIDTH,
                              before_a.x, before_a.y,
                              before_a.width + DRAG, before_a.height);
  }
  pump (2500); /* gesture settle (~300 ms) + reconciliation */

  ra = geometry_of (list, a);
  rb = geometry_of (list, b);
  rc = geometry_of (list, c);

  printf ("  left %dx%d -> %dx%d, mid %dx%d -> %dx%d\n",
          before_a.width, before_a.height, ra.width, ra.height,
          before_b.width, before_b.height, rb.width, rb.height);

  /* The left window grew by the drag. */
  if (abs (ra.width - (before_a.width + DRAG)) <= TOLERANCE)
    passf ("PASS: the left window grew by the requested %d px\n", DRAG);
  else
    fail ("FAIL: left width %d, wanted ~%d", ra.width, before_a.width + DRAG);

  /* The middle one gave the space: shifted right, shrunk by the drag. */
  if (abs (rb.width - (before_b.width - DRAG)) <= TOLERANCE
      && abs (rb.x - (before_b.x + DRAG)) <= TOLERANCE)
    passf ("PASS: the middle window shifted and shrank by %d px\n", DRAG);
  else
    fail ("FAIL: middle window %dx%d at x=%d, wanted ~%dx%d at x=%d",
          rb.width, rb.height, rb.x,
          before_b.width - DRAG, rb.height, before_b.x + DRAG);

  /* The right one untouched. */
  if (rc.width == before_c.width && rc.x == before_c.x)
    pass ("the right window untouched");
  else
    fail ("FAIL: the right window moved");

  /* The spacing is preserved on both shared boundaries. */
  {
    gint spacing_lm = rb.x - (ra.x + ra.width);
    gint spacing_mr = rc.x - (rb.x + rb.width);

    if (abs (spacing_lm - GAP) <= TOLERANCE && abs (spacing_mr - GAP) <= TOLERANCE)
      passf ("PASS: the %d px spacing is preserved on both boundaries\n", GAP);
    else
      fail ("FAIL: spacings now %d px and %d px", spacing_lm, spacing_mr);
  }

  /* No overlap anywhere. */
  if (ra.x + ra.width <= rb.x + TOLERANCE
      && rb.x + rb.width <= rc.x + TOLERANCE)
    pass ("no overlap");
  else
    fail ("FAIL: the windows overlap after the resize");

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, a);
    WnckWindow *wb = tileflip_window_list_find_wnck (list, b);
    WnckWindow *wc = tileflip_window_list_find_wnck (list, c);

    if (wa) wnck_window_close (wa, 0);
    if (wb) wnck_window_close (wb, 0);
    if (wc) wnck_window_close (wc, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
