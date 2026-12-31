/*
 * test-window.c
 *
 * Unit tests for the pure window record (tileflip-window.*).
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-window.h"

/* A fresh record is zero-initialised. */
static void
test_new_defaults (void)
{
  TileflipWindow *window = tileflip_window_new ();

  g_assert_cmpuint (window->xid, ==, 0);
  g_assert_null (window->title);
  g_assert_null (window->wm_class);
  g_assert_cmpint (window->x, ==, 0);
  g_assert_cmpint (window->y, ==, 0);
  g_assert_cmpint (window->width, ==, 0);
  g_assert_cmpint (window->height, ==, 0);
  g_assert_false (window->minimized);
  g_assert_false (window->maximized);
  g_assert_false (window->fullscreen);
  g_assert_cmpint (window->workspace, ==, 0);
  g_assert_cmpint (window->type, ==, TILEFLIP_WINDOW_UNKNOWN);
  g_assert_false (window->skip_tasklist);
  g_assert_false (window->transient);

  tileflip_window_free (window);
}

/* copy() duplicates every field, deep-copies the title, detaches from the original. */
static void
test_copy_is_deep (void)
{
  TileflipWindow *window = tileflip_window_new ();
  TileflipWindow *copy;

  window->xid = 0xdeadbeef;
  window->title = g_strdup ("Thunar");
  window->wm_class = g_strdup ("Thunar");
  window->x = 10;
  window->y = 20;
  window->width = 800;
  window->height = 600;
  window->minimized = TRUE;
  window->maximized = TRUE;
  window->fullscreen = TRUE;
  window->workspace = 2;
  window->type = TILEFLIP_WINDOW_NORMAL;
  window->skip_tasklist = FALSE;
  window->transient = TRUE;

  copy = tileflip_window_copy (window);
  tileflip_window_free (window); /* the copy must survive this */

  g_assert_cmpuint (copy->xid, ==, 0xdeadbeef);
  g_assert_cmpstr (copy->title, ==, "Thunar");
  g_assert_cmpstr (copy->wm_class, ==, "Thunar");
  g_assert_cmpint (copy->x, ==, 10);
  g_assert_cmpint (copy->y, ==, 20);
  g_assert_cmpint (copy->width, ==, 800);
  g_assert_cmpint (copy->height, ==, 600);
  g_assert_true (copy->minimized);
  g_assert_true (copy->maximized);
  g_assert_true (copy->fullscreen);
  g_assert_cmpint (copy->workspace, ==, 2);
  g_assert_cmpint (copy->type, ==, TILEFLIP_WINDOW_NORMAL);
  g_assert_false (copy->skip_tasklist);
  g_assert_true (copy->transient);

  tileflip_window_free (copy);
}

/* copy() of a NULL record is tolerated. */
static void
test_copy_null (void)
{
  g_assert_null (tileflip_window_copy (NULL));
}

/* free() accepts NULL (GDestroyNotify compatibility). */
static void
test_free_null (void)
{
  tileflip_window_free (NULL);
}

/* Each window type maps to a distinct, non-empty label. */
static void
test_type_strings (void)
{
  const TileflipWindowType types[] =
    {
      TILEFLIP_WINDOW_UNKNOWN,
      TILEFLIP_WINDOW_DESKTOP,
      TILEFLIP_WINDOW_DOCK,
      TILEFLIP_WINDOW_TOOLBAR,
      TILEFLIP_WINDOW_MENU,
      TILEFLIP_WINDOW_UTILITY,
      TILEFLIP_WINDOW_SPLASH,
      TILEFLIP_WINDOW_DIALOG,
      TILEFLIP_WINDOW_NORMAL,
    };
  guint i, j;

  for (i = 0; i < G_N_ELEMENTS (types); i++)
    {
      const gchar *label = tileflip_window_type_to_string (types[i]);

      g_assert_nonnull (label);
      g_assert_cmpuint (strlen (label), >, 0);
      g_assert_null (strchr (label, ' ')); /* single token, dump-friendly */

      for (j = 0; j < G_N_ELEMENTS (types); j++)
        {
          if (j != i)
            g_assert_cmpstr (label, !=, tileflip_window_type_to_string (types[j]));
        }
    }
}

/* The diagnostic string contains every relevant field. */
static void
test_to_string (void)
{
  TileflipWindow *window = tileflip_window_new ();
  gchar *line;

  window->xid = 0xdeadbeef;
  window->title = g_strdup ("Thunar");
  window->x = 10;
  window->y = 20;
  window->width = 800;
  window->height = 600;
  window->minimized = FALSE;
  window->maximized = TRUE;
  window->workspace = 2;
  window->type = TILEFLIP_WINDOW_NORMAL;

  line = tileflip_window_to_string (window);

  g_assert_nonnull (line);
  g_assert_nonnull (strstr (line, "0xdeadbeef"));
  g_assert_nonnull (strstr (line, "Thunar"));
  g_assert_nonnull (strstr (line, "type=normal"));
  g_assert_nonnull (strstr (line, "pos=(10,20)"));
  g_assert_nonnull (strstr (line, "size=800x600"));
  g_assert_nonnull (strstr (line, "minimized=no"));
  g_assert_nonnull (strstr (line, "maximized=yes"));
  g_assert_nonnull (strstr (line, "workspace=2"));

  g_free (line);
  tileflip_window_free (window);
}

/* A sticky window and a NULL title are rendered without crashing. */
static void
test_to_string_edge_cases (void)
{
  TileflipWindow *window = tileflip_window_new ();
  gchar *line;

  window->xid = 1;
  window->title = NULL;
  window->width = 100;
  window->height = 50;
  window->workspace = -1; /* sticky */
  window->type = TILEFLIP_WINDOW_NORMAL;

  line = tileflip_window_to_string (window);

  g_assert_nonnull (line);
  g_assert_nonnull (strstr (line, "workspace=-1"));
  g_assert_nonnull (strstr (line, "\"\""));

  g_free (line);
  tileflip_window_free (window);
}

/* A NULL window renders as (null). */
static void
test_to_string_null (void)
{
  gchar *line = tileflip_window_to_string (NULL);

  g_assert_cmpstr (line, ==, "(null)");

  g_free (line);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/window/new-defaults", test_new_defaults);
  g_test_add_func ("/tileflip/window/copy-is-deep", test_copy_is_deep);
  g_test_add_func ("/tileflip/window/copy-null", test_copy_null);
  g_test_add_func ("/tileflip/window/free-null", test_free_null);
  g_test_add_func ("/tileflip/window/type-strings", test_type_strings);
  g_test_add_func ("/tileflip/window/to-string", test_to_string);
  g_test_add_func ("/tileflip/window/to-string-edge-cases", test_to_string_edge_cases);
  g_test_add_func ("/tileflip/window/to-string-null", test_to_string_null);

  return g_test_run ();
}
