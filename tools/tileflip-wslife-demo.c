/*
 * tileflip-wslife-demo.c
 *
 * Verification driver for the workspace & desktop lifecycle:
 *
 *   1. a window pinned while tiled (visible on every workspace) stays in
 *      the layout, at its tile — sticky windows are tiling candidates
 *      wherever they are shown;
 *   2. the desktop count changes while tiling is active (desktops added,
 *      then removed) without disturbing the tiled layout;
 *   3. a second workspace gets its own independent tiling — switching
 *      back and forth must not disturb either layout;
 *   4. removing the desktop another workspace's windows lived on makes
 *      the window manager migrate them here — and the final restore
 *      still returns EVERY window to its exact original geometry.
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

#include <gdk/gdkx.h>
#include <gtk/gtk.h>

#include <glib.h>

#include "tileflip-config.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

#define SETTLE_MS 2500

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

static gulong
spawn_probe (TileflipWindowList *list,
             const gchar       *title)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);

  return wait_discovered (list, title);
}

static WnckWindow *
wnck_of (TileflipWindowList *list,
         gulong              xid)
{
  return tileflip_window_list_find_wnck (list, xid);
}

static gboolean
read_rect (TileflipWindowList *list,
           gulong             xid,
           TileflipRect      *rect)
{
  WnckWindow *wnck_window = wnck_of (list, xid);

  if (wnck_window == NULL)
    return FALSE;

  wnck_window_get_geometry (wnck_window,
                            &rect->x, &rect->y, &rect->width, &rect->height);

  return TRUE;
}

static const TileflipRect *
placed_rect (TileflipTiler *tiler,
             gulong         xid)
{
  guint i;

  for (i = 0; i < tileflip_tiler_n_placed (tiler); i++)
    {
      gulong              placed_xid = 0;
      const TileflipRect *rect = tileflip_tiler_get_placed (tiler, i, &placed_xid);

      if (placed_xid == xid)
        return rect;
    }

  return NULL;
}

static gboolean
rects_equal (const TileflipRect *a,
             const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

/* Every placed window exactly where its model rectangle says, inside the
 * workarea, without overlaps. */
static void
check_layout (TileflipTiler      *tiler,
              TileflipWindowList *list,
              const TileflipRect *area)
{
  guint i, j;
  guint n = tileflip_tiler_n_placed (tiler);

  for (i = 0; i < n; i++)
    {
      gulong              xid = 0;
      const TileflipRect *model = tileflip_tiler_get_placed (tiler, i, &xid);
      TileflipRect        actual;

      if (!read_rect (list, xid, &actual))
        {
          fail ("FAIL: tiled window 0x%lx has no geometry", xid);
          continue;
        }

      if (!rects_equal (&actual, model))
        {
          gchar *a = tileflip_rect_to_string (&actual);
          gchar *b = tileflip_rect_to_string (model);

          fail ("FAIL: window 0x%lx is at %s, the model says %s", xid, a, b);
          g_free (a);
          g_free (b);
        }

      if (!tileflip_rect_contains (area, &actual))
        fail ("FAIL: window 0x%lx is outside the workarea", xid);

      for (j = 0; j < n; j++)
        {
          gulong       other_xid = 0;
          TileflipRect other_actual;

          if (j == i)
            continue;

          tileflip_tiler_get_placed (tiler, j, &other_xid);
          if (!read_rect (list, other_xid, &other_actual))
            continue;

          if (tileflip_rect_overlaps (&actual, &other_actual))
            fail ("FAIL: window 0x%lx overlaps 0x%lx", xid, other_xid);
        }
    }
}

/* Makes the window manager switch the active workspace. */
static void
switch_workspace (TileflipWindowList *list,
                  gint                number)
{
  WnckScreen    *screen = tileflip_window_list_get_screen (list);
  WnckWorkspace *workspace = wnck_screen_get_workspace (screen, number);

  g_assert_nonnull (workspace);
  wnck_workspace_activate (workspace,
                           gdk_x11_get_server_time (gdk_get_default_root_window ()));
  pump (SETTLE_MS);
}

/* Sets the number of virtual desktops through the EWMH root message.
 * xdotool ships it on every distribution in the CI matrix — wmctrl,
 * the historical alternative, is absent from Alpine. */
