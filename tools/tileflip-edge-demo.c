/*
 * tileflip-edge-demo.c
 *
 * Verification driver for the edge-case contracts:
 *
 *   1. single window: a lone window tiles to the WHOLE workarea (and
 *      restores exactly). The bench needs the window's predecessor
 *      spawned first: a young Xfwm4 publishes _NET_CLIENT_LIST_STACKING
 *      only once a second client window existed, and libwnck refuses to
 *      populate until both lists agree — the window is discovered after
 *      the spawn dance, like on a real session.
 *   2. focus: the window focused when tiling was activated gets the
 *      keyboard focus back when tiling is disabled — whatever the user
 *      focused in between.
 *   3. transient: a window flagged WM_TRANSIENT_FOR (a NORMAL-typed
 *      satellite of another window) is excluded like a dialog; it is
 *      never moved, and its neighbour takes the whole workarea.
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
spawn_probe (const gchar *title)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
}

/* Spawns a probe with extra options: the title stays the first argument. */
static void
spawn_probe_with (const gchar *title,
                 const gchar *options)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s %s",
                                title, options);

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

/* Waits until @xid left the discovery list (a closed window). */
static void
wait_gone (TileflipWindowList *list,
           gulong              xid)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;
  guint  i;

  while (g_get_monotonic_time () < deadline)
    {
      gboolean gone = TRUE;

      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          if (tileflip_window_list_get (list, i)->xid == xid)
            gone = FALSE;
        }

      if (gone)
        return;

      pump (200);
    }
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

/* The window the window manager reports as focused, or 0. */
static gulong
active_window (TileflipWindowList *list)
{
  WnckScreen *screen = tileflip_window_list_get_screen (list);
  WnckWindow *active = wnck_screen_get_active_window (screen);

  return active != NULL ? wnck_window_get_xid (active) : 0;
}

