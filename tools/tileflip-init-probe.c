/*
 * tileflip-init-probe.c
 *
 * One-shot diagnostic: what does xfconf_channel_new_with_property_base
 * return when xfconf_init() has NOT been called — the exact situation of
 * a panel plugin inside the external wrapper process?
 *
 *   tileflip-init-probe noinit
 *   tileflip-init-probe init
 *
 * Development tool only.
 */

#include <stdio.h>
#include <string.h>
#include <xfconf/xfconf.h>

int
main (int argc, char **argv)
{
  XfconfChannel *channel;

  if (argc < 2)
    {
      fprintf (stderr, "usage: %s init|noinit\n", argv[0]);
      return 2;
    }

  if (strcmp (argv[1], "init") == 0
      && !xfconf_init (NULL))
    {
      fprintf (stderr, "xfconf init failed\n");
      return 1;
    }

  channel = xfconf_channel_new_with_property_base ("xfce4-panel",
                                                  "/plugins/plugin-98");

  printf ("channel = %p\n", (void *) channel);

  if (channel != NULL)
    {
      printf ("read: %d\n", xfconf_channel_get_int (channel, "/general/gap", -1));
      printf ("write ok: %d\n",
              xfconf_channel_set_int (channel, "/general/gap", 42));
      g_object_unref (channel);
    }

  xfconf_shutdown ();
  return 0;
}
