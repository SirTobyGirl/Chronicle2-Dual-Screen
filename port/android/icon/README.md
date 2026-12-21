# Launcher icon

`make_icon.py` draws the launcher icon from scratch: "DC" in gold-orange over a cave-green glow inside a ring of orbs,
echoing the title screen without using any of the game's art (CLAUDE.md constraint 2).

The lettering is [Uncial Antiqua](https://fonts.google.com/specimen/Uncial+Antiqua) by Astigmatic, under the SIL Open
Font License 1.1. Only the rendered picture is in the repo, not the font.

```bash
curl -LO https://raw.githubusercontent.com/google/fonts/main/ofl/uncialantiqua/UncialAntiqua-Regular.ttf
python make_icon.py UncialAntiqua-Regular.ttf out
cp out/ic_launcher_foreground.png out/ic_launcher_background.png ../app/src/main/res/drawable-nodpi/
```