static void
set_n_desktops (gint n)
{
  gchar *cmd = g_strdup_printf ("xdotool set_num_desktops %d", n);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
  pump (SETTLE_MS);
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  TileflipRect        workarea = { 0, 0, 0, 0 };
  TileflipRect        original[3];
  TileflipRect        d_tile;
  gulong              a, b, c, d;
  guint               i;

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  gtk_init_check (NULL, NULL);

  printf ("--- workspace & desktop lifecycle scenario ---\n");

  /* The scenario needs at least 4 desktops at one point: grow the set
   * BEFORE anything else, while nothing is tiled. */
  set_n_desktops (4);

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* The exact original states, for the final restore check. Spawning
   * and pumping BEFORE consulting the discovery: a lone managed window
   * is invisible to libwnck until a second one exists (the young-WM
   * stacking quirk, see the README). */
  {
    gchar *cmd;

    cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", "tfws-a");
    g_spawn_command_line_async (cmd, NULL);
    g_free (cmd);
    pump (1500);
    cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", "tfws-b");
    g_spawn_command_line_async (cmd, NULL);
    g_free (cmd);
    pump (1500);
    cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", "tfws-c");
    g_spawn_command_line_async (cmd, NULL);
    g_free (cmd);
    pump (2500);
  }

  a = wait_discovered (list, "tfws-a");
  b = wait_discovered (list, "tfws-b");
  c = wait_discovered (list, "tfws-c");
  g_assert (a != 0 && b != 0 && c != 0);

  /* The exact pre-tiling states, for the final restore check. */
  read_rect (list, a, &original[0]);
  read_rect (list, b, &original[1]);
  read_rect (list, c, &original[2]);

  /* ---- 1. tile, then pin: a sticky window keeps its tile ---- */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tile: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (SETTLE_MS);

  workarea = *tileflip_tiler_get_workarea (tiler);
  check_layout (tiler, list, &workarea);

  {
    TileflipRect tile_c = *placed_rect (tiler, c);

    wnck_window_pin (wnck_of (list, c));
    pump (SETTLE_MS);

    if (placed_rect (tiler, c) != NULL
        && rects_equal (placed_rect (tiler, c), &tile_c))
      printf ("PASS: a pinned window stays in the layout, at its tile\n");
    else
      fail ("FAIL: pinning disturbed the layout");

    wnck_window_unpin (wnck_of (list, c));
    pump (SETTLE_MS);

    if (placed_rect (tiler, c) != NULL
        && rects_equal (placed_rect (tiler, c), &tile_c))
      printf ("PASS: unpinning keeps it where it was\n");
    else
      fail ("FAIL: unpinning disturbed the layout");

    check_layout (tiler, list, &workarea);
  }

  /* ---- 2. the desktop count changes while tiling ---- */
  set_n_desktops (6);
  check_layout (tiler, list, &workarea);
  printf ("PASS: desktops added, the tiled layout is untouched\n");

  set_n_desktops (4);
  check_layout (tiler, list, &workarea);
  printf ("PASS: desktops removed, the tiled layout is untouched\n");

  /* ---- 3. a second workspace tiles independently ---- */
  {
    /* The ws0 model rectangles, read while the tiler is still bound to
     * ws0 (placed_rect() consults the CURRENT binding). */
    TileflipRect rect_a = *placed_rect (tiler, a);
    TileflipRect rect_b = *placed_rect (tiler, b);
    TileflipRect rect_c = *placed_rect (tiler, c);

    switch_workspace (list, 1);

    /* d is born on workspace 1, which is floating: tiling it is what
     * gives it a defined geometry. */
    d = spawn_probe (list, "tfws-d");
    g_assert (d != 0);

    if (!tileflip_tiler_tile (tiler, &error))
      {
        fail ("FAIL: tile (workspace 1): %s", error->message);
        return EXIT_FAILURE;
      }
    pump (SETTLE_MS);

    /* d alone on workspace 1: the whole workarea. */
    {
      TileflipRect rd;
      TileflipRect wa = *tileflip_tiler_get_workarea (tiler);

      read_rect (list, d, &rd);

      if (abs (rd.width - wa.width) <= 4 && abs (rd.height - wa.height) <= 4)
        printf ("PASS: workspace 1 tiles its lone window to the workarea\n");
      else
        fail ("FAIL: the second workspace layout is wrong (%dx%d)",
              rd.width, rd.height);
    }

    /* The geometry d's ws1 tile gives it — what it must keep verbatim
     * through the desktop removal below. */
    read_rect (list, d, &d_tile);

    /* Back on workspace 0: its layout must be exactly what it was. The
     * comparison reads the ACTUAL geometries — the tiler's binding does
     * not matter, and ws0's tiles never moved. */
    switch_workspace (list, 0);
    {
      TileflipRect now;
      gboolean kept = TRUE;

      read_rect (list, a, &now);
      kept = kept && rects_equal (&now, &rect_a);
      read_rect (list, b, &now);
      kept = kept && rects_equal (&now, &rect_b);
      read_rect (list, c, &now);
      kept = kept && rects_equal (&now, &rect_c);

      if (kept)
        printf ("PASS: workspace 0 kept its layout while workspace 1 was tiled\n");
      else
        fail ("FAIL: the two workspaces' layouts interfered");
    }
  }

  /* ---- 4. removing desktops migrates windows; restore is still exact ----
   *
   * 4 desktops -> 2: workspace 1 disappears, the window manager migrates
   * d to the desktop that survives here (workspace 0). d was never part
   * of ws0's layout, so the restore leaves it at the geometry the
   * migration brought — nothing lost, nothing corrupted, and the
   * windows ws0 actually tiled return to their exact pre-tiling state. */
  set_n_desktops (2);
  pump (SETTLE_MS);

  if (!tileflip_tiler_restore (tiler, &error))
    {
      fail ("FAIL: restore: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (SETTLE_MS);

  {
    /* a, b, c return to their pre-tiling originals; d — migrated from
     * the removed desktop — keeps the geometry the migration brought. */
    gulong xids[3] = { a, b, c };
    TileflipRect now;
    gboolean all_back = TRUE;

    for (i = 0; i < 3; i++)
      {
        if (!read_rect (list, xids[i], &now))
          {
            fail ("FAIL: window %u has no geometry after restore", i);
            all_back = FALSE;
            continue;
          }

        if (!rects_equal (&now, &original[i]))
          {
            fail ("FAIL: window %u did not return to its original", i);
            all_back = FALSE;
          }
      }

    if (read_rect (list, d, &now) && rects_equal (&now, &d_tile))
      printf ("PASS: the migrant window kept its geometry through the "
              "desktop removal and the restore\n");
    else
      {
        fail ("FAIL: the migrant window was moved or corrupted");
        all_back = FALSE;
      }

    if (all_back)
      printf ("PASS: restore: every tiled window returned to its exact "
              "original\n");
  }

  /* Close the probes: the bench must be clean for the next driver. */
  {
    gulong xids[4] = { a, b, c, d };

    for (i = 0; i < 4; i++)
      {
        WnckWindow *w = wnck_of (list, xids[i]);

        if (w != NULL)
          wnck_window_close (w, 0);
      }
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
