/*
 * tileflip-flow-demo.c
 *
 * Verification driver for the automatic window lifecycle (milestone 5).
 * Run it from the project root on an isolated Xvfb + Xfwm4 display; it
 * spawns its own probe windows:

     build/tools/tileflip-flow-demo

 * Scenario:
 *   1. spawn 3 windows, tile, snapshot the originals,
 *   2. open a window  -> it is integrated (largest window halved),
 *   3. close it       -> its space is swallowed by a neighbour, the other
 *                        windows keep their exact place (adjustments kept),
 *   4. minimize a window -> it leaves the layout untouched,
 *   5. restore it      -> re-integrated,
 *   6. move it to another workspace -> leaves the layout,
 *   7. move it back    -> re-integrated,
 *   8. fullscreen it   -> excluded; unfullscreen -> re-integrated,
 *   9. manual resize   -> still reconciled among lifecycle events,
 *  10. workarea change (fake dock strut) -> full relayout; strut removed
 *      -> relayout back,
 *  11. disable tiling -> every still-open window is back at its exact
 *      original desktop position.
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>

#include "tileflip-layout.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

#define SETTLE_MS 2500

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

/* Waits until the discovery layer sees a window with @title; returns its
 * XID, or 0 on timeout. Only usable when other managed windows already
 * exist: a lone managed window is invisible to libwnck (see the README
 * limitations). */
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

/* Spawns a probe window and returns its XID once discovered. */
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

/* Reads the actual geometry of a window from the WM. */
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

/* The model rectangle of a placed window, or NULL. */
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

/* The layout must be gapless and every window exactly where the model
 * says — checked against the workarea of the last tile()/relayout(). */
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

          if (read_rect (list, other_xid, &other_actual)
              && tileflip_rect_overlaps (&actual, &other_actual))
            fail ("FAIL: windows 0x%lx and 0x%lx overlap", xid, other_xid);
        }
    }
}

/* A snapshot of the current model, to check what a lifecycle event changed. */
static void
debug_dump (const gchar         *step,
            TileflipTiler       *tiler,
            TileflipWindowList  *list)
{
  guint i;

  if (g_getenv ("TILEFLIP_DEBUG") == NULL)
    return;

  printf ("[%s]\n", step);

  for (i = 0; i < tileflip_tiler_n_placed (tiler); i++)
    {
      gulong              xid = 0;
      const TileflipRect *model = tileflip_tiler_get_placed (tiler, i, &xid);
      TileflipRect        actual;
      gchar              *m, *a;

      read_rect (list, xid, &actual);
      m = tileflip_rect_to_string (model);
      a = tileflip_rect_to_string (&actual);

      printf ("  0x%lx model %s actual %s %s\n", xid, m, a,
              rects_equal (model, &actual) ? "" : " <-- DIVERGENT");

      g_free (m);
      g_free (a);
    }
}

typedef struct
{
  gulong       xid;
  TileflipRect rect;
} ModelSnapshot;

static GArray *
snapshot_model (TileflipTiler *tiler)
{
  GArray *snap = g_array_new (FALSE, FALSE, sizeof (ModelSnapshot));
  guint   i;

  for (i = 0; i < tileflip_tiler_n_placed (tiler); i++)
    {
      ModelSnapshot entry;

      tileflip_tiler_get_placed (tiler, i, &entry.xid);
      entry.rect = *tileflip_tiler_get_placed (tiler, i, NULL);

      g_array_append_val (snap, entry);
    }

  return snap;
}

/* Windows of the snapshot (except @exceptions) must keep their exact rect.
 * Returns the number of windows whose rect changed (the caller can require
 * exactly one, e.g. the swallower of a removal). */
