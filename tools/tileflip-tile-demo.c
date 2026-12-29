/*
 * tileflip-tile-demo.c
 *
 * Verification driver for the TileFlip tiling engine. Run it inside your
 * X session, with the windows to tile on the active workspace:

     build/tools/tileflip-tile-demo [--hold SECONDS] [--cycles N]

 * Each cycle:
 *   1. snapshots the geometry and maximized state of every window on the
 *      active workspace (minimized windows included),
 *   2. tiles the eligible ones, waits @hold seconds (X/EWMH events settle,
 *      screenshots can be taken meanwhile),
 *   3. verifies the actual geometries: no overlap, nothing beyond the
 *      EWMH workarea, minimized windows untouched,
 *   4. restores, and
 *   5. verifies every window is back to its exact snapshot.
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

#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

typedef struct _Snapshot Snapshot;

struct _Snapshot
{
  gulong        xid;
  TileflipRect  rect;
  gboolean      maximized;
  gboolean      minimized;
};

/* Runs the GLib main loop for @ms milliseconds (X events settle). */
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

/* Fresh geometry/state of one window, read from the window manager. */
static gboolean
snapshot_window (TileflipWindowList *list,
                 gulong              xid,
                 Snapshot          *snapshot)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window == NULL)
    return FALSE;

  snapshot->xid = xid;
  wnck_window_get_geometry (wnck_window,
                            &snapshot->rect.x, &snapshot->rect.y,
                            &snapshot->rect.width, &snapshot->rect.height);
  snapshot->maximized = wnck_window_is_maximized (wnck_window);
  snapshot->minimized = wnck_window_is_minimized (wnck_window);

  return TRUE;
}

/* Snapshot of every window on the active workspace, minimized included. */
static GArray *
snapshot_workspace (TileflipWindowList *list,
                    gint               active_workspace)
{
  GArray *snapshots = g_array_new (FALSE, FALSE, sizeof (Snapshot));
  guint   i;

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);
      Snapshot              snapshot;

      if (record->workspace != active_workspace && record->workspace != -1)
        continue;

      if (snapshot_window (list, record->xid, &snapshot))
        g_array_append_val (snapshots, snapshot);
    }

  return snapshots;
}

