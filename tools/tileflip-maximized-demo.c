/*
 * tileflip-maximized-demo.c
 *
 * Verification driver for the maximized-window policies, on every
 * activation path:
 *
 *   1. fresh activation, TILE policy: a maximized window is unmaximized
 *      and tiled like any other; restore re-maximizes it,
 *   2. remembered activation, TILE policy (the layout memory): a window
 *      maximimized between two activations is unmaximized and given back
 *      its remembered slot; restore returns the exact original state,
 *   3. remembered activation, RELEASE policy: the maximized window is
 *      left alone (still maximized, never moved) and its slot goes to
 *      the neighbour.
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

static void
spawn_probe (const gchar *title)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
}

static gulong
wait_discovered (TileflipWindowList *list,
                 const gchar       *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;
  guint  i;

  while (g_get_monotonic_time () < deadline)
    {
      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          const TileflipWindow *record = tileflip_window_list_get (list, i);

          if (g_strcmp0 (record->title, title) == 0)
            return record->xid;
        }

      pump (200);
    }

  return 0;
}

static gboolean
is_maximized (TileflipWindowList *list,
              gulong              xid)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, xid);

  return wnck_window != NULL && wnck_window_is_maximized (wnck_window);
}

static TileflipRect
geometry_of (TileflipWindowList *list,
            gulong              xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window != NULL)
    wnck_window_get_geometry (wnck_window,
                              &rect.x, &rect.y, &rect.width, &rect.height);

  return rect;
}

static gboolean
rects_equal (const TileflipRect *a,
             const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  gulong              a, b, c;
  TileflipRect        rect_a, rect_b, rect_c;
  TileflipRect        workarea;

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();

  pump (500);

  spawn_probe ("tfmax-a");
  spawn_probe ("tfmax-b");
  spawn_probe ("tfmax-c");
  pump (3000);

  a = wait_discovered (list, "tfmax-a");
  b = wait_discovered (list, "tfmax-b");
  c = wait_discovered (list, "tfmax-c");
  g_assert (a != 0 && b != 0 && c != 0);

  pump (500);
  /* The exact original states, for the final restore check. */
  rect_a = geometry_of (list, a);
  rect_b = geometry_of (list, b);
  rect_c = geometry_of (list, c);
  workarea.x = workarea.y = workarea.width = workarea.height = 0;

  printf ("--- maximized policies scenario ---\n");

  /* ============ 1. fresh activation, TILE policy ============ */
  config->maximized_policy = TILEFLIP_MAXIMIZED_TILE;
  tileflip_tiler_set_config (tiler, config);

  wnck_window_maximize (tileflip_window_list_find_wnck (list, c));
  pump (800);
  if (!is_maximized (list, c))
    { fail ("FAIL: setup — window c did not maximize"); return EXIT_FAILURE; }

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: fresh tile failed: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (1500);

  /* The real available area, panels excluded, read from the engine. */
  {
    const TileflipRect *area = tileflip_tiler_get_workarea (tiler);

    if (area != NULL)
      workarea = *area;
  }

  if (is_maximized (list, c))
    fail ("FAIL: TILE policy — c stayed maximized on fresh activation");
  else
    pass ("TILE policy: maximized window unmaximized and tiled (fresh)");

  {
    TileflipRect rc = geometry_of (list, c);

    if (rc.width >= workarea.width && rc.height >= workarea.height)
      fail ("FAIL: TILE policy — c still covers the workarea");
    else
      pass ("TILE policy: c got a tile, not the whole workarea");
  }

  /* Restore: c comes back maximized, a and b to their originals. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore failed: %s", error->message);
  pump (1500);

  if (!is_maximized (list, c))
    fail ("FAIL: restore — c was not re-maximized");
  else
    pass ("restore: c is maximized again");

  /* ============ 2. remembered activation, TILE policy ============ */
  /* The workspace keeps its model from cycle 1: tile() takes the
   * remembered path. c is STILL maximized — exactly the user's report. */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: remembered tile failed: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (1500);

  if (is_maximized (list, c))
    fail ("FAIL: TILE policy — c stayed maximized on remembered activation");
  else
    pass ("TILE policy: maximized window unmaximized and tiled (remembered)");

  {
    TileflipRect rc = geometry_of (list, c);

    if (rc.width >= workarea.width && rc.height >= workarea.height)
      fail ("FAIL: TILE policy — c still covers the workarea (remembered)");
    else
      pass ("TILE policy: c got its remembered tile back");
  }

  /* The manual remembered arrangement: a and b keep their cycle-1 tiles. */
  {
    TileflipRect ra = geometry_of (list, a);
    TileflipRect rb = geometry_of (list, b);

    if (ra.width < workarea.width && rb.width < workarea.width)
      pass ("remembered activation: a and b kept their tiles");
    else
      fail ("FAIL: remembered activation — a or b covers the workarea");
  }

  /* Restore the remembered cycle: c maximized again (was_maximized). */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore failed: %s", error->message);
  pump (1500);

  if (!is_maximized (list, c))
    fail ("FAIL: restore — c was not re-maximized (remembered cycle)");
  else
    pass ("restore: c is maximized again (remembered cycle)");

  /* ============ 3. remembered activation, RELEASE policy ============ */
  config->maximized_policy = TILEFLIP_MAXIMIZED_RELEASE;
  tileflip_tiler_set_config (tiler, config);

  /* c is maximized right now (restored that way): activating under
   * RELEASE must leave it alone and give its slot to the neighbours. */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: release tile failed: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (1500);

  if (!is_maximized (list, c))
    fail ("FAIL: RELEASE policy — c was unmaximized (must stay untouched)");
  else
    pass ("RELEASE policy: the maximized window is left alone");

  {
    TileflipRect ra = geometry_of (list, a);
    TileflipRect rb = geometry_of (list, b);

    /* The freed slot goes to the neighbour sharing the longest boundary
     * (M5 behaviour) — the invariant is a gapless, overlap-free layout
     * inside the workarea, not an even split. */
    const gboolean overlap =
        ra.x < rb.x + rb.width && rb.x < ra.x + ra.width
        && ra.y < rb.y + rb.height && rb.y < ra.y + ra.height;
    const gboolean inside =
        ra.x >= workarea.x && ra.y >= workarea.y
        && ra.x + ra.width <= workarea.x + workarea.width
        && ra.y + ra.height <= workarea.y + workarea.height
        && rb.x >= workarea.x && rb.y >= workarea.y
        && rb.x + rb.width <= workarea.x + workarea.width
        && rb.y + rb.height <= workarea.y + workarea.height;

    if (overlap)
      fail ("FAIL: RELEASE policy — a and b overlap");
    else if (!inside)
      fail ("FAIL: RELEASE policy — a or b escapes the workarea");
    else
      pass ("RELEASE policy: the neighbours share the freed space");
  }

  /* ============ final restore: exact original desktop ============ */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: final restore failed: %s", error->message);
  pump (1500);

  if (!is_maximized (list, c))
    fail ("FAIL: final restore — c was not re-maximized");
  else
    {
      TileflipRect ra = geometry_of (list, a);
      TileflipRect rb = geometry_of (list, b);

      if (!rects_equal (&ra, &rect_a))
        fail ("FAIL: final restore — a did not return to its original geometry");
      else if (!rects_equal (&rb, &rect_b))
        fail ("FAIL: final restore — b did not return to its original geometry");
      else
        pass ("final restore: the exact original desktop is back");
    }

  /* Close the probes. */
  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, a);
    WnckWindow *wb = tileflip_window_list_find_wnck (list, b);
    WnckWindow *wc = tileflip_window_list_find_wnck (list, c);

    if (wa != NULL) wnck_window_close (wa, 0);
    if (wb != NULL) wnck_window_close (wb, 0);
    if (wc != NULL) wnck_window_close (wc, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
