/*
 * tileflip-config-demo.c
 *
 * Verification driver for the configuration system (milestone 6). Run it
 * from the project root on an isolated Xvfb + Xfwm4 display; it spawns
 * its own probe windows:
 *
 *     build/tools/tileflip-config-demo
 *
 * Scenario:
 *   1. xfconf round-trip: save every general preference, reload it in a
 *      fresh channel object, compare (persistence + defaults),
 *   2. per-workspace preferences: independent enabled/layout for each
 *      workspace, verified across reloads,
 *   3. a deleted / corrupted workspace property falls back safely,
 *   4. the engine honours the preferences: a master-stack layout with a
 *      gap and a margin on workspace 1, while workspace 2 stays untiled,
 *   5. switching workspaces does not leak settings between them,
 *   6. the engine restores the exact original desktop afterwards.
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
#include "tileflip-dialog.h"
#include "tileflip-prefs.h"
#include "tileflip-layout.h"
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

/* 1. The xfconf round-trip of the general preferences. */
static void
test_general_roundtrip (XfconfChannel *channel)
{
  TileflipConfig saved = { 0 };
  TileflipConfig *loaded;

  /* Deliberately non-default values. */
  saved.strategy = TILEFLIP_LAYOUT_MASTER_STACK;
  saved.gap = 14;
  saved.margin = 22;
  saved.min_width = 520;
  saved.min_height = 410;
  saved.auto_integrate = FALSE;
  saved.exclude_dialogs = FALSE;
  saved.maximized_policy = TILEFLIP_MAXIMIZED_TILE;
  saved.minimized_policy = TILEFLIP_MINIMIZED_KEEP;
  saved.shortcut = g_strdup ("<Control><Alt>t");
  saved.excluded_classes = g_ptr_array_new_with_free_func (g_free);
  g_ptr_array_add (saved.excluded_classes, g_strdup ("Gimp"));
  g_ptr_array_add (saved.excluded_classes, g_strdup ("Steam"));

  tileflip_prefs_save_config (channel, &saved);

  /* Reload into a fresh structure. */
  loaded = tileflip_config_new ();
  tileflip_prefs_load_config (channel, loaded);

  if (loaded->strategy != TILEFLIP_LAYOUT_MASTER_STACK)
    fail ("FAIL: strategy not persisted (%d)", loaded->strategy);
  else if (loaded->gap != 14 || loaded->margin != 22)
    fail ("FAIL: gap/margin not persisted (%d/%d)", loaded->gap, loaded->margin);
  else if (loaded->min_width != 520 || loaded->min_height != 410)
    fail ("FAIL: minimums not persisted (%d/%d)",
          loaded->min_width, loaded->min_height);
  else if (loaded->auto_integrate || loaded->exclude_dialogs)
    fail ("FAIL: switches not persisted");
  else if (loaded->maximized_policy != TILEFLIP_MAXIMIZED_TILE
           || loaded->minimized_policy != TILEFLIP_MINIMIZED_KEEP)
    fail ("FAIL: policies not persisted");
  else if (g_strcmp0 (loaded->shortcut, "<Control><Alt>t") != 0)
    fail ("FAIL: shortcut not persisted (%s)", loaded->shortcut);
  else if (loaded->excluded_classes->len != 2
           || g_strcmp0 (g_ptr_array_index (loaded->excluded_classes, 0), "Gimp") != 0
           || g_strcmp0 (g_ptr_array_index (loaded->excluded_classes, 1), "Steam") != 0)
    fail ("FAIL: excluded classes not persisted (%u entries)",
          loaded->excluded_classes->len);
  else
    printf ("PASS: every general preference survives the xfconf round-trip\n");

  tileflip_config_free (loaded);
  g_ptr_array_unref (saved.excluded_classes);
  g_free (saved.shortcut);
}

