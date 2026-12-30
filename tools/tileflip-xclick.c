/*
 * tileflip-xclick.c
 *
 * One-shot diagnostic: walk the X window tree below a given window and
 * print every mapped child with its absolute geometry — or XTest-click
 * the centre of a given window.
 *
 *   tileflip-xclick list 0x800003          # dump the subtree
 *   tileflip-xclick click 0x2a00004        # left-click at the centre
 *   tileflip-xclick rclick 0x2a00004       # right-click at the centre
 *   tileflip-xclick moveclick <X> <Y>     # left-click at (X,Y)
 *
 * Development tool only. Run inside an X session.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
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

/* Clicks mouse button @button at absolute (X,Y), pausing after the cursor
 * move so a screen recording shows the pointer there. */
static int
click_at (Display *display,
          int      x,
          int      y,
          int      button)
{
  XSynchronize (display, True);

  XTestFakeMotionEvent (display, -1, x, y, CurrentTime);
  XSync (display, False);
  usleep (400000);
  XTestFakeButtonEvent (display, button, True, CurrentTime);
  XSync (display, False);
  usleep (700000);
  XTestFakeButtonEvent (display, button, False, CurrentTime);
  XSync (display, False);

  printf ("clicked button %d at (%d,%d)\n", button, x, y);
  return 0;
}

/*
 * Menu selection, the way a real user does it: press at (X1,Y1) — the
 * menu pops up under the pointer — glide the cursor to the item at
 * (X2,Y2), pause so a screen recording shows the highlight, release:
 * the item activates. This is the reliable path for popup menus; a
 * quick press+release can dismiss the menu instead of selecting.
 */
static int
drag_click (Display *display,
            int       x1, int y1,
            int       x2, int y2,
            int       button)
{
  XSynchronize (display, True);

  XTestFakeMotionEvent (display, -1, x1, y1, CurrentTime);
  XSync (display, False);
  usleep (400000);
  XTestFakeButtonEvent (display, button, True, CurrentTime);
  XSync (display, False);
  usleep (700000); /* the menu pops under the pressed pointer */

  /* Glide to the item: several small steps, visible in a recording. */
  {
    int steps = 10;
    int i;

    for (i = 1; i <= steps; i++)
      {
        int x = x1 + (x2 - x1) * i / steps;
        int y = y1 + (y2 - y1) * i / steps;

        XTestFakeMotionEvent (display, -1, x, y, CurrentTime);
        usleep (30000);
      }
  }

  XSync (display, False);
  usleep (400000); /* the item highlights */
  XTestFakeButtonEvent (display, button, False, CurrentTime);
  XSync (display, False);

  printf ("drag-clicked button %d (%d,%d) -> (%d,%d)\n",
          button, x1, y1, x2, y2);
  return 0;
}

/*
 * Menu navigation, phase 1: press at (X,Y) and LEAVE THE BUTTON
 * PRESSED, so the popup menu stays open for analysis. The button state
 * lives in the X server, not in this process: a later invocation
 * (movrelease) completes the selection.
 */
static int
press_hold (Display *display,
             int       x,
             int       y,
             int       button)
{
  XSynchronize (display, True);

  XTestFakeMotionEvent (display, -1, x, y, CurrentTime);
  XSync (display, False);
  usleep (400000);
  XTestFakeButtonEvent (display, button, True, CurrentTime);
  XSync (display, False);

  printf ("button %d pressed at (%d,%d), held\n", button, x, y);
  return 0;
}

/*
 * Menu navigation, phase 2: glide the (held) pointer to (X,Y), pause so
 * the item highlights — visible in a screen recording — then release,
 * activating the item under the pointer.
 */
static int
move_release (Display *display,
              int       x,
              int       y,
              int       button)
{
  {
    int steps = 10;
    int i;

    for (i = 1; i <= steps; i++)
      {
        /* glide from the current position: fetch it first */
        int cx, cy, rootx, rooty, childx, childy;
        Window root, child;
        unsigned int mask;

        if (XQueryPointer (display, DefaultRootWindow (display),
                           &root, &child, &rootx, &rooty,
                           &childx, &childy, &mask))
          {
            cx = rootx + (x - rootx) * i / steps;
            cy = rooty + (y - rooty) * i / steps;
          }
        else
          {
            cx = x;
            cy = y;
          }

        XTestFakeMotionEvent (display, -1, cx, cy, CurrentTime);
        usleep (30000);
      }
  }

  XSync (display, False);
  usleep (400000);
  XTestFakeButtonEvent (display, button, False, CurrentTime);
  XSync (display, False);

  printf ("button %d released at (%d,%d)\n", button, x, y);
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

  return click_at (display, rx, ry, 1);
}

int
main (int argc, char **argv)
{
  Display *display;

  if (argc == 6 && strcmp (argv[1], "dragclick") == 0)
    {
      display = XOpenDisplay (NULL);
      if (display == NULL)
        { fprintf (stderr, "cannot open display\n"); return 2; }
      drag_click (display, atoi (argv[2]), atoi (argv[3]),
                  atoi (argv[4]), atoi (argv[5]), 3);
      XCloseDisplay (display);
      return 0;
    }

  if (argc == 4 && strcmp (argv[1], "presshold") == 0)
    {
      display = XOpenDisplay (NULL);
      if (display == NULL)
        { fprintf (stderr, "cannot open display\n"); return 2; }
      press_hold (display, atoi (argv[2]), atoi (argv[3]), 3);
      XCloseDisplay (display);
      return 0;
    }

  if (argc == 4 && strcmp (argv[1], "movrelease") == 0)
    {
      display = XOpenDisplay (NULL);
      if (display == NULL)
        { fprintf (stderr, "cannot open display\n"); return 2; }
      move_release (display, atoi (argv[2]), atoi (argv[3]), 3);
      XCloseDisplay (display);
      return 0;
    }

  if (argc == 4 && strcmp (argv[1], "moveclick") == 0)
    {
      display = XOpenDisplay (NULL);
      if (display == NULL)
        { fprintf (stderr, "cannot open display\n"); return 2; }
      click_at (display, atoi (argv[2]), atoi (argv[3]), 1);
      XCloseDisplay (display);
      return 0;
    }

  if (argc != 3)
    {
      fprintf (stderr, "usage: %s list|click|rclick <window-id>\n"
                       "       %s moveclick <X> <Y>\n", argv[0], argv[0]);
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
  else if (strcmp (argv[1], "rclick") == 0)
    {
      /* Right-click: reuse the centre calculation, button 3. */
      XWindowAttributes attrs;
      Window root, child;
      int rx = 0, ry = 0;
      Window target = (Window) strtoul (argv[2], NULL, 0);

      if (XGetWindowAttributes (display, target, &attrs) == 0)
        { fprintf (stderr, "cannot get attributes\n"); return 1; }
      root = XDefaultRootWindow (display);
      XTranslateCoordinates (display, target, root,
                            attrs.width / 2, attrs.height / 2, &rx, &ry, &child);
      click_at (display, rx, ry, 3);
    }
  else
    {
      fprintf (stderr, "unknown mode %s\n", argv[1]);
      return 2;
    }

  XCloseDisplay (display);
  return 0;
}
