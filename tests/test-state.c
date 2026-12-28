/*
 * test-state.c
 *
 * Unit tests for the GTK-free TileFlip state model (tileflip-state.*).
 * Run with: meson test -C build   (or ./build/tests/test-state --tap)
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-state.h"

/* A fresh state must start in NORMAL (OFF) mode. */
static void
test_default_is_normal (void)
{
  TileflipState *state = tileflip_state_new ();

  g_assert_cmpint (tileflip_state_get_mode (state), ==, TILEFLIP_MODE_NORMAL);
  g_assert_false (tileflip_state_is_active (state));

  tileflip_state_free (state);
}

/* Toggling flips the mode and returns the new value. */
static void
test_toggle_flips_mode (void)
{
  TileflipState *state = tileflip_state_new ();

  g_assert_cmpint (tileflip_state_toggle (state), ==, TILEFLIP_MODE_TILING);
  g_assert_cmpint (tileflip_state_get_mode (state), ==, TILEFLIP_MODE_TILING);
  g_assert_true (tileflip_state_is_active (state));

  g_assert_cmpint (tileflip_state_toggle (state), ==, TILEFLIP_MODE_NORMAL);
  g_assert_false (tileflip_state_is_active (state));

  tileflip_state_free (state);
}

/* set_mode is explicit and idempotent. */
static void
test_set_mode (void)
{
  TileflipState *state = tileflip_state_new ();

  tileflip_state_set_mode (state, TILEFLIP_MODE_TILING);
  g_assert_true (tileflip_state_is_active (state));

  tileflip_state_set_mode (state, TILEFLIP_MODE_TILING);
  g_assert_true (tileflip_state_is_active (state));

  tileflip_state_set_mode (state, TILEFLIP_MODE_NORMAL);
  g_assert_false (tileflip_state_is_active (state));

  tileflip_state_free (state);
}

/* Each mode maps to a distinct, non-empty icon name. */
static void
test_icon_names (void)
{
  const gchar *normal = tileflip_mode_icon_name (TILEFLIP_MODE_NORMAL);
  const gchar *tiling = tileflip_mode_icon_name (TILEFLIP_MODE_TILING);

  g_assert_nonnull (normal);
  g_assert_nonnull (tiling);
  g_assert_cmpuint (strlen (normal), >, 0);
  g_assert_cmpuint (strlen (tiling), >, 0);
  g_assert_cmpstr (normal, !=, tiling);
}

/* Each mode maps to a distinct, non-empty label. */
static void
test_labels (void)
{
  const gchar *normal = tileflip_mode_label (TILEFLIP_MODE_NORMAL);
  const gchar *tiling = tileflip_mode_label (TILEFLIP_MODE_TILING);

  g_assert_nonnull (normal);
  g_assert_nonnull (tiling);
  g_assert_cmpstr (normal, !=, tiling);
}

/* Tooltips are owned strings, non-empty, and differ per mode. */
static void
test_tooltips (void)
{
  gchar *normal = tileflip_mode_tooltip (TILEFLIP_MODE_NORMAL);
  gchar *tiling = tileflip_mode_tooltip (TILEFLIP_MODE_TILING);

  g_assert_nonnull (normal);
  g_assert_nonnull (tiling);
  g_assert_cmpuint (strlen (normal), >, 0);
  g_assert_cmpuint (strlen (tiling), >, 0);
  g_assert_cmpstr (normal, !=, tiling);

  g_free (normal);
  g_free (tiling);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/state/default-is-normal", test_default_is_normal);
  g_test_add_func ("/tileflip/state/toggle-flips-mode", test_toggle_flips_mode);
  g_test_add_func ("/tileflip/state/set-mode", test_set_mode);
  g_test_add_func ("/tileflip/mode/icon-names", test_icon_names);
  g_test_add_func ("/tileflip/mode/labels", test_labels);
  g_test_add_func ("/tileflip/mode/tooltips", test_tooltips);

  return g_test_run ();
}
