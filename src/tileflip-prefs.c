/*
 * tileflip-prefs.c
 *
 * The xfconf persistence for TileFlip, without GTK: reading and writing
 * the plugin's preferences channel. Shared by the panel plugin (through
 * its xfconf channel) and the verification tools (through a test
 * channel). The dialog itself lives in tileflip-dialog.c.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <xfconf/xfconf.h>

#include "tileflip-prefs.h"

/*
 * GPtrArray free func for GValue* entries: g_value_unset() alone clears the
 * contents but leaves the struct itself allocated — free both (the entries
 * are g_new0'd per saved setting; a free_func of bare g_value_unset was
 * leaking one struct per entry).
 */
static void
value_free (gpointer data)
{
  GValue *value = data;

  g_value_unset (value);
  g_free (value);
}

/*
 * Loads the general preferences from the channel into @config, applying
 * defaults for missing properties (first run, reset, or a half-deleted
 * configuration).
 */
void
tileflip_prefs_load_config (XfconfChannel *channel,
                            TileflipConfig *config)
{
  const gchar *name;

  g_return_if_fail (channel != NULL);
  g_return_if_fail (config != NULL);

  config->strategy = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("layout"),
      TILEFLIP_LAYOUT_SPLIT);
  config->orientation = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("orientation"),
      TILEFLIP_ORIENTATION_HORIZONTAL);
  config->gap = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("gap"), 0);
  config->margin = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("margin"), 0);
  config->min_width = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("min-width"), 300);
  config->min_height = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("min-height"), 200);
  config->auto_integrate = xfconf_channel_get_bool (
      channel, tileflip_config_prop_name ("auto-integrate"), TRUE);
  config->exclude_dialogs = xfconf_channel_get_bool (
      channel, tileflip_config_prop_name ("exclude-dialogs"), TRUE);
  config->maximized_policy = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("maximized-policy"),
      TILEFLIP_MAXIMIZED_RELEASE);
  config->minimized_policy = xfconf_channel_get_int (
      channel, tileflip_config_prop_name ("minimized-policy"),
      TILEFLIP_MINIMIZED_RELEASE);

  g_free (config->shortcut);
  name = tileflip_config_prop_name ("shortcut");
  /* xfconf_channel_get_string() returns a newly allocated string: take
   * ownership directly (a g_strdup here would leak the original). */
  config->shortcut = xfconf_channel_has_property (channel, name)
                       ? xfconf_channel_get_string (channel, name, NULL)
                       : NULL;

  /* The excluded classes travel as a GPtrArray of GValue strings. */
  g_ptr_array_set_size (config->excluded_classes, 0);
  {
    GPtrArray *stored = xfconf_channel_get_arrayv (
        channel, tileflip_config_prop_name ("excluded-classes"));

    if (stored != NULL)
      {
        guint i;

        for (i = 0; i < stored->len; i++)
          {
            const GValue *value = g_ptr_array_index (stored, i);
            const gchar *klass = G_VALUE_HOLDS_STRING (value)
                                   ? g_value_get_string (value)
                                   : NULL;

            if (klass != NULL && klass[0] != '\0')
              g_ptr_array_add (config->excluded_classes, g_strdup (klass));
          }

        xfconf_array_free (stored);
      }
  }

  tileflip_config_sanitize (config);
}

/* Persists the general preferences. */
void
tileflip_prefs_save_config (XfconfChannel *channel,
                            const TileflipConfig *config)
{
  const gchar *name;

  g_return_if_fail (channel != NULL);
  g_return_if_fail (config != NULL);

  name = tileflip_config_prop_name ("layout");
  xfconf_channel_set_int (channel, name, config->strategy);
  name = tileflip_config_prop_name ("orientation");
  xfconf_channel_set_int (channel, name, config->orientation);
  name = tileflip_config_prop_name ("gap");
  xfconf_channel_set_int (channel, name, config->gap);
  name = tileflip_config_prop_name ("margin");
  xfconf_channel_set_int (channel, name, config->margin);
  name = tileflip_config_prop_name ("min-width");
  xfconf_channel_set_int (channel, name, config->min_width);
  name = tileflip_config_prop_name ("min-height");
  xfconf_channel_set_int (channel, name, config->min_height);
  name = tileflip_config_prop_name ("auto-integrate");
  xfconf_channel_set_bool (channel, name, config->auto_integrate);
  name = tileflip_config_prop_name ("exclude-dialogs");
  xfconf_channel_set_bool (channel, name, config->exclude_dialogs);
  name = tileflip_config_prop_name ("maximized-policy");
  xfconf_channel_set_int (channel, name, config->maximized_policy);
  name = tileflip_config_prop_name ("minimized-policy");
  xfconf_channel_set_int (channel, name, config->minimized_policy);

  name = tileflip_config_prop_name ("shortcut");
  if (config->shortcut != NULL && config->shortcut[0] != '\0')
    xfconf_channel_set_string (channel, name, config->shortcut);
  else if (xfconf_channel_has_property (channel, name))
    xfconf_channel_reset_property (channel, name, FALSE);

  {
    GPtrArray *stored = g_ptr_array_new_with_free_func (value_free);
    guint      i;

    for (i = 0; i < config->excluded_classes->len; i++)
      {
        GValue *value = g_new0 (GValue, 1);

        g_value_init (value, G_TYPE_STRING);
        g_value_set_string (value,
                            g_ptr_array_index (config->excluded_classes, i));
        g_ptr_array_add (stored, value);
      }

    xfconf_channel_set_arrayv (
        channel, tileflip_config_prop_name ("excluded-classes"), stored);
    g_ptr_array_unref (stored);
  }
}

/*
 * Loads the preferences of one workspace, defaulting to the general
 * behaviour for missing properties (new workspace, deleted configuration).
 */
TileflipWorkspaceConfig *
tileflip_prefs_load_workspace (XfconfChannel *channel,
                               gint           number)
{
  TileflipWorkspaceConfig *workspace = tileflip_workspace_config_new ();

  g_return_val_if_fail (channel != NULL, workspace);

  workspace->enabled = xfconf_channel_get_bool (
      channel, tileflip_workspace_prop_name (number, "enabled"), TRUE);
  workspace->strategy = xfconf_channel_get_int (
      channel, tileflip_workspace_prop_name (number, "layout"),
      TILEFLIP_LAYOUT_SPLIT);
  workspace->orientation = xfconf_channel_get_int (
      channel, tileflip_workspace_prop_name (number, "orientation"),
      TILEFLIP_ORIENTATION_HORIZONTAL);

  return workspace;
}

void
tileflip_prefs_save_workspace (XfconfChannel               *channel,
                               gint                         number,
                               const TileflipWorkspaceConfig *workspace)
{
  g_return_if_fail (channel != NULL);
  g_return_if_fail (workspace != NULL);

  xfconf_channel_set_bool (
      channel, tileflip_workspace_prop_name (number, "enabled"),
      workspace->enabled);
  xfconf_channel_set_int (
      channel, tileflip_workspace_prop_name (number, "layout"),
      workspace->strategy);
  xfconf_channel_set_int (
      channel, tileflip_workspace_prop_name (number, "orientation"),
      workspace->orientation);
}
