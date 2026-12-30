/*
 * tileflip-wnck-probe.c
 *
 * One-shot diagnostic: what does our EXACT discovery construction see?
 * Same call sequence as the panel plugin (tileflip_window_list_new),
 * on the real session. Prints the records and the workspace filter.
 *
 * Development tool only. Run inside an X session.
 */

#include <stdio.h>
#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <gtk/gtk.h>
#include <glib.h>

#include "tileflip-config.h"
#include "tileflip-window-list-private.h"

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

int
main (int argc, char **argv)
{
  TileflipWindowList *list;
  guint i;

  gtk_init (&argc, &argv);

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  pump (1500);

  printf ("découverte: %u fenêtre(s)\n",
          tileflip_window_list_n_windows (list));

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);

      printf ("  0x%lx '%s' ws=%d type=%d min=%d max=%d fs=%d\n",
              record->xid, record->title, record->workspace,
              record->type, record->minimized, record->maximized,
              record->fullscreen);
    }

  tileflip_window_list_free (list);
  return EXIT_SUCCESS;
}
