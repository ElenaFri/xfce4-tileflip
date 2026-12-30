/*
 * tileflip-channel-probe.c
 *
 * One-shot diagnostic: what does xfconf_channel_new_with_property_base
 * do with an absolute property name ("/general/layout") versus a relative
 * one ("probe")? Reproduces exactly what the plugin's channel does.
 *
 * Prints where each value actually lands. Run inside an X session.
 */

#include <stdio.h>
#include <xfconf/xfconf.h>

int
main (void)
{
  XfconfChannel *channel;
  GError        *error = NULL;
  gint           value;

  if (!xfconf_init (&error))
    {
      fprintf (stderr, "xfconf init failed: %s\n", error->message);
      return 1;
    }

  /* Same construction as xfce_panel_plugin_xfconf_channel_new(), but on
   * a plugin id that cannot exist (98) to avoid touching real config. */
  channel = xfconf_channel_new_with_property_base ("xfce4-panel",
                                                   "/plugins/plugin-98");

  xfconf_channel_set_int (channel, "/general/layout", 2);
  xfconf_channel_set_int (channel, "probe", 7);

  g_print ("absolute get: %d\n",
          xfconf_channel_get_int (channel, "/general/layout", -1));
  g_print ("relative get: %d\n",
          xfconf_channel_get_int (channel, "probe", -1));

  value = xfconf_channel_get_int (channel, "/plugins/plugin-98/probe", -1);
  g_print ("full path get (/plugins/plugin-98/probe): %d\n", value);
  value = xfconf_channel_get_int (channel, "/plugins/plugin-98/general/layout", -1);
  g_print ("full path get (/plugins/plugin-98/general/layout): %d\n", value);
  value = xfconf_channel_get_int (channel, "/plugins/plugin-98//general/layout", -1);
  g_print ("full path get (/plugins/plugin-98//general/layout): %d\n", value);

  /* The caller inspects xfconf-query output, then cleans up manually. */

  g_object_unref (channel);
  xfconf_shutdown ();
  return 0;
}
