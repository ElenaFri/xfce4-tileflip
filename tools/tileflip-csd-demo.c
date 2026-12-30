/*
 * tileflip-csd-demo.c
 *
 * Verification driver for the client-side-decoration (CSD) gap: modern
 * GTK windows draw an invisible shadow border and publish its size in
 * _GTK_FRAME_EXTENTS. Without compensation the window manager fills the
 * tiled slot with the window INCLUDING that invisible border, so the
 * VISIBLE content ends up smaller than its slot — the gap the user sees.
 *
 * Scenario:
 *   1. one CSD window (a header-bar probe) + one plain window,
 *   2. tile,
 *   3. assert the VISIBLE geometries (wnck geometry inset by the GTK
 *      frame extents) are side by side, gapless, covering the workarea,
 *   4. restore to the exact original desktop.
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

static void
spawn (const gchar *cmd)
{
  g_spawn_command_line_async (cmd, NULL);
}

static gulong
wait_discovered (TileflipWindowList *list,
                 const gchar       *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (g_get_monotonic_time () < deadline)
    {
      guint i;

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

/* The invisible CSD border, {left, right, top, bottom}, or all zeros. */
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

/* The VISIBLE geometry of a window: wnck geometry inset by its CSD border. */
static TileflipRect
visible_geometry (TileflipWindowList *list,
                  gulong              xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *wnck_window = tileflip_window_list_find_wnck (list, xid);
  glong        ext[4];

  if (wnck_window == NULL)
    return rect;

  wnck_window_get_geometry (wnck_window, &rect.x, &rect.y,
                            &rect.width, &rect.height);
  frame_extents (xid, ext);
  rect.x += (gint) ext[0];
  rect.y += (gint) ext[2];
  rect.width -= (gint) (ext[0] + ext[1]);
  rect.height -= (gint) (ext[2] + ext[3]);

  return rect;
}

static TileflipRect
raw_geometry (TileflipWindowList *list,
              gulong              xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window != NULL)
    wnck_window_get_geometry (wnck_window, &rect.x, &rect.y,
                              &rect.width, &rect.height);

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
  TileflipRect        orig_csd, orig_plain;
  glong               ext[4];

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

  spawn ("./build/tools/tileflip-test-window tfcsd --csd");
  pump (1200);
  spawn ("./build/tools/tileflip-test-window tfplain");
  pump (2500);

  csd = wait_discovered (list, "tfcsd");
  plain = wait_discovered (list, "tfplain");
  g_assert (csd != 0 && plain != 0);

  frame_extents (csd, ext);
  printf ("--- CSD gap scenario ---\n");
  printf ("CSD window _GTK_FRAME_EXTENTS: %ld,%ld,%ld,%ld\n",
          ext[0], ext[1], ext[2], ext[3]);

  if (ext[0] == 0 && ext[1] == 0 && ext[2] == 0 && ext[3] == 0)
    fail ("WARNING: the CSD probe has no frame extents — the test is "
          "not exercising the compensation (theme without shadows?)");
  else
    pass ("the CSD probe publishes an invisible border");

  orig_csd = raw_geometry (list, csd);
  orig_plain = raw_geometry (list, plain);

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tile failed: %s", error->message);
      return EXIT_FAILURE;
    }

  pump (6000);

  area = tileflip_tiler_get_workarea (tiler);
  if (area == NULL)
    { fail ("FAIL: no workarea"); return EXIT_FAILURE; }
  workarea = *area;

  {
    TileflipRect vc = visible_geometry (list, csd);
    TileflipRect vp = visible_geometry (list, plain);
    const TileflipRect *left = vc.x <= vp.x ? &vc : &vp;
    const TileflipRect *right = left == &vc ? &vp : &vc;

    printf ("  CSD visible:   (%d,%d) %dx%d\n", vc.x, vc.y, vc.width, vc.height);
    printf ("  plain visible: (%d,%d) %dx%d\n", vp.x, vp.y, vp.width, vp.height);
    printf ("  workarea:      (%d,%d) %dx%d\n",
            workarea.x, workarea.y, workarea.width, workarea.height);

    /* 1. The two visible windows share a boundary — no gap between them. */
    if (abs ((left->x + left->width) - right->x) <= 4)
      pass ("no gap between the two visible windows");
    else
      fail ("FAIL: %d px gap between the windows (CSD shadow not compensated)",
            right->x - (left->x + left->width));

    /* 2. The left window starts at the workarea left edge. */
    if (abs (left->x - workarea.x) <= 4)
      pass ("the layout starts flush with the workarea");
    else
      fail ("FAIL: %d px gap on the left of the workarea",
            left->x - workarea.x);

    /* 3. The right window ends at the workarea right edge. */
    if (abs ((right->x + right->width) - (workarea.x + workarea.width)) <= 4)
      pass ("the layout ends flush with the workarea");
    else
      fail ("FAIL: %d px gap on the right of the workarea",
            (workarea.x + workarea.width) - (right->x + right->width));

    /* 4. Both visible windows fill the workarea height. */
    if (abs (vc.height - workarea.height) <= 4
        && abs (vp.height - workarea.height) <= 4)
      pass ("both visible windows fill the workarea height");
    else
      fail ("FAIL: a window does not fill the height (csd %d, plain %d, "
            "workarea %d)", vc.height, vp.height, workarea.height);
  }

  /* Restore: the exact original client geometry. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore failed: %s", error->message);
  pump (2000);

  {
    TileflipRect rc = raw_geometry (list, csd);
    TileflipRect rp = raw_geometry (list, plain);

    if (rc.x == orig_csd.x && rc.y == orig_csd.y
        && rc.width == orig_csd.width && rc.height == orig_csd.height
        && rp.x == orig_plain.x && rp.y == orig_plain.y
        && rp.width == orig_plain.width && rp.height == orig_plain.height)
      pass ("restore: the exact original desktop is back");
    else
      fail ("FAIL: restore did not return the original geometries");
  }

  {
    WnckWindow *wc = tileflip_window_list_find_wnck (list, csd);
    WnckWindow *wp = tileflip_window_list_find_wnck (list, plain);

    if (wc != NULL) wnck_window_close (wc, 0);
    if (wp != NULL) wnck_window_close (wp, 0);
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
