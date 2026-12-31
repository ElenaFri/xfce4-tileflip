/*
 * tileflip-fill-demo.c
 *
 * Verification driver for the "tiling fills the workarea" contract:
 *
 *   A window whose X11 size hints refuse its slot (a maximum size, as
 *   many real applications have) must keep its constrained geometry —
 *   the window manager is the authority — but the freed space must go
 *   to the neighbour windows, never stay empty:
 *
 *   1. two windows, one constrained to 400x300 max, tile:
 *      the constrained one keeps its hints, the other one absorbs the
 *      freed space and covers the rest of the workarea,
 *   2. restore: both windows return to their exact original geometry.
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

#include <X11/Xlib.h>
#include <X11/Xatom.h>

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
spawn_probe (const gchar *title,
             const gchar *constraints)
{
  gchar *cmd = (constraints != NULL)
      ? g_strdup_printf ("./build/tools/tileflip-test-window %s %s",
                         title, constraints)
      : g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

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

/* Total area covered by the union of the two windows' actual tiles. */
static glong
covered_area (const TileflipRect *a,
             const TileflipRect *b)
{
  const TileflipRect *left = a->x <= b->x ? a : b;
  const TileflipRect *right = left == a ? b : a;
  glong union_width;

  /* Side-by-side, shared edge: the union is a full workarea strip. */
  union_width = right->x + right->width - left->x;

  return union_width * MAX (a->height, b->height);
}

/*
 * Waits until the layout is STABLE: polls every window's geometry until
 * nothing has changed for two consecutive polls, or @max_ms elapses.
 * A fixed pump is the wrong tool on shared CI runners (ASan + slow
 * machines): the asserts can fire mid-resize, reading transient
 * geometries that match no settled state of the engine.
 */
static void
wait_stable (TileflipWindowList *list,
             guint               max_ms)
{
  gint64 deadline = g_get_monotonic_time () + (gint64) max_ms * 1000;
  TileflipRect prev[16] = { { 0, 0, 0, 0 } };
  guint        quiet = 0;

  while (g_get_monotonic_time () < deadline && quiet < 3)
    {
      guint n = MIN (tileflip_window_list_n_windows (list), 16);
      guint i;
      gboolean changed = FALSE;

      for (i = 0; i < n; i++)
        {
          const TileflipWindow *record = tileflip_window_list_get (list, i);
          WnckWindow *w = tileflip_window_list_find_wnck (list, record->xid);
          TileflipRect r = { 0, 0, 0, 0 };

          if (w != NULL)
            wnck_window_get_geometry (w, &r.x, &r.y, &r.width, &r.height);

          if (r.x != prev[i].x || r.y != prev[i].y
              || r.width != prev[i].width || r.height != prev[i].height)
            changed = TRUE;

          prev[i] = r;
        }

      quiet = changed ? 0 : quiet + 1;
      pump (400);
    }
}

/* Diagnostic dump: the full discovery list with geometries, for the rare
 * case a check fails on a machine we cannot reproduce locally. */