static guint
check_preserved (GArray          *before,
                 TileflipTiler    *tiler,
                 gulong            exception1,
                 gulong            exception2)
{
  guint i;
  guint changed = 0;

  for (i = 0; i < before->len; i++)
    {
      const ModelSnapshot *entry = &g_array_index (before, ModelSnapshot, i);
      const TileflipRect  *now;

      if (entry->xid == exception1 || entry->xid == exception2)
        continue;

      now = placed_rect (tiler, entry->xid);

      if (now == NULL)
        continue; /* legitimately removed by the lifecycle event */

      if (!rects_equal (now, &entry->rect))
        {
          gchar *a = tileflip_rect_to_string (now);
          gchar *b = tileflip_rect_to_string (&entry->rect);

          fail ("FAIL: window 0x%lx moved to %s but should have stayed at %s",
                entry->xid, a, b);
          g_free (a);
          g_free (b);
          changed++;
        }
    }

  return changed;
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  GError             *error = NULL;
  gulong              a = 0, b = 0, c = 0, late = 0, dock = 0;
  TileflipRect        original_a, original_b, original_c, original_late;
  const TileflipRect *area;
  GArray              *model;
  TileflipRect        user;
  TileflipRect        rect;

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  pump (500);

  /* ---- 1. spawn 3 windows, then tile ----
   * The probes are spawned and mapped BEFORE any discovery is consulted:
   * a lone managed window is invisible to libwnck (see spawn_probe). */
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfprobe-1", NULL);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfprobe-2", NULL);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfprobe-3", NULL);
  pump (3000);

  a = wait_discovered (list, "tfprobe-1");
  b = wait_discovered (list, "tfprobe-2");
  c = wait_discovered (list, "tfprobe-3");
  g_assert (a != 0 && b != 0 && c != 0);

  read_rect (list, a, &original_a);
  read_rect (list, b, &original_b);
  read_rect (list, c, &original_c);

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "tiling failed: %s\n", error->message);
      return EXIT_FAILURE;
    }

  pump (2000);
  area = tileflip_tiler_get_workarea (tiler);
  printf ("--- lifecycle scenario: 3 windows tiled ---\n");
  check_layout (tiler, list, area);

  /* ---- 2. a window opens: integrated ---- */
  {
    late = spawn_probe (list, "tfprobe-late");
    g_assert (late != 0);
    read_rect (list, late, &original_late);

    pump (SETTLE_MS);

    debug_dump ("after: new window integrated", tiler, list);

    model = snapshot_model (tiler);
    check_layout (tiler, list, area);

    if (placed_rect (tiler, late) != NULL)
      printf ("PASS: new window integrated automatically\n");
    else
      fail ("FAIL: new window was not integrated");

    g_array_unref (model);
  }

  /* ---- 3. it closes: space swallowed, others preserved ---- */
  {
    GArray *before = snapshot_model (tiler);
    guint   n_before = before->len;
    guint   i, changed_count = 0;
    gulong  swallower = 0;

    wnck_window_close (wnck_of (list, late), 0);

    pump (SETTLE_MS);

    debug_dump ("after: close", tiler, list);
    check_layout (tiler, list, area);

    /* Exactly one neighbour swallows the freed space. */
    for (i = 0; i < before->len; i++)
      {
        const ModelSnapshot *entry = &g_array_index (before, ModelSnapshot, i);
        const TileflipRect  *now = placed_rect (tiler, entry->xid);

        if (now == NULL)
          continue;

        if (!rects_equal (now, &entry->rect))
          {
            changed_count++;
            swallower = entry->xid;
          }
      }

    /* Every other window keeps its exact place (manual adjustments
     * preserved). */
    check_preserved (before, tiler, swallower, 0);

    if (tileflip_tiler_n_placed (tiler) == n_before - 1)
      printf ("PASS: closed window removed from the layout\n");
    else
      fail ("FAIL: layout still has %u windows after a close (had %u)",
            tileflip_tiler_n_placed (tiler), n_before);

    if (changed_count == 1)
      printf ("PASS: freed space swallowed by exactly one neighbour (0x%lx)\n",
              swallower);
    else
      fail ("FAIL: %u windows moved on close (expected exactly 1 swallower)",
            changed_count);

    g_array_unref (before);
  }

  /* ---- 4-5. minimize / restore ---- */
  {
    wnck_window_minimize (wnck_of (list, a));
    pump (SETTLE_MS);

    if (placed_rect (tiler, a) == NULL)
      printf ("PASS: minimized window left the layout\n");
    else
      fail ("FAIL: minimized window still in the layout");

    check_layout (tiler, list, area);

    wnck_window_unminimize (wnck_of (list, a), 0);
    pump (SETTLE_MS);

    check_layout (tiler, list, area);

    if (placed_rect (tiler, a) != NULL)
      printf ("PASS: restored window re-integrated\n");
    else
      fail ("FAIL: restored window not re-integrated");
  }

  /* ---- 6-7. workspace out and back ---- */
  {
    WnckScreen   *screen = tileflip_window_list_get_screen (list);
    WnckWorkspace *other = wnck_screen_get_workspace (screen, 1);

    g_assert_nonnull (other);

    wnck_window_move_to_workspace (wnck_of (list, a), other);
    pump (SETTLE_MS);

    if (placed_rect (tiler, a) == NULL)
      printf ("PASS: window moved away left the layout\n");
    else
      fail ("FAIL: window on another workspace still in the layout");

    wnck_window_move_to_workspace (wnck_of (list, a),
                                    wnck_screen_get_workspace (screen, 0));
    pump (SETTLE_MS);

    check_layout (tiler, list, area);

    if (placed_rect (tiler, a) != NULL)
      printf ("PASS: window moved back re-integrated\n");
    else
      fail ("FAIL: window back from another workspace not re-integrated");
  }

  /* ---- 8. fullscreen out and back ---- */
  {
    wnck_window_set_fullscreen (wnck_of (list, a), TRUE);
    pump (SETTLE_MS);
    debug_dump ("after: fullscreen out", tiler, list);

    if (placed_rect (tiler, a) == NULL)
      printf ("PASS: fullscreen window excluded from tiling\n");
    else
      fail ("FAIL: fullscreen window still in the layout");

    check_layout (tiler, list, area);

    wnck_window_set_fullscreen (wnck_of (list, a), FALSE);
    pump (SETTLE_MS);
    debug_dump ("after: fullscreen in", tiler, list);

    check_layout (tiler, list, area);

    if (placed_rect (tiler, a) != NULL)
      printf ("PASS: unfullscreened window re-integrated\n");
    else
      fail ("FAIL: unfullscreened window not re-integrated");
  }

  /* ---- 9. manual adjustments still reconciled ---- */
  {
    gulong              first_xid = 0;
    const TileflipRect *model_rect = tileflip_tiler_get_placed (tiler, 0, &first_xid);

    user = *model_rect;
    user.width += 80;
    wnck_window_set_geometry (wnck_of (list, first_xid),
                              WNCK_WINDOW_GRAVITY_STATIC,
                              WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                              | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                              user.x, user.y, user.width, user.height);

    pump (SETTLE_MS);
    check_layout (tiler, list, area);

    if (rects_equal (placed_rect (tiler, first_xid), &user))
      printf ("PASS: manual resize honored among lifecycle events\n");
    else
      fail ("FAIL: manual resize lost");
  }

  /* ---- 10. workarea change -> relayout ---- */
  {
    dock = spawn_probe (list, "tfprobe-dock");
    g_assert (dock != 0);

    {
      gchar *cmd = g_strdup_printf (
        "xprop -id 0x%lx -f _NET_WM_WINDOW_TYPE 32a "
        "-set _NET_WM_WINDOW_TYPE _NET_WM_WINDOW_TYPE_DOCK", dock);

      g_spawn_command_line_async (cmd, NULL);
      g_free (cmd);
    }
    {
      gchar *cmd = g_strdup_printf (
        "xprop -id 0x%lx -f _NET_WM_STRUT 32c -set _NET_WM_STRUT 0,0,0,120", dock);

      g_spawn_command_line_async (cmd, NULL);
      g_free (cmd);
    }

    pump (SETTLE_MS);

    area = tileflip_tiler_get_workarea (tiler);
    check_layout (tiler, list, area);

    if (area->height < 1200)
      printf ("PASS: workarea change (%dx%d) triggered a relayout\n",
              area->width, area->height);
    else
      fail ("FAIL: the workarea did not change (strut ignored?)");

    /* A dock is outside the discovery (excluded by type): close it with
     * wmctrl instead of wnck. */
    {
      gchar *cmd = g_strdup_printf ("wmctrl -i -c 0x%lx", dock);

      g_spawn_command_line_async (cmd, NULL);
      g_free (cmd);
    }
    pump (SETTLE_MS);

    area = tileflip_tiler_get_workarea (tiler);
    check_layout (tiler, list, area);

    if (area->height == 1200)
      printf ("PASS: strut removed, layout expanded back\n");
    else
      fail ("FAIL: the workarea did not come back");
  }

  /* ---- 11. disable: exact original desktop ---- */
  {
    if (!tileflip_tiler_restore (tiler, &error))
      {
        fail ("FAIL: restore failed: %s", error->message);
        g_error_free (error);
      }

    pump (2000);

    read_rect (list, a, &rect);
    if (rects_equal (&rect, &original_a))
      printf ("PASS: window A restored to its exact original place\n");
    else
      fail ("FAIL: window A not at its original place");

    read_rect (list, b, &rect);
    if (rects_equal (&rect, &original_b))
      printf ("PASS: window B restored to its exact original place\n");
    else
      fail ("FAIL: window B not at its original place");

    read_rect (list, c, &rect);
    if (rects_equal (&rect, &original_c))
      printf ("PASS: window C restored to its exact original place\n");
    else
      fail ("FAIL: window C not at its original place");
  }

  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
