/*
 * tileflip-showcase.c
 *
 * Demonstration driver for the README video: the visible life of the
 * feature, with pauses so a screen recording can show each transition.
 *
 *   1. three windows floating for a moment,
 *   2. tiling activates — the windows snap into the arrangement,
 *   3. the user drags a shared edge (animated, small steps): the
 *      neighbour follows once the drag settles,
 *   4. tiling is disabled — every window returns to its exact place.
 *
 * Development tool only. Run inside an X session.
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

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  gulong              ids[3];
  guint               i;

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
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window 'Window 1'", NULL);
  pump (700);
  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window 'Window 2'", NULL);
  pump (700);
  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window 'Window 3'", NULL);
  pump (1500);

  ids[0] = wait_discovered (list, "Window 1");
  ids[1] = wait_discovered (list, "Window 2");
  ids[2] = wait_discovered (list, "Window 3");
  g_assert (ids[0] && ids[1] && ids[2]);

  /* 1. Floating, a moment. */
  pump (1500);

  /* 2. Tiling activates. */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "tiling failed: %s\n", error->message);
      return EXIT_FAILURE;
    }
  pump (2500); /* the snap is visible */

  /* 3. The user drags the first window's right edge: an animated drag in
   *    small steps, then the settle (~300 ms) lets the engine reconcile
   *    and the middle window follows. */
  {
    WnckWindow *w = tileflip_window_list_find_wnck (list, ids[0]);
    TileflipRect rect;
    gint         step;

    wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);

    for (step = 0; step < 8; step++)
      {
        rect.width += 10;
        wnck_window_set_geometry (w, WNCK_WINDOW_GRAVITY_STATIC,
                                  WNCK_WINDOW_CHANGE_WIDTH,
                                  rect.x, rect.y, rect.width, rect.height);
        pump (120); /* drag in motion: the engine stays out of the way */
      }

    pump (1200); /* settle + reconcile: the neighbour follows */
  }

  pump (2000); /* the new layout, stable */

  /* 4. Tiling disabled: everything returns to its exact place. */
  tileflip_tiler_restore (tiler, NULL);
  pump (2500);

  /* Leave the windows floating: the video ends on the restored desktop. */
  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  return EXIT_SUCCESS;
}
