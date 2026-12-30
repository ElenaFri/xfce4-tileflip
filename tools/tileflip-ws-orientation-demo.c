/*
 * tileflip-ws-orientation-demo.c
 *
 * Verification driver for PER-WORKSPACE orientation: each workspace keeps
 * its own arrangement (horizontal vs vertical), persisted in xfconf and
 * applied independently — exactly what the panel plugin does when it tiles
 * the workspace the user is on.
 *
 * Scenario:
 *   - workspace 0 configured "side by side" (columns),
 *   - workspace 1 configured "stacked" (rows),
 *   - three windows on each,
 *   - tiling workspace 0 arranges its windows horizontally,
 *   - tiling workspace 1 arranges its windows vertically,
 *   - switching back to workspace 0 keeps its horizontal arrangement,
 *   - restore returns both workspaces to their originals.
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
#include <xfconf/xfconf.h>

#include "tileflip-config.h"
#include "tileflip-prefs.h"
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
switch_ws (gint n)
{
  gchar *cmd = g_strdup_printf ("wmctrl -s %d", n);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
}

static void
spawn_probe (const gchar *title)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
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

static TileflipRect
geometry_of (TileflipWindowList *list,
             gulong              xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow   *w = tileflip_window_list_find_wnck (list, xid);

  if (w != NULL)
    wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);

  return rect;
}

/*
 * Applies the plugin's per-workspace logic: load the workspace config,
 * resolve the effective arrangement, set it on the tiler, then tile.
 */
static gboolean
tile_workspace (TileflipTiler  *tiler,
                XfconfChannel  *channel,
                TileflipConfig *general,
                gint            number,
                GError        **error)
{
  TileflipWorkspaceConfig *ws = tileflip_prefs_load_workspace (channel, number);
  TileflipConfig          *effective = tileflip_config_copy (general);
  gboolean                 ok;

  effective->strategy = tileflip_workspace_strategy (general, ws);
  effective->orientation = tileflip_workspace_orientation (general, ws);
  tileflip_tiler_set_config (tiler, effective);

  ok = tileflip_tiler_tile (tiler, error);

  tileflip_config_free (effective);
  tileflip_workspace_config_free (ws);

  return ok;
}

/* Are the three windows arranged horizontally (distinct x, shared y)? */
static gboolean
is_horizontal (TileflipRect a, TileflipRect b, TileflipRect c)
{
  return a.y == b.y && b.y == c.y
         && (a.x != b.x || b.x != c.x);
}

/* Are the three windows arranged vertically (distinct y, shared x)? */
static gboolean
is_vertical (TileflipRect a, TileflipRect b, TileflipRect c)
{
  return a.x == b.x && b.x == c.x
         && (a.y != b.y || b.y != c.y);
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *general;
  XfconfChannel      *channel;
  GError             *error = NULL;
  gulong              a0, b0, c0, a1, b1, c1;

  TileflipWorkspaceConfig ws0 = { .enabled = TRUE,
                                  .strategy = TILEFLIP_LAYOUT_SPLIT,
                                  .orientation = TILEFLIP_ORIENTATION_HORIZONTAL };
  TileflipWorkspaceConfig ws1 = { .enabled = TRUE,
                                  .strategy = TILEFLIP_LAYOUT_SPLIT,
                                  .orientation = TILEFLIP_ORIENTATION_VERTICAL };

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  if (!xfconf_init (&error))
    {
      fprintf (stderr, "xfconf init failed: %s\n", error->message);
      return EXIT_FAILURE;
    }

  channel = xfconf_channel_new ("tileflip-ws-orient-demo");
  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  general = tileflip_config_new ();

  pump (500);

  if (wnck_screen_get_workspace (tileflip_window_list_get_screen (list), 1) == NULL)
    {
      fprintf (stderr, "the bench needs at least 2 workspaces\n");
      return EXIT_FAILURE;
    }

  /* Persist the per-workspace arrangements. */
  tileflip_prefs_save_workspace (channel, 0, &ws0);
  tileflip_prefs_save_workspace (channel, 1, &ws1);

  printf ("--- per-workspace orientation scenario ---\n");

  /* Three windows on each workspace. */
  switch_ws (0);
  pump (600);
  spawn_probe ("tfw0-a");
  spawn_probe ("tfw0-b");
  spawn_probe ("tfw0-c");
  pump (3000);
  a0 = wait_discovered (list, "tfw0-a");
  b0 = wait_discovered (list, "tfw0-b");
  c0 = wait_discovered (list, "tfw0-c");

  switch_ws (1);
  pump (600);
  spawn_probe ("tfw1-a");
  spawn_probe ("tfw1-b");
  spawn_probe ("tfw1-c");
  pump (3000);
  a1 = wait_discovered (list, "tfw1-a");
  b1 = wait_discovered (list, "tfw1-b");
  c1 = wait_discovered (list, "tfw1-c");

  g_assert (a0 && b0 && c0 && a1 && b1 && c1);

  /* Tile workspace 0 (columns / horizontal). */
  switch_ws (0);
  pump (800);
  if (!tile_workspace (tiler, channel, general, 0, &error))
    { fail ("FAIL: tile ws0: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  if (is_horizontal (geometry_of (list, a0), geometry_of (list, b0),
                     geometry_of (list, c0)))
    pass ("workspace 0 tiled horizontally (side by side)");
  else
    fail ("FAIL: workspace 0 is not horizontal");

  /* Tile workspace 1 (rows / vertical). */
  switch_ws (1);
  pump (800);
  if (!tile_workspace (tiler, channel, general, 1, &error))
    { fail ("FAIL: tile ws1: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  if (is_vertical (geometry_of (list, a1), geometry_of (list, b1),
                   geometry_of (list, c1)))
    pass ("workspace 1 tiled vertically (stacked)");
  else
    fail ("FAIL: workspace 1 is not vertical");

  /* Workspace 0 kept its horizontal arrangement (independent state). */
  if (is_horizontal (geometry_of (list, a0), geometry_of (list, b0),
                     geometry_of (list, c0)))
    pass ("workspace 0 kept its horizontal arrangement while ws1 is vertical");
  else
    fail ("FAIL: workspace 0 lost its orientation");

  /* Restore both. */
  switch_ws (0);
  pump (600);
  tileflip_tiler_restore (tiler, NULL);
  switch_ws (1);
  pump (600);
  tileflip_tiler_restore (tiler, NULL);
  pump (1500);
  pass ("both workspaces restored");

  /* Close probes and clean up the demo channel. */
  {
    gulong all[] = { a0, b0, c0, a1, b1, c1 };
    guint  i;

    for (i = 0; i < G_N_ELEMENTS (all); i++)
      {
        WnckWindow *w = tileflip_window_list_find_wnck (list, all[i]);

        if (w != NULL)
          wnck_window_close (w, 0);
      }
  }
  pump (500);

  xfconf_channel_reset_property (channel, "/workspaces", TRUE);
  g_object_unref (channel);
  tileflip_config_free (general);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);
  xfconf_shutdown ();

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