static void
activate (TileflipWindowList *list,
          gulong              xid)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window != NULL)
    wnck_window_activate (wnck_window,
                          gdk_x11_get_server_time (gdk_get_default_root_window ()));
}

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

      printf ("  window %u: '%s' type=%s transient=%s (%d,%d) %dx%d\n",
              i, record->title,
              tileflip_window_type_to_string (record->type),
              record->transient ? "yes" : "no",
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
  TileflipRect        workarea = { 0, 0, 0, 0 };

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  gtk_init_check (NULL, NULL);

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* ---- 1. focus: back to the pre-tiling window ---- */
  {
    gulong a, b;
    gulong focused_before;

    spawn_probe ("tfedge-a");
    pump (1500);
    spawn_probe ("tfedge-b");
    pump (2500);

    a = wait_discovered (list, "tfedge-a");
    b = wait_discovered (list, "tfedge-b");
    g_assert (a != 0 && b != 0);

    printf ("--- focus restoration scenario ---\n");

    activate (list, a);
    pump (800);
    focused_before = active_window (list);

    if (focused_before != a)
      {
        /* Without a working activation the scenario cannot be verified —
         * say so instead of passing vacuously. */
        fail ("FAIL: the bench did not focus window a (active 0x%lx)",
              focused_before);
      }
    else
      {
        if (!tileflip_tiler_tile (tiler, &error))
          {
            fail ("FAIL: tile: %s", error->message);
            return EXIT_FAILURE;
          }
        pump (2000);

        /* The user works in another window while tiled. */
        activate (list, b);
        pump (800);

        if (active_window (list) == b)
          printf ("PASS: the user focused another window while tiled\n");
        else
          printf ("note: the focus stayed put while tiled (active 0x%lx)\n",
                  active_window (list));

        if (!tileflip_tiler_restore (tiler, &error))
          {
            fail ("FAIL: restore: %s", error->message);
            return EXIT_FAILURE;
          }
        pump (800);

        if (active_window (list) == a)
          pass ("restore gives the keyboard focus back to the pre-tiling window");
        else
          {
            fail ("FAIL: focus not restored (active 0x%lx, expected 0x%lx)",
                  active_window (list), a);
            dump_state (list);
          }

        /* Leave the desktop floating for the next scenario. */
        {
          TileflipRect ra = geometry_of (list, a);
          TileflipRect rb = geometry_of (list, b);

          (void) ra; (void) rb;
        }
      }
  }

  /* ---- 2. single window: the whole workarea, then exact restore ---- */
  {
    gulong       a = wait_discovered (list, "tfedge-a");
    gulong       b = wait_discovered (list, "tfedge-b");
    TileflipRect original_a;

    if (a == 0 || b == 0)
      {
        fail ("FAIL: probes vanished before the single-window scenario");
        return EXIT_FAILURE;
      }

    printf ("--- single window scenario ---\n");

    original_a = geometry_of (list, a);

    /* Back to a lone window: close b, wait until it is really gone. */
    {
      WnckWindow *wnck_b = tileflip_window_list_find_wnck (list, b);

      if (wnck_b != NULL)
        wnck_window_close (wnck_b, 0);
    }
    wait_gone (list, b);
    pump (500);

    if (tileflip_window_list_n_windows (list) != 1)
      {
        fail ("FAIL: expected exactly one window after closing b, got %u",
              tileflip_window_list_n_windows (list));
        dump_state (list);
        return EXIT_FAILURE;
      }

    if (!tileflip_tiler_tile (tiler, &error))
      {
        fail ("FAIL: tile (single window): %s", error->message);
        return EXIT_FAILURE;
      }
    pump (2000);

    workarea = *tileflip_tiler_get_workarea (tiler);

    {
      TileflipRect ra = geometry_of (list, a);

      if (abs (ra.width - workarea.width) <= 4
          && abs (ra.height - workarea.height) <= 4)
        pass ("a lone window tiles to the whole workarea");
      else
        {
          fail ("FAIL: the single window did not fill the workarea "
                "(%dx%d vs %dx%d)",
                ra.width, ra.height, workarea.width, workarea.height);
          dump_state (list);
        }
    }

    if (!tileflip_tiler_restore (tiler, &error))
      {
        fail ("FAIL: restore (single window): %s", error->message);
        return EXIT_FAILURE;
      }
    pump (1500);

    {
      TileflipRect ra = geometry_of (list, a);

      if (rects_equal (&ra, &original_a))
        pass ("restore: the lone window returned to its exact original");
      else
        fail ("FAIL: single-window restore drifted");
    }

    /* `a` stays open for now: the bench must never drop to zero managed
     * windows. Xfwm4 un-publishes _NET_CLIENT_LIST_STACKING on an empty
     * list and, with a single window afterwards, does not publish it
     * again — libwnck then refuses every update and the lone window
     * becomes invisible to the discovery. Scenario 3 spawns its own
     * windows first; the last scenario-2 window is closed there. */
  }

  /* ---- 3. transient: a WM_TRANSIENT_FOR satellite is never tiled ---- */
  {
    gulong parent, satellite;
    gchar *options;

    spawn_probe ("tfedge-parent");
    pump (1500);
    parent = wait_discovered (list, "tfedge-parent");
    g_assert (parent != 0);

    /* The satellite is transient-for the parent probe, with a NORMAL
     * window type: exactly the satellite window the tiling must exclude
     * like a dialog. (Transient-for the root would be invisible: wnck
     * resolves the parent among the windows it knows.) */
    options = g_strdup_printf ("--transient 0x%lx", parent);
    spawn_probe_with ("tfedge-satellite", options);
    g_free (options);
    pump (2500);

    parent = wait_discovered (list, "tfedge-parent");
    satellite = wait_discovered (list, "tfedge-satellite");
    g_assert (parent != 0 && satellite != 0);

    /* NOW the scenario-2 leftover can leave: the bench never dropped to
     * zero managed windows (see the comment in scenario 2). */
    {
      gulong leftover = wait_discovered (list, "tfedge-a");

      if (leftover != 0)
        {
          WnckWindow *wnck_leftover = tileflip_window_list_find_wnck (list,
                                                                      leftover);

          if (wnck_leftover != NULL)
            wnck_window_close (wnck_leftover, 0);
          wait_gone (list, leftover);
        }
    }
    pump (500);

    if (tileflip_window_list_n_windows (list) != 2)
      {
        fail ("FAIL: expected exactly the parent and its satellite, got %u",
              tileflip_window_list_n_windows (list));
        dump_state (list);
        return EXIT_FAILURE;
      }

    printf ("--- transient window scenario ---\n");

    {
      const TileflipWindow *record = NULL;
      guint i;

      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          if (tileflip_window_list_get (list, i)->xid == satellite)
            record = tileflip_window_list_get (list, i);
        }

      if (record == NULL || !record->transient)
        {
          fail ("FAIL: the satellite is not flagged transient in the discovery");
          dump_state (list);
        }
      else
        {
          TileflipRect original_parent = geometry_of (list, parent);
          TileflipRect original_satellite = geometry_of (list, satellite);

          if (!tileflip_tiler_tile (tiler, &error))
            {
              fail ("FAIL: tile (transient): %s", error->message);
              return EXIT_FAILURE;
            }
          pump (2000);

          workarea = *tileflip_tiler_get_workarea (tiler);

          {
            TileflipRect rp = geometry_of (list, parent);
            TileflipRect rs = geometry_of (list, satellite);

            if (abs (rp.width - workarea.width) <= 4
                && abs (rp.height - workarea.height) <= 4)
              pass ("the parent took the whole workarea");
            else
              {
                fail ("FAIL: the parent did not get the freed space "
                      "(%dx%d vs %dx%d)",
                      rp.width, rp.height, workarea.width, workarea.height);
                dump_state (list);
              }

            if (rects_equal (&rs, &original_satellite))
              pass ("the transient window was left exactly where it was");
            else
              fail ("FAIL: the transient window was moved");
          }

          if (!tileflip_tiler_restore (tiler, &error))
            {
              fail ("FAIL: restore (transient): %s", error->message);
              return EXIT_FAILURE;
            }
          pump (1500);

          {
            TileflipRect rp = geometry_of (list, parent);

            if (rects_equal (&rp, &original_parent))
              pass ("restore: the parent returned to its exact original");
            else
              fail ("FAIL: transient-scenario restore drifted");
          }
        }
    }

    /* Close the probes: the bench must be clean for the next driver. */
    {
      WnckWindow *wp = tileflip_window_list_find_wnck (list, parent);
      WnckWindow *ws = tileflip_window_list_find_wnck (list, satellite);

      if (wp != NULL) wnck_window_close (wp, 0);
      if (ws != NULL) wnck_window_close (ws, 0);
    }
    pump (500);
  }

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
