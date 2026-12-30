/*
 * tileflip-key.c
 *
 * One-shot diagnostic: send a global keyboard shortcut through XTest,
 * exactly as a real key press would reach the panel plugin's grab.
 *
 *   tileflip-key "<Control><Alt>t"
 *
 * Supports the <Control>, <Alt>, <Shift>, <Super> modifiers plus one
 * keysym name. Run inside an X session. Development tool only.
 */

#include <stdio.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

static unsigned int
parse_mod (const char *token)
{
  if (strcmp (token, "Control") == 0)  return ControlMask;
  if (strcmp (token, "Alt") == 0)      return Mod1Mask;
  if (strcmp (token, "Shift") == 0)    return ShiftMask;
  if (strcmp (token, "Super") == 0)    return Mod4Mask;
  return 0;
}

int
main (int argc, char **argv)
{
  Display      *display;
  char         *accel;
  char         *p;
  unsigned int  mods = 0;
  KeySym        keysym = 0;
  KeyCode       code;

  if (argc != 2)
    {
      fprintf (stderr, "usage: %s \"<Control><Alt>t\"\n", argv[0]);
      return 1;
    }

  display = XOpenDisplay (NULL);
  if (display == NULL)
    {
      fprintf (stderr, "cannot open display\n");
      return 1;
    }

  if (!XTestQueryExtension (display, &(int){0}, &(int){0},
                           &(int){0}, &(int){0}))
    {
      fprintf (stderr, "XTest not available\n");
      return 1;
    }

  accel = argv[1];
  p = accel;
  while (*p == '<')
    {
      char *end = strchr (p, '>');

      if (end == NULL)
        break;

      *end = '\0';
      mods |= parse_mod (p + 1);
      *end = '>';
      p = end + 1;
    }

  keysym = XStringToKeysym (p);
  if (keysym == 0)
    {
      fprintf (stderr, "unknown keysym: %s\n", p);
      return 1;
    }

  code = XKeysymToKeycode (display, keysym);

  if (mods & ControlMask) { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Control_L), True,  CurrentTime); }
  if (mods & Mod1Mask)    { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Alt_L),     True,  CurrentTime); }
  if (mods & ShiftMask)   { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Shift_L),   True,  CurrentTime); }
  if (mods & Mod4Mask)    { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Super_L),   True,  CurrentTime); }

  XTestFakeKeyEvent (display, code, True,  CurrentTime);
  XTestFakeKeyEvent (display, code, False, CurrentTime);

  if (mods & Mod4Mask)    { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Super_L),   False, CurrentTime); }
  if (mods & ShiftMask)   { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Shift_L),   False, CurrentTime); }
  if (mods & Mod1Mask)    { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Alt_L),     False, CurrentTime); }
  if (mods & ControlMask) { XTestFakeKeyEvent (display, XKeysymToKeycode (display, XK_Control_L), False, CurrentTime); }

  XSync (display, False);
  XCloseDisplay (display);
  return 0;
}
