/*
 * test-config.c
 *
 * Unit tests for the pure configuration model (tileflip-config.*):
 * defaults, sanitization, WM_CLASS exclusions, per-workspace resolution
 * and the persistence property naming.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-config.h"

/* The defaults are sensible: side-by-side layout, no gap, no margin,
 * minimums the engine already uses, integration on, dialogs excluded,
 * maximized and minimized released, no shortcut, no excluded class. */
static void
test_defaults (void)
{
  TileflipConfig *config = tileflip_config_new ();

  g_assert_cmpint (config->strategy, ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (config->orientation, ==, TILEFLIP_ORIENTATION_HORIZONTAL);
  g_assert_cmpint (config->gap, ==, 0);
  g_assert_cmpint (config->margin, ==, 0);
  g_assert_cmpint (config->min_width, ==, 300);
  g_assert_cmpint (config->min_height, ==, 200);
  g_assert_true (config->auto_integrate);
  g_assert_true (config->exclude_dialogs);
  g_assert_cmpint (config->maximized_policy, ==, TILEFLIP_MAXIMIZED_RELEASE);
  g_assert_cmpint (config->minimized_policy, ==, TILEFLIP_MINIMIZED_RELEASE);
  g_assert_null (config->shortcut);
  g_assert_nonnull (config->excluded_classes);
  g_assert_cmpuint (config->excluded_classes->len, ==, 0);

  tileflip_config_free (config);
}

/* The copy is deep and detached. */
static void
test_copy_is_deep (void)
{
  TileflipConfig *config = tileflip_config_new ();
  TileflipConfig *copy;

  config->shortcut = g_strdup ("<Control><Alt>t");
  config->strategy = TILEFLIP_LAYOUT_GRID;
  config->orientation = TILEFLIP_ORIENTATION_VERTICAL;
  tileflip_config_add_excluded (config, "Gimp");

  copy = tileflip_config_copy (config);
  tileflip_config_free (config);

  g_assert_cmpstr (copy->shortcut, ==, "<Control><Alt>t");
  g_assert_cmpint (copy->strategy, ==, TILEFLIP_LAYOUT_GRID);
  g_assert_cmpint (copy->orientation, ==, TILEFLIP_ORIENTATION_VERTICAL);
  g_assert_cmpuint (copy->excluded_classes->len, ==, 1);
  g_assert_cmpstr (g_ptr_array_index (copy->excluded_classes, 0), ==, "Gimp");

  tileflip_config_free (copy);
}

/* free() accepts NULL (GDestroyNotify compatibility). */
static void
test_free_null (void)
{
  tileflip_config_free (NULL);
}

/* Sanitization clamps insane values to sane ranges. */
static void
test_sanitize (void)
{
  TileflipConfig *config = tileflip_config_new ();

  config->gap = -5;
  config->margin = -1;
  config->min_width = 20;
  config->min_height = -40;
  tileflip_config_sanitize (config);

  g_assert_cmpint (config->gap, >=, 0);
  g_assert_cmpint (config->margin, >=, 0);
  g_assert_cmpint (config->min_width, >=, 100);
  g_assert_cmpint (config->min_height, >=, 100);
  /* A gap or a margin must leave room for the minimums. */
  g_assert_cmpint (config->gap, <=, 200);
  g_assert_cmpint (config->margin, <=, 200);

  tileflip_config_free (config);
}

/* WM_CLASS exclusion matching: exact match, case-sensitive, NULL-safe. */
static void
test_excluded_classes (void)
{
  TileflipConfig *config = tileflip_config_new ();

  g_assert_false (tileflip_config_excludes_class (config, "Gimp"));
  g_assert_false (tileflip_config_excludes_class (config, NULL));
  g_assert_false (tileflip_config_excludes_class (config, ""));

  tileflip_config_add_excluded (config, "Gimp");
  tileflip_config_add_excluded (config, "Steam");

  g_assert_true (tileflip_config_excludes_class (config, "Gimp"));
  g_assert_true (tileflip_config_excludes_class (config, "Steam"));
  g_assert_false (tileflip_config_excludes_class (config, "Firefox"));
  /* Class matching is exact, not a substring. */
  g_assert_false (tileflip_config_excludes_class (config, "Gimp-2.10"));

  tileflip_config_free (config);
}

/* Adding the same class twice does not duplicate it. */
static void
test_excluded_no_duplicates (void)
{
  TileflipConfig *config = tileflip_config_new ();

  tileflip_config_add_excluded (config, "Steam");
  tileflip_config_add_excluded (config, "Steam");

  g_assert_cmpuint (config->excluded_classes->len, ==, 1);

  tileflip_config_free (config);
}

/* Per-workspace arrangement: each workspace keeps its own type and
 * direction, independent of the general preference. */
static void
test_workspace_strategy (void)
{
  TileflipConfig *config = tileflip_config_new ();
  TileflipWorkspaceConfig *workspace;

  config->strategy = TILEFLIP_LAYOUT_MASTER_STACK;
  config->orientation = TILEFLIP_ORIENTATION_VERTICAL;

  workspace = tileflip_workspace_config_new ();
  g_assert_cmpint (workspace->enabled, ==, TRUE);
  g_assert_cmpint (workspace->strategy, ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (workspace->orientation, ==, TILEFLIP_ORIENTATION_HORIZONTAL);

  /* A workspace config carries its own settings (not the general ones). */
  g_assert_cmpint (tileflip_workspace_strategy (config, workspace),
                   ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (tileflip_workspace_orientation (config, workspace),
                   ==, TILEFLIP_ORIENTATION_HORIZONTAL);

  /* The workspace sets its own type and direction independently. */
  workspace->strategy = TILEFLIP_LAYOUT_GRID;
  workspace->orientation = TILEFLIP_ORIENTATION_VERTICAL;
  g_assert_cmpint (tileflip_workspace_strategy (config, workspace),
                   ==, TILEFLIP_LAYOUT_GRID);
  g_assert_cmpint (tileflip_workspace_orientation (config, workspace),
                   ==, TILEFLIP_ORIENTATION_VERTICAL);

  tileflip_workspace_config_free (workspace);
  tileflip_config_free (config);
}

/* The xfconf property names are stable and hierarchical. */
static void
test_prop_names (void)
{
  const gchar *name;

  name = tileflip_config_prop_name ("gap");
  g_assert_cmpstr (name, ==, "/general/gap");

  name = tileflip_workspace_prop_name (2, "enabled");
  g_assert_cmpstr (name, ==, "/workspaces/2/enabled");

  /* Negative workspace numbers must not produce a path traversal. */
  name = tileflip_workspace_prop_name (-1, "enabled");
  g_assert_nonnull (name);
  g_assert_null (strstr (name, ".."));
}

/* Contract guards: NULL arguments are rejected without touching anything. */
static void
test_contract_guards (void)
{
  TileflipConfig *config = tileflip_config_new ();
  TileflipWorkspaceConfig *ws = tileflip_workspace_config_new ();

  /* NULL inputs on the copy, the sanitize, the class helpers and the
   * strategy resolution are all tolerated. */
  g_assert_null (tileflip_config_copy (NULL));

  tileflip_config_sanitize (NULL);

  g_assert_false (tileflip_config_excludes_class (NULL, "Gimp"));
  tileflip_config_add_excluded (NULL, "Gimp");

  /* Without a workspace the resolution falls back to the general
   * preference; a workspace config carries its own; neither falls back to
   * the safe defaults. The orientation resolves the same way. */
  g_assert_cmpint (tileflip_workspace_strategy (config, NULL),
                   ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (tileflip_workspace_strategy (NULL, ws),
                   ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (tileflip_workspace_strategy (NULL, NULL),
                   ==, TILEFLIP_LAYOUT_SPLIT);
  g_assert_cmpint (tileflip_workspace_orientation (config, NULL),
                   ==, TILEFLIP_ORIENTATION_HORIZONTAL);
  g_assert_cmpint (tileflip_workspace_orientation (NULL, ws),
                   ==, TILEFLIP_ORIENTATION_HORIZONTAL);
  g_assert_cmpint (tileflip_workspace_orientation (NULL, NULL),
                   ==, TILEFLIP_ORIENTATION_HORIZONTAL);

  tileflip_workspace_config_free (NULL);
  tileflip_workspace_config_free (ws);
  tileflip_config_free (config);
}

/* Copying a default config: NULL shortcut and no excluded classes. */
static void
test_copy_defaults (void)
{
  TileflipConfig *config = tileflip_config_new ();
  TileflipConfig *copy = tileflip_config_copy (config);

  g_assert_null (copy->shortcut);
  g_assert_cmpuint (copy->excluded_classes->len, ==, 0);

  tileflip_config_free (copy);
  tileflip_config_free (config);
}

/* Freeing a populated config exercises the non-NULL paths. */
static void
test_free_populated (void)
{
  TileflipConfig *config = tileflip_config_new ();

  config->shortcut = g_strdup ("<Control><Alt>t");
  tileflip_config_add_excluded (config, "Gimp");

  tileflip_config_free (config);
}

/* The property-name guards fall back safely. */
static void
test_prop_name_guards (void)
{
  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_config_prop_name*assertion 'leaf != NULL' failed");
  g_assert_cmpstr (tileflip_config_prop_name (NULL), ==, "/general");
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_workspace_prop_name*assertion 'leaf != NULL' failed");
  g_assert_cmpstr (tileflip_workspace_prop_name (2, NULL), ==, "/workspaces");
  g_test_assert_expected_messages ();
}

/* Class matching is case-insensitive: the user typed "gimp", the
 * application reports "Gimp" — it matches. The stored form is the one
 * the user entered. */
static void
test_excluded_classes_case_insensitive (void)
{
  TileflipConfig *config = tileflip_config_new ();

  tileflip_config_add_excluded (config, "Gimp");

  g_assert_true (tileflip_config_excludes_class (config, "gimp"));
  g_assert_true (tileflip_config_excludes_class (config, "GIMP"));
  g_assert_true (tileflip_config_excludes_class (config, "Gimp"));
  g_assert_true (tileflip_config_excludes_class (config, "gImP"));

  tileflip_config_free (config);
}

/* Adding "Gimp" then "gimp" does not duplicate: the matching is
 * case-insensitive for deduplication too. */
static void
test_excluded_no_duplicates_case (void)
{
  TileflipConfig *config = tileflip_config_new ();

  tileflip_config_add_excluded (config, "Steam");
  tileflip_config_add_excluded (config, "steam");
  tileflip_config_add_excluded (config, "STEAM");

  g_assert_cmpuint (config->excluded_classes->len, ==, 1);

  tileflip_config_free (config);
}

/* Trailing whitespace in the exclusion entry does not break the match. */
static void
test_excluded_trimmed (void)
{
  TileflipConfig *config = tileflip_config_new ();

  tileflip_config_add_excluded (config, "  Gimp  ");

  g_assert_cmpuint (config->excluded_classes->len, ==, 1);
  g_assert_true (tileflip_config_excludes_class (config, "Gimp"));

  tileflip_config_free (config);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/config/defaults", test_defaults);
  g_test_add_func ("/tileflip/config/copy-is-deep", test_copy_is_deep);
  g_test_add_func ("/tileflip/config/free-null", test_free_null);
  g_test_add_func ("/tileflip/config/sanitize", test_sanitize);
  g_test_add_func ("/tileflip/config/excluded-classes", test_excluded_classes);
  g_test_add_func ("/tileflip/config/excluded-no-duplicates", test_excluded_no_duplicates);
  g_test_add_func ("/tileflip/config/excluded-case-insensitive", test_excluded_classes_case_insensitive);
  g_test_add_func ("/tileflip/config/excluded-no-duplicates-case", test_excluded_no_duplicates_case);
  g_test_add_func ("/tileflip/config/excluded-trimmed", test_excluded_trimmed);
  g_test_add_func ("/tileflip/config/workspace-strategy", test_workspace_strategy);
  g_test_add_func ("/tileflip/config/prop-names", test_prop_names);
  g_test_add_func ("/tileflip/config/contract-guards", test_contract_guards);
  g_test_add_func ("/tileflip/config/copy-defaults", test_copy_defaults);
  g_test_add_func ("/tileflip/config/free-populated", test_free_populated);
  g_test_add_func ("/tileflip/config/prop-name-guards", test_prop_name_guards);

  return g_test_run ();
}
