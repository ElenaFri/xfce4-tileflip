/*
 * tileflip-grab-detect.c
 *
 * One-shot diagnostic: detect whether any other client passively grabs a
 * key combo on the root window. Issues the same XGrabKey inside an error
 * trap: a BadAccess error means another client already owns the combo.
 *
 *   tileflip-grab-detect <keycode> <modifiers>
 *
 * Development tool only. Run inside an X session.
 */

#include <stdio.h>
#include <stdlib.h>
#include <X11/Xlib.h>

static int got_bad_access = 0;

static int
error_handler (Display *display, XErrorEvent *event)
{
  (void) display;

  if (event->error_code == BadAccess)
    got_bad_access = 1;

  return 0;
}

int
main (int argc, char **argv)
{
  Display *display;
  Window   root;
  KeyCode  code;
  unsigned int mods;

  if (argc != 3)
    {
      fprintf (stderr, "usage: %s <keycode> <modifiermask>\n", argv[0]);
      return 2;
    }

  display = XOpenDisplay (NULL);
  if (display == NULL)
    {
      fprintf (stderr, "cannot open display\n");
      return 2;
    }

  root = DefaultRootWindow (display);
  code = (KeyCode) atoi (argv[1]);
  mods = (unsigned int) strtoul (argv[2], NULL, 0);

  XSynchronize (display, True);
  XSetErrorHandler (error_handler);

  XGrabKey (display, code, mods, root, False,
            GrabModeAsync, GrabModeAsync);
  XSync (display, False);

  if (got_bad_access)
    printf ("TAKEN (another client passively grabs this combo)\n");
  else
    {
      printf ("FREE\n");
      XUngrabKey (display, code, mods, root);
    }

  XSetErrorHandler (NULL);
  XCloseDisplay (display);
  return 0;
}
