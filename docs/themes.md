# Making a theme

A theme for Astral Control is a folder with a `theme.json` in it. Put the folder in

```
C:\Users\you\.config\astral\themes\
```

and it appears in the app within a second, without a restart. **Themes folder** in the app opens that place; **Add a theme** takes a zip of the folder, and so does dropping the folder or the zip on the window. A theme you added has a bin button beside it, which moves it to the Recycle Bin; the bundled ones stay.

## The smallest one

`aurora\theme.json`, with a picture beside it:

```json
{
  "format": 1,
  "name": "Aurora",
  "style": "xianxia",
  "wallpaper": "sky.jpg"
}
```

The desktop's colours come from the wallpaper by themselves.

## Everything it can say

| | |
|---|---|
| `format` | `1`. A later Astral may add things; a theme made for a newer format is refused with a message |
| `name` | up to 40 letters. The only entry that has to be there |
| `tagline`, `description`, `author` | shown in the app |
| `icon` | the name of a [Material symbol](https://fonts.google.com/icons), for a theme without a picture |
| `font` | the font its name is written in, one of those in `.local\share\fonts` |
| `accent` | `#rrggbb`, for its tagline. Without it, `primary` from `colors` |
| `style` | how bar, windows, clock, widgets and desktop are drawn, see below. Leave it out for the plain desktop |
| `lock` | another style's lock screen. Leave it out and the lock screen follows `style` |
| `effect` | the screen effect: `off`, `subtle` or `strong` |
| `wallpaper` | a png, jpg or webp in the theme's folder, or the name of one that comes with Astral. Leave it out to keep the user's |
| `mode` | `dark` or `light` |
| `scheme` | how colours are made from the wallpaper: `tonal-spot`, `content`, `fidelity`, `vibrant`, `expressive`, `fruit-salad`, `rainbow`, `neutral`, `monochrome`, `smart` |
| `contrast` | from -1 to 1 |
| `colors` | exact colours, instead of those from the wallpaper: `{"primary": "#2be39a", "tertiary": "#7de0ff"}`. The names are those in `.config\quickshell\colors\Colors.json`. Only for dark themes with a wallpaper in their own folder |
| `preview` | a 16:10 picture for the app. Without one it shows the wallpaper |
| `order` | place among the bundled themes |

A theme states the whole look: what it leaves out goes to the default, not to what the last theme had. Only the wallpaper stays when a theme has none.

Styles: `cosmos` `cyberpunk` `abyss` `gothic` `artdeco` `sekiro` `hud` `xianxia` `observatory` `newspaper` `zen` `terminal` `grimoire` `wabisabi` `siege` `devaloka` `wasteland`. The app reads this list from the shell (`services/DesktopTheme.qml`), so a style added there can be used at once.

The folder's name is the theme's id: small letters, digits, `-` and `_`.

## Sharing it

Zip the folder, with `theme.json` and its pictures, and send that. Whoever gets it uses **Add a theme**. Make sure you may pass the wallpaper on.

## When it doesn't work

The app shows a theme it can't read with a warning sign; click it for the reason. The same is in `.cache\astral\control.log`.

A theme is data. Nothing in it is run, pictures outside its folder are refused, and adding one copies only its `theme.json` and the pictures that names.

## Bundling one with Astral

Put the folder in `themes/` in this repository; both installers copy it, `AstralSetup.exe` from the next time it's [made](building.md). To draw its `preview.jpg` as the shell itself would, with Astral installed and turned off:

```
python tools/previews.py themes/aurora
```

That takes about half a minute for each different wallpaper. No name of yours ends up in the picture.
