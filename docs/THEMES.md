# Themes

Reckon's colors come from themes, the ones of
[igitt](https://github.com/iam-peter/igitt), whose Qt Quick Controls style
Reckon shares with Cache and the Trainingsplaner. A theme is a JSON file
with a palette and the color *roles* made from it, which the controls and
Reckon's own display, editor and graphs use. These come with it:

- Light and Dark, igitt's own
- [Dracula](https://draculatheme.com) and its light counterpart Alucard
- [Catppuccin](https://catppuccin.com) Latte, Frappé, Macchiato and Mocha

Settings › Settings… › Theme picks one of them, or System: Light or Dark,
as the system is.

## Your own themes

Put a `.json` file in the theme folder. Settings shows where that is, and
its button opens it:

| System  | Folder                               |
| ------- | ------------------------------------ |
| Linux   | `~/.config/reckon/themes`            |
| macOS   | `~/Library/Preferences/reckon/themes` |
| Windows | `%LOCALAPPDATA%\reckon\themes`       |

The file name without `.json` is the theme's id. Reckon reads the folder
again whenever a file in it changes, so a theme can be written while Reckon
shows it. What is wrong with a theme shows in Settings below the theme
choice, and on the terminal Reckon was started from (as `igitt.theme`, the style's name).

A theme only needs the roles it changes; everything else comes from the
theme below it. This one is Catppuccin Mocha with a pink accent:

```json
{
    "name": "Mocha, pink",
    "inherits": "catppuccin-mocha",
    "roles": {
        "primary_default": "pink",
        "stroke_focus": "pink"
    }
}
```

A file with the id of a built-in theme (`dracula.json`) takes its place in
the list and builds on it.

## The file

```json
{
    "name": "Nord",
    "dark": true,
    "inherits": "dark",
    "colors": {
        "polar_night_0": "#2e3440",
        "frost_2": "#81a1c1"
    },
    "roles": {
        "background_elevated": "polar_night_0",
        "primary_default": "frost_2",
        "dim": "polar_night_0@0.6"
    }
}
```

- **name** is what Settings lists. A file without one is skipped.
- **dark** says whether it is a dark theme, which the window frames
  follow where the system lets them. Without it the theme is as dark as
  the one below it.
- **inherits** is the id of the theme below it. Without it that is `dark`
  for a dark theme and `light` for any other.
- **colors** is the palette: names of your choice, each a `#rrggbb` or
  `#rrggbbaa` color.
- **roles** gives roles their values (see below). A color is a name from
  the palette or a `#rrggbb` or `#rrggbbaa` color. Either can take an
  opacity after an `@`, from 0 to 1: `"crust@0.6"`. As in CSS, the opacity
  in `#rrggbbaa` comes last.

The palette and the roles of a theme go over those of the theme below it,
and only then are the roles read. So a theme that only changes colors of
its palette recolors every role below it that uses them:

```json
{
    "name": "Mocha, pink",
    "inherits": "catppuccin-mocha",
    "colors": { "mauve": "#f5c2e7" }
}
```

A role whose value cannot be read keeps the one of the theme below it.

## Roles

The style's controls use every role; igitt's
[docs/THEMES.md](https://github.com/iam-peter/igitt/blob/main/docs/THEMES.md)
lists them all, with what each colors there. Each role is a color, except
`graph_lanes` (a list of colors) and `shadow_strength` (a number).
Reckon's own items take theirs from these:

| Role                  | In Reckon                                          |
| --------------------- | -------------------------------------------------- |
| `text_default`        | Results, the expression line's text                |
| `text_muted`          | Expressions in the history, the result while typing, the graph's axes and tick labels |
| `danger_default`      | Errors                                             |
| `stroke_subtle`       | The lines between entries, the graph's grid        |
| `primary_default`     | The entry under the pointer or being edited, text selections |
| `info_default`        | The flash of an entry that changed                 |
| `field_default`, `field_hover`, `stroke_field`, `stroke_focus` | The expression line and an entry edited in place |
| `syntax_number`       | Numbers in an expression, set bits in the bit field |
| `syntax_string`       | Text in quotes                                     |
| `syntax_function`     | Functions                                          |
| `syntax_preprocessor` | Variables                                          |
| `syntax_comment`      | Operators and the words of blocks (`for`, `end` …) |
| `background_elevated` | The paper of graphs and of the Algebra view        |
| `graph_lanes`         | Curves, plotted series and vectors, one color after the other |

The built-in themes in [src/style/themes](../src/style/themes) give every
role a value, `light.json` and `dark.json` without building on another.
The style and the themes are igitt's, taken unchanged, so that fixes can go
both ways by copying `src/style`.
