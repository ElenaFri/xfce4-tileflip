/*
 * tileflip-xclick.c
 *
 * One-shot diagnostic: walk the X window tree below a given window and
 * print every mapped child with its absolute geometry — or XTest-click
 * the centre of a given window.
 *
 *   tileflip-xclick list 0x800003          # dump the subtree
 *   tileflip-xclick click 0x2a00004        # click at the centre
 *
 * Development tool only. Run inside an X session.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>

static int
dump_level (Display *display,
            Window   window,
            int      depth)
{
  Window  root, parent;
  Window *children = NULL;
  unsigned int n = 0;
  unsigned int i;

  if (XQueryTree (display, window, &root, &parent, &children, &n) == 0)
    return 1;

  for (i = 0; i < n; i++)
    {
      XWindowAttributes attrs;
      Window            child;
      int               rx = 0, ry = 0;

      if (XGetWindowAttributes (display, children[i], &attrs) == 0
          || attrs.map_state != IsViewable)
        continue;

      XTranslateCoordinates (display, children[i], root,
                             0, 0, &rx, &ry, &child);

      printf ("%*s0x%lx  (%d,%d) %dx%d\n", depth * 2, "",
              (unsigned long) children[i], rx, ry,
              attrs.width, attrs.height);

      dump_level (display, children[i], depth + 1);
    }

  if (children != NULL)
    XFree (children);

  return 0;
}

static int
click_window (Display *display,
              Window   target)
{
  XWindowAttributes attrs;
  Window            root, child;
  int               rx = 0, ry = 0;

  if (XGetWindowAttributes (display, target, &attrs) == 0)
    {
      fprintf (stderr, "cannot get attributes\n");
      return 1;
    }

  root = XDefaultRootWindow (display);
  XTranslateCoordinates (display, target, root,
                         attrs.width / 2, attrs.height / 2,
                         &rx, &ry, &child);

  XSynchronize (display, True);

  XTestFakeMotionEvent (display, -1, rx, ry, CurrentTime);
  XTestFakeButtonEvent (display, 1, True, CurrentTime);
  XTestFakeButtonEvent (display, 1, False, CurrentTime);
  XSync (display, False);

  printf ("clicked at (%d,%d)\n", rx, ry);
  return 0;
}

int
main (int argc, char **argv)
{
  Display *display;

  if (argc != 3)
    {
      fprintf (stderr, "usage: %s list|click <window-id>\n", argv[0]);
      return 2;
    }

  display = XOpenDisplay (NULL);
  if (display == NULL)
    {
      fprintf (stderr, "cannot open display\n");
      return 2;
    }

  if (strcmp (argv[1], "list") == 0)
    dump_level (display, (Window) strtoul (argv[2], NULL, 0), 0);
  else if (strcmp (argv[1], "click") == 0)
    click_window (display, (Window) strtoul (argv[2], NULL, 0));
  else
    {
      fprintf (stderr, "unknown mode %s\n", argv[1]);
      return 2;
    }

  XCloseDisplay (display);
  return 0;
}