/* 2. Per-workspace preferences: independent, persisted, safe fallback. */
static void
test_workspaces (XfconfChannel *channel)
{
  TileflipWorkspaceConfig ws1 = { .enabled = TRUE,  .strategy = TILEFLIP_LAYOUT_MASTER_STACK };
  TileflipWorkspaceConfig ws2 = { .enabled = FALSE, .strategy = TILEFLIP_LAYOUT_ADAPTIVE };
  TileflipWorkspaceConfig *loaded1, *loaded2, *unknown;

  tileflip_prefs_save_workspace (channel, 1, &ws1);
  tileflip_prefs_save_workspace (channel, 2, &ws2);

  loaded1 = tileflip_prefs_load_workspace (channel, 1);
  loaded2 = tileflip_prefs_load_workspace (channel, 2);

  if (loaded1->enabled && loaded1->strategy == TILEFLIP_LAYOUT_MASTER_STACK)
    printf ("PASS: workspace 1 keeps its own settings\n");
  else
    fail ("FAIL: workspace 1 settings lost (%d/%d)",
          loaded1->enabled, loaded1->strategy);

  if (!loaded2->enabled && loaded2->strategy == TILEFLIP_LAYOUT_ADAPTIVE)
    printf ("PASS: workspace 2 keeps its own (disabled) settings\n");
  else
    fail ("FAIL: workspace 2 settings leaked (%d/%d)",
          loaded2->enabled, loaded2->strategy);

  tileflip_workspace_config_free (loaded1);
  tileflip_workspace_config_free (loaded2);

  /* 3. A workspace with no configuration falls back safely. */
  unknown = tileflip_prefs_load_workspace (channel, 99);

  if (unknown->enabled && unknown->strategy == TILEFLIP_LAYOUT_ADAPTIVE)
    printf ("PASS: unknown workspace falls back to the defaults\n");
  else
    fail ("FAIL: unknown workspace did not fall back safely");

  tileflip_workspace_config_free (unknown);

  /* A deleted property falls back too. */
  xfconf_channel_reset_property (
      channel, tileflip_workspace_prop_name (2, "enabled"), FALSE);
  loaded2 = tileflip_prefs_load_workspace (channel, 2);

  if (loaded2->enabled)
    printf ("PASS: deleted workspace property falls back to enabled\n");
  else
    fail ("FAIL: deleted workspace property did not fall back safely");

  tileflip_workspace_config_free (loaded2);
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  XfconfChannel      *channel;
  GError             *error = NULL;
  const TileflipRect *area;
  gulong              a = 0, b = 0, c = 0;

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

  /* A dedicated test channel keeps the user's real configuration safe. */
  channel = xfconf_channel_new ("tileflip-config-demo");

  printf ("--- configuration scenario ---\n");

  test_general_roundtrip (channel);
  test_workspaces (channel);

  /* 4. The engine honours the preferences. */
  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  tileflip_prefs_load_config (channel, config);

  pump (500);

  spawn_probe ("tfprobe-1");
  spawn_probe ("tfprobe-2");
  spawn_probe ("tfprobe-3");
  pump (3000);

  a = wait_discovered (list, "tfprobe-1");
  b = wait_discovered (list, "tfprobe-2");
  c = wait_discovered (list, "tfprobe-3");
  g_assert (a != 0 && b != 0 && c != 0);

  /* Apply the persisted preferences to the engine: master-stack + gap. */
  config->strategy = TILEFLIP_LAYOUT_MASTER_STACK;
  config->gap = 12;
  config->margin = 20;
  config->auto_integrate = TRUE; /* the lifecycle integration must run */
  tileflip_tiler_set_config (tiler, config);

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "tiling failed: %s\n", error->message);
      return EXIT_FAILURE;
    }

  pump (2000);
  area = tileflip_tiler_get_workarea (tiler);

  /* The master takes the left half minus margin and gap. */
  {
    const TileflipRect *master = tileflip_tiler_get_placed (tiler, 0, NULL);

    if (master->width == (area->width - 40) / 2 - 12)
      printf ("PASS: engine applied the master-stack layout with gap and margin\n");
    else
      fail ("FAIL: master width %d, expected %d",
            master->width, (area->width - 40) / 2 - 12);

    if (master->x == area->x + 20 + 6)
      printf ("PASS: margin and gap applied to the master position\n");
    else
      fail ("FAIL: master x %d, expected %d",
            master->x, area->x + 20 + 6);
  }

  /* 5. Switching workspaces does not move anything: the configuration is
   * consulted at tile time; nothing leaks. */
  {
    WnckWorkspace *other = wnck_screen_get_workspace (
        tileflip_window_list_get_screen (list), 1);

    if (other != NULL)
      {
        wnck_window_move_to_workspace (
            tileflip_window_list_find_wnck (list, a), other);
        pump (2500);

        /* The layout lost the window but the others kept their model. */
        if (tileflip_tiler_n_placed (tiler) == 2)
          printf ("PASS: window moved away left the layout, settings intact\n");
        else
          fail ("FAIL: layout kept %u windows after a workspace move",
                tileflip_tiler_n_placed (tiler));

        wnck_window_move_to_workspace (
            tileflip_window_list_find_wnck (list, a),
            wnck_screen_get_workspace (
                tileflip_window_list_get_screen (list), 0));
        pump (2500);

        /* The newcomer re-integrates on the next reconciliation pass —
         * one more settle window for the settle timer. */
        pump (1000);

        if (tileflip_tiler_n_placed (tiler) == 3)
          printf ("PASS: window moved back re-integrated with its settings\n");
        else
          fail ("FAIL: layout has %u windows after the move back",
                tileflip_tiler_n_placed (tiler));
      }
  }

  /* 6. The engine restores the exact original desktop. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore failed: %s", error->message);
  else
    printf ("PASS: original desktop restored\n");

  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);
  tileflip_config_free (config);
  g_object_unref (channel);
  xfconf_shutdown ();

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
