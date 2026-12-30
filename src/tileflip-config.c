/*
 * tileflip-config.c
 *
 * Implementation of the pure configuration model.
 * See tileflip-config.h.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tileflip-config.h"

/* Sane ranges, clamped by tileflip_config_sanitize(). */
#define TILEFLIP_MIN_DIMENSION_FLOOR  100  /* below this, windows are unusable */
#define TILEFLIP_SPACING_LIMIT        200  /* gap/margin: at most a fifth of a panel-less screen */

/* A window class is a heap string: freeing it is plain g_free. */

static TileflipConfig *
tilefill_config_init (TileflipConfig *config)
{
  /* An equal split, running horizontally, is the concrete and predictable
   * default now that the dialog no longer offers an "automatic" mode.
   * Arrangement type and direction are two independent settings. */
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  config->gap = 0;
  config->margin = 0;
  /* A permissive floor: windows' own WM_NORMAL_HINTS minimums are the real
   * constraint, so keep this low enough that a vertical split of several
   * windows stays feasible (300px tall windows blocked a 4-way stack on a
   * 1170px workarea). */
  config->min_width = 300;
  config->min_height = 200;
  config->auto_integrate = TRUE;
  config->exclude_dialogs = TRUE;
  config->maximized_policy = TILEFLIP_MAXIMIZED_RELEASE;
  config->minimized_policy = TILEFLIP_MINIMIZED_RELEASE;
  config->shortcut = NULL;
  config->excluded_classes = g_ptr_array_new_with_free_func (g_free);

  return config;
}

TileflipConfig *
tileflip_config_new (void)
{
  return tilefill_config_init (g_new0 (TileflipConfig, 1));
}

TileflipConfig *
tileflip_config_copy (const TileflipConfig *config)
{
  TileflipConfig *copy;
  guint           i;

  if (config == NULL)
    return NULL;

  copy = tileflip_config_new ();

  copy->strategy = config->strategy;
  copy->orientation = config->orientation;
  copy->gap = config->gap;
  copy->margin = config->margin;
  copy->min_width = config->min_width;
  copy->min_height = config->min_height;
  copy->auto_integrate = config->auto_integrate;
  copy->exclude_dialogs = config->exclude_dialogs;
  copy->maximized_policy = config->maximized_policy;
  copy->minimized_policy = config->minimized_policy;
  copy->shortcut = g_strdup (config->shortcut);

  g_ptr_array_unref (copy->excluded_classes);
  copy->excluded_classes = g_ptr_array_new_with_free_func (g_free);
  for (i = 0; i < config->excluded_classes->len; i++)
    {
      g_ptr_array_add (copy->excluded_classes,
                       g_strdup (g_ptr_array_index (config->excluded_classes, i)));
    }

  return copy;
}

void
tileflip_config_free (TileflipConfig *config)
{
  if (config == NULL)
    return;

  g_free (config->shortcut);
  g_ptr_array_unref (config->excluded_classes);
  g_free (config);
}

void
tileflip_config_sanitize (TileflipConfig *config)
{
  if (config == NULL)
    return;

  config->gap = CLAMP (config->gap, 0, TILEFLIP_SPACING_LIMIT);
  config->margin = CLAMP (config->margin, 0, TILEFLIP_SPACING_LIMIT);
  config->min_width = CLAMP (config->min_width,
                              TILEFLIP_MIN_DIMENSION_FLOOR, 2000);
  config->min_height = CLAMP (config->min_height,
                              TILEFLIP_MIN_DIMENSION_FLOOR, 2000);
}

/* Case-insensitive comparison of two class names, with whitespace
 * trimmed from the stored entry (the user may type "  Gimp  "). Both
 * arguments are validated non-NULL by the callers. */
static gboolean
class_name_equal (const gchar *stored,
                  const gchar *queried)
{
  gsize len = strlen (stored);

  while (len > 0 && g_ascii_isspace (stored[len - 1]))
    len--;

  return g_ascii_strncasecmp (stored, queried, len) == 0
         && strlen (queried) == len;
}

gboolean
tileflip_config_excludes_class (const TileflipConfig *config,
                                const gchar          *wm_class)
{
  guint i;

  if (config == NULL || wm_class == NULL || wm_class[0] == '\0')
    return FALSE;

  for (i = 0; i < config->excluded_classes->len; i++)
    {
      if (class_name_equal (g_ptr_array_index (config->excluded_classes, i),
                            wm_class))
        return TRUE;
    }

  return FALSE;
}

void
tileflip_config_add_excluded (TileflipConfig *config,
                              const gchar    *wm_class)
{
  if (config == NULL || wm_class == NULL || wm_class[0] == '\0')
    return;

  if (tileflip_config_excludes_class (config, wm_class))
    return;

  /* Store trimmed: the dialog and xfconf are both cleaner without
   * stray spaces. */
  g_ptr_array_add (config->excluded_classes,
                   g_strstrip (g_strdup (wm_class)));
}

/*
 * The arrangement a workspace tiles with: its own explicit setting when a
 * per-workspace config is given, the general preference otherwise, and a
 * safe default when neither is available. Type and direction resolve the
 * same way through two independent helpers.
 */
TileflipLayoutStrategy
tileflip_workspace_strategy (const TileflipConfig          *config,
                            const TileflipWorkspaceConfig   *workspace)
{
  if (workspace != NULL)
    return workspace->strategy;

  return config != NULL ? config->strategy : TILEFLIP_LAYOUT_SPLIT;
}

TileflipOrientation
tileflip_workspace_orientation (const TileflipConfig          *config,
                               const TileflipWorkspaceConfig  *workspace)
{
  if (workspace != NULL)
    return workspace->orientation;

  return config != NULL ? config->orientation : TILEFLIP_ORIENTATION_HORIZONTAL;
}

TileflipWorkspaceConfig *
tileflip_workspace_config_new (void)
{
  TileflipWorkspaceConfig *workspace = g_new0 (TileflipWorkspaceConfig, 1);

  workspace->enabled = TRUE;
  workspace->strategy = TILEFLIP_LAYOUT_SPLIT;
  workspace->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;

  return workspace;
}

void
tileflip_workspace_config_free (TileflipWorkspaceConfig *workspace)
{
  g_free (workspace);
}

const gchar *
tileflip_config_prop_name (const gchar *leaf)
{
  static gchar buffer[128];

  g_return_val_if_fail (leaf != NULL, "/general");

  g_snprintf (buffer, sizeof (buffer), "/general/%s", leaf);

  return buffer;
}

const gchar *
tileflip_workspace_prop_name (gint         number,
                              const gchar *leaf)
{
  static gchar buffer[128];

  g_return_val_if_fail (leaf != NULL, "/workspaces");

  /* Negative numbers are clamped: a workspace id that the window manager
   * cannot have must not forge a property path. */
  if (number < 0)
    number = 0;

  g_snprintf (buffer, sizeof (buffer), "/workspaces/%d/%s", number, leaf);

  return buffer;
}