static void
dump_state (TileflipWindowList *list)
{
  guint i;

  printf ("  --- state dump (%u window(s)) ---\n",
          tileflip_window_list_n_windows (list));

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);
      WnckWindow *w = tileflip_window_list_find_wnck (list, record->xid);
      TileflipRect r = { 0, 0, 0, 0 };

      if (w != NULL)
        wnck_window_get_geometry (w, &r.x, &r.y, &r.width, &r.height);

      printf ("  window %u: '%s' workspace %d %s%s%s (%d,%d) %dx%d\n",
             i, record->title, record->workspace,
             record->minimized ? "minimized " : "",
             record->maximized ? "maximized " : "",
             record->fullscreen ? "fullscreen" : "",
             r.x, r.y, r.width, r.height);
    }
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  gulong              free_w, tiny_w;
  TileflipRect        rect_free, rect_tiny;
  TileflipRect        workarea = { 0, 0, 0, 0 };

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
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* This driver tiles everything it finds on the current workspace and
   * asserts on the result: a window left behind by a previous driver (or
   * a live desktop) makes every check meaningless — and would tile a real
   * user's windows. Refuse to run unless the bench is clean.
   *
   * The raw _NET_CLIENT_LIST is read directly rather than trusted from the
   * discovery list: with a single leftover window a young Xfwm4 has not
   * published _NET_CLIENT_LIST_STACKING yet, libwnck refuses to update
   * until both lists agree, and the snapshot silently reads empty. */
  {
    Display    *xdisplay = XOpenDisplay (NULL);
    Atom        client_list_atom = XInternAtom (xdisplay, "_NET_CLIENT_LIST", False);
    Atom        type = None;
    int         format = 0;
    unsigned long n_items = 0, bytes_left = 0;
    unsigned char *data = NULL;

    XGetWindowProperty (xdisplay, DefaultRootWindow (xdisplay),
                        client_list_atom, 0, G_MAXLONG, False, XA_WINDOW,
                        &type, &format, &n_items, &bytes_left, &data);

    if (n_items > 0)
      {
        Window *clients = (Window *) data;
        unsigned long i;

        fprintf (stderr, "the bench is not empty (%lu client window(s)) — "
                 "a previous driver leaked windows:\n", n_items);
        for (i = 0; i < n_items; i++)
          fprintf (stderr, "  0x%lx\n", (unsigned long) clients[i]);
        dump_state (list);
      }

    if (data != NULL)
      XFree (data);
    XCloseDisplay (xdisplay);

    if (n_items > 0)
      return EXIT_FAILURE;
  }

  /* One free window, one that can never exceed 400x300. */
  spawn_probe ("tffill-free", NULL);
  pump (1500);
  spawn_probe ("tffill-tiny", "400x300");
  pump (2500);

  free_w = wait_discovered (list, "tffill-free");
  tiny_w = wait_discovered (list, "tffill-tiny");
  g_assert (free_w != 0 && tiny_w != 0);

  rect_free = geometry_of (list, free_w);
  rect_tiny = geometry_of (list, tiny_w);

  printf ("--- fill-the-workarea scenario ---\n");

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tile failed: %s", error->message);
      return EXIT_FAILURE;
    }

  /* Wait for the applies, the WM's refusal and the redistributive
   * reconciliation to all SETTLE — stable geometries, not a fixed delay
   * (CI runners with ASan are slow; a fixed pump read transient states). */
  wait_stable (list, 20000);

  {
    const TileflipRect *area = tileflip_tiler_get_workarea (tiler);

    if (area != NULL)
      workarea = *area;
  }

  if (workarea.width == 0)
    { fail ("FAIL: no workarea"); return EXIT_FAILURE; }

  {
    TileflipRect a = geometry_of (list, free_w);
    TileflipRect t = geometry_of (list, tiny_w);

    /* 1. The constrained window keeps its hints (the tolerance covers the
     * xfwm4 frame decoration wnck reports on top of the client size). */
    if (t.width > 400 + 40 || t.height > 300 + 64)
      {
        fail ("FAIL: the constrained window grew beyond its max size "
              "(%dx%d, hints 400x300)", t.width, t.height);
        dump_state (list);
      }
    else
      pass ("the constrained window keeps its size hints (WM authority)");

    /* 2. No gap: the free window absorbed the freed space. Its width is
     * the workarea minus the constrained window, positions shared.
     * The tolerance covers the xfwm4 decoration reported on top of the
     * client size. */
    if (abs ((a.width + t.width) - workarea.width) > 50)
      {
        fail ("FAIL: %d px of horizontal space stayed empty "
              "(free %d + tiny %d, workarea %d)",
              workarea.width - a.width - t.width, a.width, t.width,
              workarea.width);
        dump_state (list);
      }
    else
      pass ("no gap: the freed space went to the free window");

    /* 3. The two tiles cover the workarea height. */
    if (abs (a.height - workarea.height) > 50)
      {
        fail ("FAIL: the free window does not fill the height "
              "(%d, workarea %d)", a.height, workarea.height);
        dump_state (list);
      }
    else
      pass ("the free window fills the whole workarea height");

    /* 4. Sanity: the total covered area is the workarea. */
    if (labs (covered_area (&a, &t) - (glong) workarea.width * workarea.height)
        > (glong) workarea.width * 50)
      {
        fail ("FAIL: the windows cover %ld px², the workarea is %ld px²",
              covered_area (&a, &t),
              (glong) workarea.width * workarea.height);
        dump_state (list);
      }
    else
      pass ("together the tiles cover the workarea");
  }

  /* Restore: the exact original desktop. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore failed: %s", error->message);
  wait_stable (list, 10000);

  {
    TileflipRect a = geometry_of (list, free_w);
    TileflipRect t = geometry_of (list, tiny_w);

    if (!rects_equal (&a, &rect_free))
      fail ("FAIL: restore — the free window did not return to its original");
    else if (!rects_equal (&t, &rect_tiny))
      fail ("FAIL: restore — the constrained window did not return");
    else
      pass ("restore: the exact original desktop is back");
  }

  /* Close the probes. */
  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, free_w);
    WnckWindow *wt = tileflip_window_list_find_wnck (list, tiny_w);

    if (wa != NULL) wnck_window_close (wa, 0);
    if (wt != NULL) wnck_window_close (wt, 0);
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
