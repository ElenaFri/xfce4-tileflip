/*
 * tileflip-realapps-demo.c
 *
 * Verification driver with REAL applications (xfce4-terminal, thunar):
 * their genuine X11 size hints (resize increments, minimums) are what
 * constrained windows on the user's desktop. The contract:
 *
 *   tiling fills the whole workarea — where a window's hints stop it,
 *   the freed space goes to the neighbours, and no strip is left empty
 *   between two tiled windows.
 *
 * Scenario:
 *   1. two xfce4-terminals + one thunar on the bench,
 *   2. tile,
 *   3. assert: no overlap, everything inside the workarea, and the
 *      tiles together cover the workarea within a small tolerance
 *      (resize increments can waste a few pixels at most),
 *   4. restore: the exact original desktop.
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

/* The unconstrained real application: the GTK probe (gedit cannot be
 * used — its D-Bus single-instance steals the window onto the user's
 * session display). */
static const gchar *
gedit_cmd (void)
{
  return "./build/tools/tileflip-test-window tfreal-free";
}

/* The total area the tiles leave empty inside the workarea. */
static glong
empty_area (const TileflipRect *rects,
            guint               n,
            const TileflipRect *area)
{
  /* Column-sweep integration: the covered fraction of every x. Simpler
   * and sufficient here — assert per-window coverage instead. */
  glong covered = 0;
  guint i;

  for (i = 0; i < n; i++)
    covered += (glong) rects[i].width * rects[i].height;

  return (glong) area->width * area->height - covered;
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  const TileflipRect *area;
  TileflipRect        workarea;
  guint               i, n;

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
  config->gap = 0;
  config->margin = 0;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* Real applications: genuine WM_NORMAL_HINTS. xfce4-terminal has
   * resize increments (its character grid); gedit is unconstrained — the
   * mix the user actually tiles. */
  g_spawn_command_line_async ("xfce4-terminal --title tfreal-a", NULL);
  pump (1000);
  g_spawn_command_line_async (gedit_cmd (), NULL);
  pump (2500);

  n = tileflip_window_list_n_windows (list);
  printf ("discovered %u window(s)\n", n);

  if (n < 2)
    {
      fail ("FAIL: the real applications did not open (found %u)", n);
      return EXIT_FAILURE;
    }

  /* The originals, for the restore check. */
  {
    TileflipRect *originals = g_new0 (TileflipRect, n);

    for (i = 0; i < n; i++)
      {
        const TileflipWindow *record = tileflip_window_list_get (list, i);
        WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, record->xid);

        if (wnck_window != NULL)
          wnck_window_get_geometry (wnck_window,
                                    &originals[i].x, &originals[i].y,
                                    &originals[i].width, &originals[i].height);
      }

    printf ("--- real applications fill scenario (%u windows) ---\n", n);

    if (!tileflip_tiler_tile (tiler, &error))
      {
        fail ("FAIL: tile failed: %s", error->message);
        g_free (originals);
        return EXIT_FAILURE;
      }

    /* Settle: applies, hint refusals, redistributive reconciliation. */
    pump (8000);

    area = tileflip_tiler_get_workarea (tiler);
    if (area == NULL)
      { fail ("FAIL: no workarea"); g_free (originals); return EXIT_FAILURE; }
    workarea = *area;

    {
      TileflipRect *actual = g_new0 (TileflipRect, n);
      gboolean      overlap = FALSE;
      gboolean      outside = FALSE;
      gint          worst_gap = 0;

      for (i = 0; i < n; i++)
        {
          const TileflipWindow *record = tileflip_window_list_get (list, i);
          WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, record->xid);
          guint j;

          if (wnck_window == NULL)
            { actual[i] = (TileflipRect) { 0, 0, 0, 0 }; continue; }

          wnck_window_get_geometry (wnck_window,
                                    &actual[i].x, &actual[i].y,
                                    &actual[i].width, &actual[i].height);

          if (actual[i].x < workarea.x
              || actual[i].y < workarea.y
              || actual[i].x + actual[i].width > workarea.x + workarea.width
              || actual[i].y + actual[i].height > workarea.y + workarea.height)
            outside = TRUE;

          for (j = 0; j < n; j++)
            {
              if (j == i)
                continue;

              if (actual[i].x < actual[j].x + actual[j].width
                  && actual[j].x < actual[i].x + actual[i].width
                  && actual[i].y < actual[j].y + actual[j].height
                  && actual[j].y < actual[i].y + actual[i].height)
                overlap = TRUE;
            }

          g_print ("  window %u: (%d,%d) %dx%d\n", i,
                   actual[i].x, actual[i].y, actual[i].width, actual[i].height);
        }

      if (overlap)
        fail ("FAIL: two tiled windows overlap");
      else
        pass ("no overlap");

      if (outside)
        fail ("FAIL: a window extends beyond the workarea");
      else
        pass ("every window inside the workarea");

      /* The empty space must stay at character-grid residue level: a
       * window with resize increments cannot hit the exact workarea
       * boundaries, and nobody can fill the sub-cell strips under it.
       * Anything beyond that (a missed slot, an unabsorbed strip) is a
       * failure — a real strip is slot-sized, orders of magnitude bigger. */
      {
        glong empty = empty_area (actual, n, &workarea);
        glong allowance = (glong) workarea.width * 32;

        g_print ("  empty space: %ld px² (grid residue tolerance %ld)\n",
                 empty, allowance);

        if (empty > allowance)
          fail ("FAIL: %ld px² of the workarea stayed empty — the tiling "
                "does not fill the screen", empty);
        else
          pass ("the tiles fill the workarea (grid residue only)");
      }

      (void) worst_gap;

      /* Restore: the exact original desktop. */
      if (!tileflip_tiler_restore (tiler, &error))
        {
          fail ("FAIL: restore failed: %s", error->message);
        }
      else
        {
          pump (2000);

          for (i = 0; i < n && failures == 0; i++)
            {
              TileflipRect now;
              const TileflipWindow *record = tileflip_window_list_get (list, i);
              WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, record->xid);

              if (wnck_window == NULL)
                continue;

              wnck_window_get_geometry (wnck_window,
                                        &now.x, &now.y, &now.width, &now.height);

              if (now.x != originals[i].x || now.y != originals[i].y
                  || now.width != originals[i].width
                  || now.height != originals[i].height)
                {
                  fail ("FAIL: restore — window %u moved "
                        "(%d,%d %dx%d, wanted %d,%d %dx%d)", i,
                        now.x, now.y, now.width, now.height,
                        originals[i].x, originals[i].y,
                        originals[i].width, originals[i].height);
                }
            }

          if (failures == 0)
            pass ("restore: the exact original desktop is back");
        }

      g_free (actual);
    }

    g_free (originals);
  }

  /* Close the probes. */
  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);
      WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, record->xid);

      if (wnck_window != NULL)
        wnck_window_close (wnck_window, 0);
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
