/*
 * tileflip-dialog-probe.c
 *
 * One-shot diagnostic: does OUR dialog code, given a channel built exactly
 * like the plugin's (xfce4-panel + a /plugins/plugin-N property base),
 * persist settings when the user changes them?
 *
 * Simulates a user session programmatically:
 *   1. builds the real dialog on a probe channel (plugin-99),
 *   2. changes every control (as GTK signals them),
 *   3. reloads the config the way the plugin does on reopen,
 *   4. prints what survived.
 *
 * Development tool only. Run inside an X session.
 */

#include <gtk/gtk.h>
#include <xfconf/xfconf.h>

#include "tileflip-config.h"
#include "tileflip-dialog.h"
#include "tileflip-prefs.h"

static void
pump (void)
{
  while (gtk_events_pending ())
    gtk_main_iteration ();
}

/* Flips one control to a non-default value, letting GTK emit the exact
 * signals a user click would. */
static void
flip_control (GtkWidget *widget)
{
  if (GTK_IS_COMBO_BOX (widget))
    {
      GtkTreeModel *model = gtk_combo_box_get_model (GTK_COMBO_BOX (widget));
      gint n = gtk_tree_model_iter_n_children (model, NULL);

      gtk_combo_box_set_active (GTK_COMBO_BOX (widget), n - 1);
    }
  else if (GTK_IS_SPIN_BUTTON (widget))
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (widget), 11);
  else if (GTK_IS_SWITCH (widget))
    gtk_switch_set_active (GTK_SWITCH (widget), FALSE);
  else if (GTK_IS_ENTRY (widget))
    {
      const gchar *placeholder =
          gtk_entry_get_placeholder_text (GTK_ENTRY (widget));

      /* The shortcut entry has an accelerator placeholder; the excluded
       * classes entry has "e.g. Gimp, Steam". Give each a realistic value. */
      if (placeholder != NULL && g_str_has_prefix (placeholder, "<"))
        gtk_entry_set_text (GTK_ENTRY (widget), "<Control><Alt>t");
      else
        gtk_entry_set_text (GTK_ENTRY (widget), "gimp, steam");
    }
}

static void
walk_and_flip (GtkWidget *widget)
{
  if (GTK_IS_CONTAINER (widget))
    {
      GList *children = gtk_container_get_children (GTK_CONTAINER (widget));
      GList *l;

      for (l = children; l != NULL; l = l->next)
        walk_and_flip (l->data);

      g_list_free (children);
    }

  flip_control (widget);
}

int
main (int argc, char **argv)
{
  XfconfChannel *channel;
  TileflipConfig *config, *reloaded;
  GtkWidget *dialog;
  gint failures = 0;

  gtk_init (&argc, &argv);

  if (!xfconf_init (NULL))
    {
      g_printerr ("xfconf init failed\n");
      return 1;
    }

  /* Exactly like xfce_panel_plugin_xfconf_channel_new(), probe instance. */
  channel = xfconf_channel_new_with_property_base ("xfce4-panel",
                                                   "/plugins/plugin-99");

  /* Clean any leftovers from a previous run. */
  xfconf_channel_reset_property (channel, "/general", TRUE);
  pump ();

  /* What the plugin does on "configure-plugin": fresh load, then dialog. */
  config = tileflip_config_new ();
  tileflip_prefs_load_config (channel, config);
  /* -1: the probe exercises the general (non per-workspace) path. */
  dialog = tileflip_dialog_new (NULL, channel, config, -1);

  walk_and_flip (dialog);
  pump ();

  /* What the plugin does when the dialog reopens: fresh load. A brand-new
   * channel object is deliberate: the xfconf PropertyChanged broadcast
   * that updates an existing channel's cache is asynchronous, so reading
   * back through the same object would be a race. A fresh channel asks
   * xfconfd directly — the definition of "persisted". */
  {
    XfconfChannel *fresh = xfconf_channel_new_with_property_base (
        "xfce4-panel", "/plugins/plugin-99");

    reloaded = tileflip_config_new ();
    tileflip_prefs_load_config (fresh, reloaded);
    g_object_unref (fresh);
  }

  g_print ("strategy:     %d\n", reloaded->strategy);
  g_print ("gap:          %d\n", reloaded->gap);
  g_print ("auto_integrate: %d\n", reloaded->auto_integrate);
  g_print ("maximized:    %d\n", reloaded->maximized_policy);
  g_print ("shortcut:     %s\n", reloaded->shortcut != NULL ? reloaded->shortcut : "(none)");
  g_print ("excluded:     ");

  for (guint i = 0; i < reloaded->excluded_classes->len; i++)
    g_print ("%s%s", (gchar *) g_ptr_array_index (reloaded->excluded_classes, i),
             i + 1 < reloaded->excluded_classes->len ? ", " : "");

  g_print ("\n");

  if (reloaded->strategy != TILEFLIP_LAYOUT_GRID)
    { g_print ("FAIL: strategy not persisted\n"); failures++; }
  if (reloaded->gap != 11)
    { g_print ("FAIL: gap not persisted\n"); failures++; }
  if (reloaded->auto_integrate)
    { g_print ("FAIL: auto-integrate not persisted\n"); failures++; }
  if (reloaded->maximized_policy != TILEFLIP_MAXIMIZED_TILE)
    { g_print ("FAIL: maximized policy not persisted\n"); failures++; }
  if (g_strcmp0 (reloaded->shortcut, "<Control><Alt>t") != 0)
    { g_print ("FAIL: shortcut not persisted\n"); failures++; }
  if (reloaded->excluded_classes->len != 2)
    { g_print ("FAIL: excluded classes not persisted\n"); failures++; }

  g_print ("%s\n", failures == 0
      ? "RESULT: ALL PASS — the dialog persists everything"
      : "RESULT: FAILURES — the dialog loses settings");

  /* Destroy the dialog exactly like the panel does when it is closed: a
   * leak tied to the dialog's lifetime would surface at process exit. */
  gtk_widget_destroy (dialog);
  pump ();

  /* Leave plugin-99 in place for xfconf-query inspection, then clean. */
  xfconf_channel_reset_property (channel, "/general", TRUE);
  tileflip_config_free (reloaded);
  tileflip_config_free (config);
  g_object_unref (channel);
  xfconf_shutdown ();

  return failures == 0 ? 0 : 1;
}
