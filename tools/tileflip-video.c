/*
 * tileflip-video.c
 *
 * The demo video driver, run on the user's real desktop: the full story
 * with natural pauses for the screen recording:
 *
 *   1. floating windows (a moment),
 *   2. tiling activates — the windows snap into place,
 *   3. the user drags a window's edge (animated, cursor follows),
 *      the neighbour follows once the drag settles,
 *   4. tiling is disabled — every window returns to its exact place.
 *
 * Drives the tiling engine directly (the same code the panel plugin
 * runs). The keyboard shortcut and the real cursor moves make the video
 * look exactly like manual use.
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

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>

#include <gtk/gtk.h>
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

/* Moves the real cursor, so the recording shows where the "user" acts. */
static void
cursor_to (Display *xdisplay,
           gint     x,
           gint     y,
           gboolean glide)
{
  if (glide)
    {
      int rootx, rooty, childx, childy, i;
      Window root, child;
      unsigned int mask;

      if (XQueryPointer (xdisplay, DefaultRootWindow (xdisplay),
                         &root, &child, &rootx, &rooty,
                         &childx, &childy, &mask))
        {
          for (i = 1; i <= 10; i++)
            {
              int cx = rootx + (x - rootx) * i / 10;
              int cy = rooty + (y - rooty) * i / 10;

              XTestFakeMotionEvent (xdisplay, -1, cx, cy, CurrentTime);
              usleep (30000);
            }
        }
    }

  XTestFakeMotionEvent (xdisplay, -1, x, y, CurrentTime);
  XSync (xdisplay, False);
  usleep (300000);
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  Display            *xdisplay;
  gulong              target = 0;
  gint                tx, ty, tw, th;
  guint               i;

  gtk_init (&argc, &argv);

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  xdisplay = XOpenDisplay (NULL);
  if (xdisplay == NULL)
    {
      fprintf (stderr, "cannot open X display\n");
      return EXIT_FAILURE;
    }
  XSynchronize (xdisplay, True);

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  tileflip_tiler_set_config (tiler, config);

  pump (800);

  printf ("fenêtres découvertes: %u\n",
          tileflip_window_list_n_windows (list));

  /* 1. Floating, a moment. */
  pump (1500);

  /* 2. Tiling activates — the cursor moves out of the way first. */
  cursor_to (xdisplay, 960, 700, TRUE);
  printf ("--- activation du tiling\n");
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "tiling échoué: %s\n", error->message);
      return EXIT_FAILURE;
    }
  pump (3500);

  /* 3. The user drags the leftmost window's right edge. */
  {
    gulong best = 0;
    gint   best_x = G_MAXINT;

    for (i = 0; i < tileflip_window_list_n_windows (list); i++)
      {
        const TileflipWindow *record = tileflip_window_list_get (list, i);
        WnckWindow *w = tileflip_window_list_find_wnck (list, record->xid);

        if (w == NULL || wnck_window_get_workspace (w) == NULL)
          continue;

        if (wnck_workspace_get_number (wnck_window_get_workspace (w)) != 0)
          continue;

        if (wnck_window_is_maximized (w))
          continue;

        {
          gint x, y, width, height;

          wnck_window_get_geometry (w, &x, &y, &width, &height);

          if (x < best_x)
            {
              best_x = x;
              best = record->xid;
              tx = x;
              ty = y;
              tw = width;
              th = height;
            }
        }
      }

    target = best;
  }

  printf ("fenêtre draguée: 0x%lx\n", target);
  if (target != 0)
    {
      WnckWindow *w = tileflip_window_list_find_wnck (list, target);

      /* The cursor grabs the edge — the way a real drag looks. */
      cursor_to (xdisplay, tx + tw - 3, ty + th / 2, TRUE);

      for (i = 0; i < 12; i++)
        {
          tw += 12;
          wnck_window_set_geometry (w, WNCK_WINDOW_GRAVITY_STATIC,
                                    WNCK_WINDOW_CHANGE_WIDTH,
                                    tx, ty, tw, th);
          XTestFakeMotionEvent (xdisplay, -1, tx + tw - 3, ty + th / 2,
                                CurrentTime);
          XSync (xdisplay, False);
          pump (110);
        }

      pump (1500); /* settle + reconcile: the neighbour follows */
    }

  pump (2000);

  /* 4. Tiling is disabled — the exact original desktop returns. */
  printf ("--- désactivation du tiling\n");
  tileflip_tiler_restore (tiler, NULL);
  pump (2500);

  printf ("--- fin\n");

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);
  XCloseDisplay (xdisplay);

  return EXIT_SUCCESS;
}
