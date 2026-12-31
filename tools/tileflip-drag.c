/*
 * tileflip-drag.c
 *
 * One-shot diagnostic: animate a resize of one window, exactly like a user
 * dragging its edge — small steps with pauses. The cursor is placed on
 * the window's right edge BEFORE the drag and follows it during the
 * drag (the way a real edge drag looks on a screen recording); it never
 * stays wherever it happened to be (e.g. on the panel button).
 *
 *   tileflip-drag WINDOW_ID DELTA_PX [STEPS]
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

int
main (int argc, char **argv)
{
  gulong xid;
  gint   delta;
  gint   steps = 10;
  WnckWindow *w;
  gint   x, y, width, height;
  Display *xdisplay;

  if (argc < 3)
    {
      fprintf (stderr, "usage: %s WINDOW_ID DELTA_PX [STEPS]\n", argv[0]);
      return 2;
    }

  gtk_init (&argc, &argv);

  {
    WnckHandle *handle = wnck_handle_new (WNCK_CLIENT_TYPE_PAGER);

    /* wnck discovers the screen asynchronously: force a first synchronous
     * snapshot, or the lookup returns NULL in a fresh process. */
    wnck_screen_force_update (wnck_handle_get_default_screen (handle));

    xid = (gulong) strtoul (argv[1], NULL, 0);
    delta = atoi (argv[2]);
    if (argc > 3)
      steps = MAX (1, atoi (argv[3]));

    w = wnck_handle_get_window (handle, xid);
  }

  if (w == NULL)
    {
      fprintf (stderr, "no such window 0x%lx\n", xid);
      return 2;
    }

  xdisplay = XOpenDisplay (NULL);
  if (xdisplay != NULL)
    {
      XSynchronize (xdisplay, True);

      wnck_window_get_geometry (w, &x, &y, &width, &height);

      /* Grab the right edge — where a user would grab it. */
      XTestFakeMotionEvent (xdisplay, -1,
                            x + width - 3, y + height / 2, CurrentTime);
      XSync (xdisplay, False);
      pump (350);
    }
  else
    {
      wnck_window_get_geometry (w, &x, &y, &width, &height);
    }

  for (gint i = 1; i <= steps; i++)
    {
      width += delta / steps;
      wnck_window_set_geometry (w, WNCK_WINDOW_GRAVITY_STATIC,
                                WNCK_WINDOW_CHANGE_WIDTH,
                                x, y, width, height);

      /* The cursor follows the edge it is dragging. */
      if (xdisplay != NULL)
        {
          XTestFakeMotionEvent (xdisplay, -1,
                                x + width - 3, y + height / 2, CurrentTime);
          XSync (xdisplay, False);
        }

      pump (110); /* the drag in motion: the engine stays out of the way */
    }

  pump (1200); /* settle + reconcile: the neighbour follows */

  if (xdisplay != NULL)
    XCloseDisplay (xdisplay);

  return EXIT_SUCCESS;
}