static gboolean
rects_equal (const TileflipRect *a,
             const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

static gint
run_cycle (TileflipWindowList *list,
           TileflipTiler      *tiler,
           gint                active_workspace,
           guint              hold_ms,
           guint              cycle)
{
  GArray       *snapshots;
  GArray       *checks;   /* Snapshot of non-minimized windows after tiling */
  gint          failures = 0;
  guint         i, j;
  gchar        *tiler_dump;

  snapshots = snapshot_workspace (list, active_workspace);

  printf ("--- cycle %u: %u window(s) on workspace %d ---\n",
          cycle, snapshots->len, active_workspace);

  /* 1. Tile. */
  {
    GError *error = NULL;

    if (!tileflip_tiler_tile (tiler, &error))
      {
        printf ("FAIL: tile() refused to tile: %s\n", error->message);
        g_error_free (error);
        g_array_unref (snapshots);
        return 1;
      }
  }

  tiler_dump = tileflip_tiler_dump (tiler);
  printf ("%s", tiler_dump);
  g_free (tiler_dump);

  /* 2. Let the WM apply, then read the actual geometries. */
  pump (hold_ms);
  pump (1000);

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    {
      gchar *dump = tileflip_tiler_dump (tiler);

      printf ("%s", dump);
      g_free (dump);
    }

  checks = g_array_new (FALSE, FALSE, sizeof (Snapshot));
  for (i = 0; i < snapshots->len; i++)
    {
      Snapshot check;

      if (snapshot_window (list, g_array_index (snapshots, Snapshot, i).xid, &check))
        g_array_append_val (checks, check);
    }

  /* 3. Verify the tiled state. */
  for (i = 0; i < checks->len; i++)
    {
      const Snapshot *check = &g_array_index (checks, Snapshot, i);
      gchar          *rect = tileflip_rect_to_string (&check->rect);

      if (check->minimized)
        {
          /* Minimized windows must never be touched. */
          const Snapshot *before = &g_array_index (snapshots, Snapshot, i);

          if (before->minimized && !rects_equal (&before->rect, &check->rect))
            {
              printf ("FAIL: minimized window 0x%lx was moved: %s\n",
                      check->xid, rect);
              failures++;
            }
          else
            printf ("PASS: minimized window 0x%lx left untouched\n", check->xid);
        }
      else
        printf ("tile: window 0x%lx at %s%s\n", check->xid, rect,
                check->maximized ? " (maximized)" : "");

      g_free (rect);
    }

  /* No two tiled windows may overlap. */
  for (i = 0; i < checks->len; i++)
    {
      const Snapshot *a = &g_array_index (checks, Snapshot, i);

      if (a->minimized)
        continue;

      for (j = 0; j < checks->len; j++)
        {
          const Snapshot *b = &g_array_index (checks, Snapshot, j);

          if (j == i || b->minimized)
            continue;

          if (tileflip_rect_overlaps (&a->rect, &b->rect))
            {
              printf ("FAIL: windows 0x%lx and 0x%lx overlap\n", a->xid, b->xid);
              failures++;
            }
        }
    }

  /* No tiled window may extend beyond the workarea. */
  {
    const TileflipRect *workarea = tileflip_tiler_get_workarea (tiler);

    for (i = 0; i < checks->len; i++)
      {
        const Snapshot *check = &g_array_index (checks, Snapshot, i);

        if (check->minimized)
          continue;

        if (!tileflip_rect_contains (workarea, &check->rect))
          {
            gchar *rect = tileflip_rect_to_string (&check->rect);
            gchar *area = tileflip_rect_to_string (workarea);

            printf ("FAIL: window 0x%lx at %s is outside the workarea %s\n",
                    check->xid, rect, area);
            g_free (rect);
            g_free (area);
            failures++;
          }
      }
  }

  /* 4. Restore. */
  {
    GError *error = NULL;

    if (!tileflip_tiler_restore (tiler, &error))
      {
        printf ("FAIL: restore() failed: %s\n", error->message);
        g_error_free (error);
        failures++;
      }
  }

  pump (1500);

  /* 5. Compare with the pre-tile snapshot. */
  for (i = 0; i < snapshots->len; i++)
    {
      const Snapshot *before = &g_array_index (snapshots, Snapshot, i);
      Snapshot        after;
      gchar          *rect;

      if (!snapshot_window (list, before->xid, &after))
        continue; /* closed during the cycle; out of scope */

      rect = tileflip_rect_to_string (&after.rect);

      if (rects_equal (&before->rect, &after.rect)
          && before->maximized == after.maximized)
        printf ("PASS: window 0x%lx restored to %s%s\n", before->xid, rect,
                after.maximized ? " (maximized)" : "");
      else
        {
          gchar *wanted = tileflip_rect_to_string (&before->rect);

          printf ("FAIL: window 0x%lx restored to %s, wanted %s (%smaximized)\n",
                  before->xid, rect, wanted,
                  before->maximized == after.maximized ? "" : "was ");
          g_free (wanted);
          failures++;
        }

      g_free (rect);
    }

  g_array_unref (checks);
  g_array_unref (snapshots);

  printf ("--- cycle %u: %d failure(s) ---\n", cycle, failures);

  return failures;
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  WnckScreen         *screen;
  WnckWorkspace      *active_ws;
  gint                active_workspace;
  guint               hold_ms = 3000;
  guint               cycles = 1;
  gint                failures = 0;
  gint                i;

  for (i = 1; i < argc; i++)
    {
      if (g_strcmp0 (argv[i], "--hold") == 0 && i + 1 < argc)
        {
          /* CLAMP evaluates its argument several times: keep side effects
           * out of it. */
          hold_ms = (guint) CLAMP (atoi (argv[i + 1]), 0, 60000);
          i++;
        }
      else if (g_strcmp0 (argv[i], "--cycles") == 0 && i + 1 < argc)
        {
          cycles = (guint) CLAMP (atoi (argv[i + 1]), 1, 100);
          i++;
        }
      else
        {
          fprintf (stderr, "Usage: %s [--hold ms] [--cycles N]\n", argv[0]);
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

  pump (500); /* let the initial wnck events settle */

  screen = tileflip_window_list_get_screen (list);
  active_ws = wnck_screen_get_active_workspace (screen);
  if (active_ws == NULL)
    {
      fprintf (stderr, "%s: no active workspace\n", argv[0]);
      return EXIT_FAILURE;
    }
  active_workspace = wnck_workspace_get_number (active_ws);

  for (i = 0; i < (gint) cycles; i++)
    failures += run_cycle (list, tiler, active_workspace, hold_ms, i + 1);

  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s) over %u cycle(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures, cycles);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
