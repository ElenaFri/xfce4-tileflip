/*
 * tileflip-csdmax-demo.c
 *
 * Reproduction driver for the Zed/Brave case: a client-side-decoration
 * window that is MAXIMIZED when tiling starts. GTK/Chromium drop their
 * invisible shadow while maximized (_GTK_FRAME_EXTENTS = 0) and add it
 * back once floating. If the tiler compensates only for the extents it
 * reads at apply time (still zero, right after unmaximizing), the shadow
 * appears afterwards and the visible content ends up narrower than its
 * slot — a margin on the sides.
 *
 * The visible content must fill the slot even in this maximized-first case.
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>
#include <gdk/gdkx.h>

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

static void
frame_extents (gulong xid, glong ext[4])
{
  Display      *xdisplay = gdk_x11_get_default_xdisplay ();
  Atom          type;
  gint          format;
  gulong        nitems = 0, after = 0;
  guchar       *data = NULL;
  static Atom   atom = None;

  ext[0] = ext[1] = ext[2] = ext[3] = 0;

  if (atom == None)
    atom = XInternAtom (xdisplay, "_GTK_FRAME_EXTENTS", False);

  if (XGetWindowProperty (xdisplay, (Window) xid, atom, 0, 4, False,
                          XA_CARDINAL, &type, &format, &nitems, &after,
                          &data) != Success || data == NULL)
    return;

  if (type == XA_CARDINAL && format == 32 && nitems >= 4)
    {
      const glong *c = (const glong *) data;

      ext[0] = c[0]; ext[1] = c[1]; ext[2] = c[2]; ext[3] = c[3];
    }
  XFree (data);
}

static TileflipRect
visible_geometry (TileflipWindowList *list, gulong xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *w = tileflip_window_list_find_wnck (list, xid);
  glong        ext[4];

  if (w == NULL)
    return rect;

  wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);
  frame_extents (xid, ext);
  rect.x += (gint) ext[0];
  rect.y += (gint) ext[2];
  rect.width -= (gint) (ext[0] + ext[1]);
  rect.height -= (gint) (ext[2] + ext[3]);
  return rect;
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
  gulong              csd, plain;
  glong               ext[4];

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
  config->maximized_policy = TILEFLIP_MAXIMIZED_TILE;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window tfcm-csd --csd", NULL);
  pump (1200);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfcm-plain", NULL);
  pump (2500);

  csd = wait_discovered (list, "tfcm-csd");
  plain = wait_discovered (list, "tfcm-plain");
  g_assert (csd && plain);

  printf ("--- maximized CSD window tiled, must fill its slot ---\n");

  /* Maximize the CSD window: GTK drops its shadow while maximized. */
  wnck_window_maximize (tileflip_window_list_find_wnck (list, csd));
  pump (1200);
  frame_extents (csd, ext);
  printf ("  extents while maximized: %ld,%ld,%ld,%ld (expect ~0)\n",
          ext[0], ext[1], ext[2], ext[3]);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile: %s", error->message); return EXIT_FAILURE; }

  /* Let the shadow re-appear and the engine settle it. */
  pump (6000);

  frame_extents (csd, ext);
  printf ("  extents after tiling: %ld,%ld,%ld,%ld (shadow back)\n",
          ext[0], ext[1], ext[2], ext[3]);

  area = tileflip_tiler_get_workarea (tiler);
  workarea = *area;

  {
    TileflipRect vc = visible_geometry (list, csd);
    TileflipRect vp = visible_geometry (list, plain);
    const TileflipRect *left = vc.x <= vp.x ? &vc : &vp;
    const TileflipRect *right = left == &vc ? &vp : &vc;

    printf ("  CSD visible:   (%d,%d) %dx%d\n", vc.x, vc.y, vc.width, vc.height);
    printf ("  plain visible: (%d,%d) %dx%d\n", vp.x, vp.y, vp.width, vp.height);

    if (abs (left->x - workarea.x) <= 4)
      pass ("the layout starts flush with the workarea (no left margin)");
    else
      fail ("FAIL: %d px margin on the left", left->x - workarea.x);

    if (abs ((right->x + right->width) - (workarea.x + workarea.width)) <= 4)
      pass ("the layout ends flush with the workarea (no right margin)");
    else
      fail ("FAIL: %d px margin on the right",
            (workarea.x + workarea.width) - (right->x + right->width));

    if (abs ((left->x + left->width) - right->x) <= 4)
      pass ("no margin between the two windows");
    else
      fail ("FAIL: %d px gap between the windows (CSD shadow not compensated)",
            right->x - (left->x + left->width));
  }

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    WnckWindow *wc = tileflip_window_list_find_wnck (list, csd);
    WnckWindow *wp = tileflip_window_list_find_wnck (list, plain);

    if (wc) wnck_window_close (wc, 0);
    if (wp) wnck_window_close (wp, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
