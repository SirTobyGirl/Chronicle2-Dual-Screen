# Launcher icon

The icon is the Dark Chronicle logo on a cave-green glow, the user's choice (2026-12-21). This is a deliberate
exception to CLAUDE.md constraint 2: a launcher icon has to be inside the APK, it cannot be decoded from the disc image
at run time. The logo is a trademark of Sony Interactive Entertainment; the README's notice covers it.

`make_icon.py` builds the two layers from a copy of the logo on white (480x360; the source picture is not in the
repo, only the resulting icon):

```bash
python make_icon.py logo.jpg out
cp out/ic_launcher_foreground.png out/ic_launcher_background.png ../app/src/main/res/drawable-nodpi/
```
