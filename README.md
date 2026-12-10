<p align="center">
  <img src="src/logo/reckon.svg" width="128" height="128" alt="">
</p>

<h1 align="center">Reckon</h1>

A calculator in the spirit of [SpeedCrunch](https://www.speedcrunch.org/),
written with Qt Quick: you type expressions, they go into a history with
their results, and variables and your own functions stay around. The
history is live, like QML bindings: change an entry and everything that
depends on it follows. Numbers have 50 significant digits, as in
SpeedCrunch. On top of what SpeedCrunch does, Reckon converts units and
currencies, plots curves the way the old macOS Grapher did, `y = f(x)`
as well as parametric, polar and implicit ones and shaded regions,
computes with vectors and matrices and draws them the way GeoGebra
does, takes derivatives and solves equations symbolically, and runs
JavaScript against the calculator, so a few lines of script can define
functions, fill variables and plot data the way MATLAB does.

![Reckon's Calculator tab with a few expressions and the side panel](docs/screenshots/main.png)

## Download

Every night with new commits, the
[nightly release](https://github.com/iam-peter/reckon/releases/tag/nightly)
is rebuilt for Linux (an AppImage), Windows and macOS. The macOS app isn't
signed: open it with a right click and Open the first time.

On Debian and Ubuntu, Reckon can come from its APT repository instead,
which brings its own Qt. Its `stable` channel follows releases and is
empty until the first one, so until then put `nightly` in its place
below, which follows the nightly builds:

```bash
sudo curl -fsSLo /usr/share/keyrings/reckon-archive-keyring.asc https://iam-peter.github.io/reckon/key.asc
echo "deb [signed-by=/usr/share/keyrings/reckon-archive-keyring.asc] https://iam-peter.github.io/reckon/apt stable main" | sudo tee /etc/apt/sources.list.d/reckon.list
sudo apt update && sudo apt install reckon
```

## Using it

The window has four tabs, Calculator, Graph, Script and Algebra, with
the side panel next to them; the View menu switches between them. The
Calculator tab is the display with the expression line under it. Enter
evaluates; the result appears under the expression, right-aligned, and
becomes `ans`. While typing, the result so far shows above the line, the
expression is colored by what its parts are, and a popup completes the
names of functions and variables (Tab or Enter takes one). Up and Down
walk through earlier expressions, Escape clears the line. A click on a
result in the display puts its name, such as `$3`, into the line; the
entry's menu inserts the value or the expression instead. The keypad,
part of the Calculator tab, has the digits, operators and common
functions for clicking.

The bit field (View → Bit Field, Ctrl+Shift+B) shows the 64 bits of
what is typed, or of the last result when the line is empty, in two's
complement. A click on a bit flips it and puts the number the bits now
make into the line; the buttons beside them clear, invert and shift
them. Only whole numbers that fit in 64 bits have bits to show.

The side panel has the variables, the built-in functions, a table of
constants, the history and your own functions, each with a search box.
It serves all four tabs: a click inserts the name into the current
tab's input, the expression line, the curve typed in last, the script
at its cursor, or the Algebra tab's line.

The variables tab manages the variables. The plus and the pencil open
one editor for `name = expression`, empty to add a variable or filled
in to change one; it says what is wrong with the text while you type,
and Enter applies it once nothing is. A new name there renames the
variable everywhere it is used. The cross removes one, as it does your
functions, and a badge counts the entries, functions and graph curves
using each.

| Keys | Does |
| --- | --- |
| Enter | Evaluate the expression line |
| Up, Down | Earlier expressions, or the completions while they show |
| Escape | Close the completions, clear the line, or leave an edit |
| Ctrl+L, Ctrl+G, Ctrl+J, Ctrl+B | Calculator, Graph, Script or Algebra tab |
| Ctrl+P, Ctrl+K | Show or hide the side panel, the keypad |
| Ctrl+Shift+B | Show or hide the bit field |
| Ctrl+1 … Ctrl+5 | Variables, functions, constants, history, your functions |
| Ctrl+R, Ctrl+E | Copy `ans`, the last entry's expression |
| Ctrl+Enter | Run the script, in the script editor |
| Ctrl+N, Ctrl+O, Ctrl+S | New, open and save a session |

### A live history

Each entry in the display is a result with a name, `$1`, `$2` and so on,
that later expressions can use like a variable. Variables and functions
are bindings, as in QML: `b = a * 2` binds `b` to `a * 2` rather than
copying a number, and `f(x) = x * k` reads `k` whenever it runs.

- A double-click on an expression, or Edit in its menu, edits it in
  place. Enter evaluates the change and every entry that depends on it,
  however indirectly, and those entries light up briefly. Escape leaves
  the entry as it was. Delete in the menu removes an entry.
- The latest entry defining a name wins, wherever the entries using it
  are. After `x = 1`, `y = x * 2`, then `x = 5`, `y` is 10; the first
  entry is dimmed with a note saying where `x` is defined now. An entry
  may use a name that only a later entry defines.
- `ans` is the nearest result above the entry, skipping function
  definitions and errors, so editing that entry updates the one below.
  A variable assignment such as `x = 7` is a result too.
- Names that depend on themselves are a binding loop, an error on every
  entry in the loop: `x = x + 1` says `x depends on itself`. Assignments
  only go at the start of an entry, where they bind; `1 + (y = 2)` is an
  error in the history.
- Only what depends on a change is evaluated again, so `random()`
  keeps its value until something it reads changes. Entries using
  trigonometry follow the angle unit.
- Variables and functions an entry defines say so in the side panel.
  Adding a variable there adds an entry binding it, and editing one edits
  its entry. Removing one takes the assignment out of every entry making
  it, and everything using it, entries, functions and curves, gets its
  last value written in instead, so `y = x * 2` becomes `y = 5 * 2` and
  keeps its result. Removing such a function removes its definitions.
  Clearing the history keeps their last values as plain variables and
  functions.

### Expressions

- Numbers: `1.5e3`, `.5`, `0x1F`, `0b101`, `0o17`.
- Operators: `+ - * / ^` (also `**`), `!` for factorials, `mod` or `%`,
  `div` for integer division, `and or xor not` (also `& | ~`), `shl shr`
  (also `<< >>`), and the comparisons `== != < > <= >=`, which give 1 or
  0. `-2^2` is -4, `2^3^2` is 512.
- Multiplication without a sign: `2x`, `2(3 + 4)`, `2 pi`, `(1 + 1)(2 + 2)`.
- Variables: `x = 5`, also chained, `a = b = 1`. `pi`, `e` and `ans` are
  built in, and `$3` is the result of entry 3.
- Several statements on one line, apart by `;`, become entries of their
  own: `a = 2; b = a^2`. Inside brackets `;` still ends a row.
- Functions: `f(x, y) = x^2 + y` defines one, then `f(3, 1)`. The
  built-in ones are listed in the side panel: trigonometry (in radians or
  degrees, see the status bar), hyperbolics, logarithms, rounding,
  statistics of any number of values (`min`, `max`, `sum`, `average`,
  `median`, `stddev` …), `gcd`, `lcm`, `binomial`, `gamma`, and more.
- Vectors, as MATLAB has them: ranges `1:5` and `0:0.1:1`, and
  brackets, `[1, 2, 3]` or `[1 2 3]`, with vectors among the elements
  spliced in. Arithmetic, comparisons and functions go element by
  element, a number going with every element: `v.^2 - 1`, `2 * v`,
  `sqrt(1:4)`. Two vectors multiply with `.*`, divide with `./` and raise
  with `.^`, since `*`, `/` and `^` of two vectors would be matrix
  algebra. Functions of any number of values take a vector's elements,
  `sum(1:10)` or `max(v)`, and `length`, `linspace`, `cumsum`,
  `cumprod`, `diff`, `sort`, `flip`, `dot`, `cross` and `norm` work on
  whole vectors. Dividing by zero inside a vector gives `∞` rather than
  an error, as it does in MATLAB, so `1 ./ v` plots where it can.
- Matrices: rows end with `;`, `[1, 2; 3, 4]`, and blocks join,
  `[A, v; 0, 0, 1]`. `*` multiplies matrices, `^` raises a square one to
  a whole power, `A \ b` solves `A x = b` (by least squares when there
  are more equations than unknowns), `b / A` solves `x A = b`, and `'`
  transposes. `eye`, `zeros`, `ones`, `size`, `reshape`, `diag`,
  `transpose`, `inv`, `det`, `trace`, `rank`, `rref`, `eig` (real
  eigenvalues), `svd`, `qr`, `lu`, `null`, `pinv`, `cond`, `kron`,
  `expm`, `norm`, `find`, `any`, `all` and `isequal` do the rest. A
  matrix result shows as a grid in the history.
- Statistics of a matrix go column by column, as in MATLAB: `sum(A)` is
  a row of column sums, `sum(A, 2)` a column of row sums, and `min`
  and `max` take the dimension third, `max(A, [], 2)`. The same goes
  for `prod`, `mean`, `median`, `var`, `std`, `cumsum`, `sort` and the
  others. Values side by side still go together: `max(v, 0)`,
  `sum(1, 2, 3)`.
- Indexing, as MATLAB writes it: `v(2)`, `A(1, 2)`, `A(2, :)` for a row,
  `v(end)`, `v(2:end)`, and `v(v > 2)` for the elements a comparison
  picks. On a plain number, `x(2)` is still `x` times 2.
- Indexed assignment changes part of a variable: `v(2) = 5`,
  `A(:, 1) = [1; 2]`, `v(v < 0) = 0`. Past the end a vector grows,
  `v(end + 1) = 4`, and `[]` takes elements, rows or columns out:
  `v(2) = []`, `A(2, :) = []`.
- Several results at once, for the functions that give them:
  `[V, D] = eig(A)`, `[m, i] = max(v)`, `[r, c] = size(A)`,
  `[U, S, V] = svd(A)`, `[Q, R] = qr(A)`, `[L, U, P] = lu(A)`,
  `[s, i] = sort(v)`. `~` skips one: `[~, i] = min(v)`. The history
  shows each result under its name.
- Calculus and polynomials: `integral(f, a, b)`, `fzero(f, x0)` (or
  between the two values of `[a, b]`), `derivative(f, x)` and
  `derivative(f, x, n)` for the n-th, `polyfit(x, y, n)`,
  `polyval(p, x)`, `roots(p)`, `interp1(x, y, xi)` and `trapz`. A
  function goes in by name, `integral(sin, 0, pi)`, as `@f`, or written
  out, `integral(@(x) x^2, 0, 1)`.
- Differential equations and systems: `[t, y] = ode45(@(t, y) -y,
  [0 1], 1)` solves `y' = f(t, y)` from `y0` by Dormand and Prince's
  method, a step a row, or at the times given when there are more than
  two; `y` may be a column for a system. `fsolve(@(v) [v(1)^2 + v(2)^2
  - 4; v(1) - v(2)], [1; 1])` finds where a function of a vector is
  zero, by Newton's method from the start given.
- Symbolic algebra on expressions written as text:
  `diff("x^2 sin(x)")` is `"x^2 cos(x) + 2 x sin(x)"`, `diff("x^3", 2)`
  the second derivative, and `diff("a t^2 + b t", "t")` by another
  variable. `simplify("(x + 1)^2 - x^2")` is `"2 x + 1"`, `expand`
  multiplies out, and `solve("x^2 - 5x + 6")` gives `[2, 3]`, exact
  where it can, by number otherwise (`solve("cos(x) = x")`), and as an
  expression where other names are left: `solve("a x + b = 0", "x")` is
  `"-b/a"`. Your own functions are written into the text.
- Text in double quotes, `"two"` (`""` for a quote inside), joins with
  `[a, b]` and compares with `==`; `string`, `num2str`, `str2double`,
  `upper`, `lower`, `strtrim`, `strrep`, `strsplit`, `strjoin`,
  `strcmp`, `contains`, `startsWith`, `endsWith`, `strfind`,
  `regexprep` and `sprintf` work as in MATLAB. Cell arrays hold values
  of any kind, `c = {1, "two", [3 4]}`, and `c{2}` picks one.
- Blocks, as MATLAB writes them, on one line or several:
  `for k = 1:5, v(k) = k^2; end`, `while n > 1, n = n / 2; end`,
  `if x > 0, "positive", elseif x < 0, "negative", else "zero", end`,
  with `break` and `continue`. What a block assigns becomes the entry's
  results.
- Dates: `date(2026, 12, 24)`, `date("2026-12-24 18:30")`, `now` and
  `today`. Days or a time move them, `d + 7`, `d + 36 h`, and the
  difference of two is a time, shown in days. `year`, `month`, `day`,
  `hour`, `minute`, `second`, `weekday`, `posixtime` and
  `datestr(d, "dd.MM.yyyy")` take them apart.
- Units: a number followed by a unit is a quantity, `3 ft`, `90 km/h`,
  `9.81 m/s^2`, and `in` (or `->`) shows it in another unit of the same
  kind: `3 feet in meters` is 0.9144 meters, `2 h + 30 min in min` is
  150 min. Results without `in` come out in SI units, a derived one
  where there is one: `10 N * 2 m` is 20 J. Adding or comparing
  different kinds of quantity is an error, `1 m + 1 s`, as are
  functions such as `sin` of a quantity; `sqrt`, `abs`, `sum`, `max`
  and the like keep or work out the unit. SI symbols with the common
  prefixes (`km`, `mg`, `kWh`, `MHz` …), their names (`meters`,
  `grams`), and imperial and other units (`inch`, `ft`, `mi`, `lb`,
  `oz`, `gal`, `mph`, `psi`, `atm`, `hp`, `cal`, `eV` …) are known.
  `20 °C` (or `degC`, `celsius`) and `68 °F` are temperatures, kept in
  kelvin, and `in °C` shows one on that scale. A unit binds to the
  number before it, so `6 m / 2 m` is 3. A variable of the same name
  hides a unit.
- Currencies: `10 USD in EUR`, `100 GBP in USD`, `3 USD/kg * 2 kg`,
  by the European Central Bank's daily reference rates for the euro and
  the 30 currencies it lists. They are off until Settings → Currency
  Rates turns them on, as that is the only thing that takes Reckon
  online: once a day at most, it fetches
  `eurofxref-daily.xml` from the ECB and keeps it for the rest of the
  day and for when there is no network. Until then a currency is an
  error saying where to turn them on.

Results come out in the format and precision set in the Settings menu or
the status bar: general, fixed, scientific, engineering, binary, octal or
hexadecimal, with automatic or a fixed number of decimals, optionally with
digits grouped in threes. Numbers are decimal with 50 significant
digits, so `0.1 + 0.2` is exactly 0.3 and whole numbers are exact up to
10^50, the bit field's 64 bits included; vector and matrix elements
show 15 of them. Graphs, which need speed rather than digits, sample
in doubles. Settings → Settings… also turns the result
while typing, the completion and the coloring on or off, picks the
fonts, and decides whether the last session comes back at startup.

### Themes

Reckon looks like igitt, Cache and the Trainingsplaner, whose controls'
style it shares, and takes its colors from a theme: Light, Dark, Dracula,
Alucard and the four Catppuccin flavors come with it. Settings →
Settings… → Theme picks one, or System for Light or Dark as the system
is. The display, the expression's colors, graphs and the Algebra view
follow the theme as the controls do. Themes of your own are JSON files
in Reckon's theme folder, read again as soon as they change; see
[docs/THEMES.md](docs/THEMES.md).

### Sessions

The history, variables and functions are saved when Reckon closes and are
back when it starts. Session → Save As writes them to a JSON file, Open
brings one back, New clears everything; `reckon session.json` opens one.
A session's entries are evaluated again when it opens, so `random()`
draws new numbers then.

### Graphs

![The Graph tab with three curves](docs/screenshots/graph.png)

The Graph tab (Ctrl+G) has a list of curves, each in its own color
(click the dot to change it), and the plot under them. A curve may use
every variable and function the calculator knows, and is read by how it
is written:

| Written | Is |
| --- | --- |
| `sin(x)` or `y = sin(x)` | y as a function of x |
| `cos(3t), sin(2t)`, or in parentheses | x and y of a parameter t |
| `r = 1 + cos(θ)` (or `theta`, or `t`) | a radius at each angle |
| `x^2 + y^2 = 4` | the points where both sides are equal |
| `y < sin(x)`, `x^2 + y^2 <= 4 and y > 0` | the region where it holds, shaded |

A parametric or polar curve goes once around, from 0 to 2π, unless the
fields beside it say otherwise (`0` to `4pi`, say). A region's edges
are dashed where the inequality is strict, `<` or `>`.

Drag pans, the wheel zooms at the pointer, a double click goes back to
the standard view, and the ranges can be typed at the bottom. While the
pointer is over the plot, every curve's value at that `x` is shown, or
for a parametric or polar curve the `t` or `θ` at the point nearest.
The crosshair button marks the zeros, maxima and minima of the curves
`y = f(x)` and where they cross, each named when the pointer is on it.
The table button shows a table of values beside the plot, at x, or t
or θ, from a start in steps, both of which may be expressions such as
`pi/8`; it copies to paste into a spreadsheet, or saves as CSV.

The curves follow the calculator: after `a = 2`, a curve `a sin(x)`
redraws. Variables set to a plain number that the curves use get a
slider under the plot, from and to fields beside it, and a play button
that sweeps it back and forth. The graph can be copied or saved as a
PNG.

![Parametric, polar and implicit curves, with a table of values](docs/screenshots/curves.png)

### Algebra

![The Algebra tab with a matrix, the grid it maps, and two vectors](docs/screenshots/algebra.png)

The Algebra tab (Ctrl+B) shows the variables that are vectors of two or
three elements, or square matrices of two or three rows, as geometry.
Vectors are arrows from the origin. A matrix is drawn as the map it is:
the grid as it carries it, the image of the unit square or cube, its
columns as arrows (`Ae₁`, `Ae₂`), and the lines of its real
eigenvectors with their eigenvalues. The list beside the view has each
one's value with its length, or a matrix' determinant and eigenvalues;
the eye hides one, and a click puts its name into the line at the
bottom, which evaluates into the history like the expression line.

That line also takes constructions over the vectors, drawn and listed
with them until their cross takes them out: `point(p)`, `line(p, q)`
through two points, `plane(p, q, r)` through three (listed with its
equation), `span(u)` and `span(u, w)`, `intersect(l, m)` of two lines
or planes, `midpoint(p, q)` and `foot(p, l)`, the point of a line or
plane nearest `p`, listed with its distance. `l = line([0, 0], [1, 1])`
names one, so that others can use it: `X = intersect(l, m)`. They
follow the vectors they are made of, and what is hidden stays hidden in
the next session.

In the plane, drag pans and the wheel zooms. An arrow whose variable is
plain numbers, `v = [2, 1]`, has a handle on its tip: dragging it
changes the variable, and everything depending on it follows, so after
`w = A * v` the arrow of `w` moves along. A point written out in a
construction, as in `line([0, 0], [1.5, 1])`, has a handle too, and
dragging it rewrites the numbers. With the plus button on, a
click makes a new vector there, `u`, `v`, `w` or `v1` and on, whichever
name is free. Anything with three dimensions switches to space, where
drag turns the view and a tip moves in the plane facing you; the cube
button picks the plane or space by hand, and a double click goes back
to the standard view.

![The Algebra tab in space, with a plane, a span and a matrix' eigenvector lines](docs/screenshots/algebra3d.png)

### Scripts

![The Script tab with a script, the figure it plotted and its output](docs/screenshots/script.png)

The Script tab (Ctrl+J) has a library of JavaScript
files, an editor, and what the last run gave, its figure and its output.
Scripts see the calculator as `calc`:

```js
calc.eval("2 + 2")              // evaluates an expression, returns the number
calc.eval("0:0.5:2")            // vectors as arrays: [0, 0.5, 1, 1.5, 2]
calc.run("x = 5")               // evaluates into the history, as if typed
calc.get("x"); calc.set("x", 1); calc.has("x"); calc.ans
calc.set("v", [1, 2, 3])        // an array becomes a vector
calc.set("A", [[1, 2], [3, 4]]) // and an array of rows a matrix
calc.define("cube", x => x * x * x)   // cube(3) now works in expressions
calc.undefine("cube")
calc.format(1 / 3)              // "0.333333333333333", like a result
calc.history()                  // [{name, expression, value, result, error}, …]
print("hello", 42)              // goes to the output
```

Ctrl+Enter in the editor runs the script; scripts are saved as you type,
in the application data folder. A function `calc.define`s takes as many
arguments as it declares; one declaring none, such as `(...v) => …`,
takes any number. Given vectors, it is called for each element. A script
named `startup` runs every time Reckon starts, which is the place for
functions you use often.

Scripts take part in the bindings. What a script function reads through
`calc.get` or `calc.eval` is a dependency of the entry calling it, and
`calc.set`, `calc.define` and `calc.undefine` update the entries using
those names. A name an entry defines changes through that entry only,
so `calc.set` on it is an error. While the history updates, a script
function it calls may read but not change anything. The engine is
Qt's own JavaScript (QJSEngine), so `Math` and the rest of ECMAScript
are there; Python is not.

#### Plotting

Scripts plot the way MATLAB does, into a graph between the script and
its output that is there only when the run plotted something:

```js
const t = linspace(0, 2 * Math.PI, 100)
plot(t, t.map(Math.sin), "b-", t, t.map(Math.cos), "r--o")
hold("on")
fplot("x / 4", [0, 6], ":")
title("sin and cos"); xlabel("t"); ylabel("value")
legend("sin", "cos", "x / 4"); grid("on")
```

- `plot(y)`, `plot(x, y)` and `plot(x1, y1, spec1, x2, y2, …)` draw
  lines through data: arrays of numbers, typed arrays too, where `null`
  or `NaN` leaves a gap. An array of arrays for `y` is a series per row.
  The line spec combines a color (`r g b c m y k w`), a line style (`-`,
  `--`, `:`, `-.`) and a marker (`o + * . x s d ^ v < > p h`); a marker
  alone draws no line. Name-value pairs come last: `"Color"` (a name,
  `#rrggbb` or `[r, g, b]` from 0 to 1), `"LineStyle"`, `"LineWidth"`
  in points, `"Marker"`, `"MarkerSize"`, `"MarkerEdgeColor"`,
  `"MarkerFaceColor"` and `"DisplayName"`.
- `fplot(f, [a, b], spec, …)` draws a function: an expression in `x`,
  drawn as the view moves like the Graph tab's curves, or a JavaScript
  function, sampled at 501 points across the interval, -5 to 5 unless
  given.
- `semilogx`, `semilogy` and `loglog` take what `plot` takes and put
  the axes on a log scale, labelled by powers of ten.
- `hold("on")` keeps what is there for the next plot; without it each
  plot starts the figure afresh, title and settings included, as in
  MATLAB. `figure()` and `clf()` clear it.
- `title`, `xlabel` and `ylabel` take a text, or an array of lines.
  `legend()` shows the legend, with each series' `DisplayName`, its
  expression, or `data1`, `data2` …; `legend("a", "b")` names the series
  in turn and `legend("off")` hides it. The legend sits above the graph,
  so MATLAB's options placing it are accepted and left alone.
- `grid("on")` and `grid("off")` override the Graph tab's grid setting.
  `axis([xmin, xmax, ymin, ymax])`, `xlim([a, b])` and `ylim([a, b])`
  set limits, with `Infinity` for an open end; `axis("tight")`,
  `axis("equal")` and `axis("auto")` work as in MATLAB.
- `scatter(x, y, sz, c, "filled")` draws markers alone: `sz` is their
  area in square points, one for all or one each (`[]` for the
  default), and `c` a color or a value per point, colored by the
  colormap across their range. A marker or color spec follows.
- `bar(y)`, `bar(x, y, width)` and `barh` draw bars; an array of arrays
  for `y` is a group per row, side by side or, with `"stacked"`, on top
  of each other. `"BarWidth"`, `"BaseValue"`, `"FaceColor"`,
  `"EdgeColor"` (or `"none"`) and `"FaceAlpha"` change their look.
- `histogram(data, nbins)` or `histogram(data, edges)` counts into
  bins, picked as MATLAB does unless given; `"BinWidth"`,
  `"BinLimits"` and `"Normalization"` (`"count"`, `"probability"`,
  `"pdf"`, `"cdf"`, `"countdensity"`, `"cumcount"`) work as in MATLAB.
  It returns `{Values, BinEdges, NumBins}`.
- `stem` draws a stem from the base line to each value, `stairs` steps
  from value to value, and `area` fills down to the base, stacking the
  series of an array of arrays.
- `polarplot(theta, rho)` draws on polar axes, angles in radians;
  `rlim([0, r])` sets their radius.
- `subplot(m, n, p)` divides the figure into an m by n grid and makes
  cell `p` the current axes, an array of cells spanning them; each axes
  has its own title, labels, legend and `hold`. `sgtitle` titles the
  whole figure, and `colormap("hot")` picks the colormap: `viridis`,
  `gray`, `hot`, `cool`, `jet`, `spring`, `summer`, `autumn` or
  `winter`.
- `contour(Z)` and `contour(X, Y, Z)` draw the lines where a matrix
  of values is level, in the colormap's colors; `contourf` fills
  between them and draws them black. A number of levels or a list of
  them may follow `Z`, then a line spec, and `"LevelList"`,
  `"LevelStep"`, `"LineColor"` (or `"none"`) and `"ShowText"` work as
  in MATLAB. `fcontour((x, y) => …, [xmin, xmax, ymin, ymax])` samples
  a function, filled with `"Fill", "on"`.
- `imagesc(C)` and `imagesc(x, y, C)` show a matrix as an image, its
  first row on top, the colormap spanning its values or the limits
  given last. `heatmap(xlabels, ylabels, C)` shows each cell's value
  too, with labelled rows and columns and a colorbar; `"Title"`,
  `"XLabel"`, `"YLabel"`, `"CellLabelColor", "none"`,
  `"ColorbarVisible"` and `"ColorLimits"` work as in MATLAB.
- `colorbar()` shows the colormap's values beside the axes, and
  `colorbar("off")` hides it. `clim([low, high])` (or `caxis`) sets
  the values the colormap spans, `clim()` returns them.
- `xticks`, `yticks`, `xticklabels` and `yticklabels` set the ticks and
  their labels, `"auto"` for the view's own; `axis("ij")` turns y
  downwards and `axis("xy")` back.
- `plot3(x, y, z, spec, …)` and `scatter3(x, y, z, sz, c, …)` draw
  lines and markers in three dimensions; `surf(Z)`, `surf(X, Y, Z, C)`
  and `mesh` draw a surface over a grid, colored by height or by `C`,
  and `fsurf((x, y) => …)` and `fmesh` sample a function. `"FaceColor"`
  and `"EdgeColor"` take a color, `"flat"`, `"interp"` or `"none"`, and
  `shading("flat")`, `"faceted"` or `"interp"` changes every surface.
  3D axes are a box seen from MATLAB's angles, which `view(az, el)`,
  `view(2)` and `view(3)` set and dragging turns; `zlabel`, `zlim`
  and `axis([xmin, xmax, ymin, ymax, zmin, zmax])` work as in MATLAB.
- `linspace(a, b, n)` and `logspace(a, b, n)` make the arrays to plot,
  100 and 50 values unless `n` is given; `[X, Y] = meshgrid(x, y)`
  grids and `peaks(n)` MATLAB's sample surface.

Without limits the view fits the data, out to the next tick, as MATLAB's
does. Dragging and the wheel move it, or for 3D axes turn and zoom
them, and Standard view or a double click brings it back. The chart
button copies the curves of expressions to the Graph tab; data stays
with the script. `calc.plot("sin(x)", "red")` adds a curve whatever
`hold` says and keeps the standard view, and
`calc.clearPlots()` clears the figure. A color that would vanish against
the graph, such as `k` on the dark theme, is drawn in the axis color. An
error in a plotting call names the script's line, and the figure stays
as it was before that call.

## Building

Requires Qt ≥ 6.9 and CMake ≥ 3.21. The first configure downloads the
header-only Boost.Multiprecision, Boost.Math and Boost.Config, checked
against their hashes; nothing of Boost is installed or shipped.

```bash
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.0/gcc_64
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/reckon
```

The app and the tests are built into `build/bin`, or into
`build/bin/Release` with a multi-config generator such as Visual
Studio's. `cmake --install build` also installs a desktop file and the
icon. `tst_ui` saves screenshots of the window when
`RECKON_SCREENSHOT_DIR` is set, among them the ones in
`docs/screenshots`.

## Releases

The nightly workflow builds and tests every night with new commits, or
whenever it is run by hand, and replaces the nightly release and the
APT repository's nightly channel. Running the Promote Release workflow
with a version number, such as 1.2.0, turns the current nightly into the
release v1.2.0 with the nightly's builds, the Debian package repacked
with the release's version, and fills the stable channel.

## Layout

- `src/core` — no Qt Quick dependency: the `Lexer` and `Parser` of the
  expression language, the `Value`s it computes, numbers, arrays, text,
  cells and dates, its `Number`s of 50 digits with their functions in
  `Math`, the matrix algebra in `Linear`, the symbolic algebra in
  `Symbolic`, the `Units` with the ECB's `CurrencyRates`, the `Environment` (variables, user and
  script functions, the angle unit) the expressions evaluate against,
  the `Worksheet` (the history as bindings: dependencies, updates,
  loops), the built-in `Functions` (with `TextFunctions` for text,
  dates and algebra) and the table of `Constants`, the
  `Formatter` of results, the list `Models`, `Calculator` (the facade
  QML talks to: history, sessions, settings), `ScriptEngine` (QJSEngine
  with the `calc` object and MATLAB's plotting functions), the `Figure`
  those draw into, with its `Axes`, `Colormap`s and `Contours`, and
  `ScriptLibrary` (the script files). QML module `Reckon.Core`.
- `src/ui` — `GraphView`, the item that samples and paints the curves
  and the series of a figure's axes, in 3D in `GraphView3D.cpp`;
  `PlotStyle`, the line styles, markers and ticks it shares with the
  legend's `SeriesSwatch`, the `ColorBar` and `AlgebraView`, which draws
  vectors and matrices; `ExpressionHighlighter` for the expression line;
  `Clipboard`, `Fonts`.
- `src/style` — the Qt Quick Controls style and its themes, taken
  unchanged from [igitt](https://github.com/iam-peter/igitt) (QML module
  `IgittStyle`); `Theme.qml` in `src/qml` names the roles Reckon's own
  items use.
- `src/qml` — the window (`Main`) with its tabs: the calculator's
  `Display` with its `MatrixGrid`, `Editor` with its completer and
  `Keypad`, the `GraphPane`, the `ScriptPane` with an `AxesView` per
  subplot and the `AlgebraPane`; and the `SidePanel` they share, with
  its `NameList`s. QML module `Reckon`.
- `tests` — the expression engine, the formatter and the calculator as
  QtTest suites, and `tst_ui`, which drives the whole window offscreen
  and fails on any QML warning.
- `packaging/deb`, `.github/workflows`, `pages` — the Debian package and
  APT repository, the nightly, APT and release workflows, and the start
  page on GitHub Pages.

## Ideas

- Complex numbers, as SpeedCrunch has them.
- Python scripting next to JavaScript, by embedding CPython.

## Third-party assets

- Icons: [Lucide](https://lucide.dev), ISC license (`src/icons/LICENSE.txt`).
- Fonts: [Inter](https://rsms.me/inter/) and
  [JetBrains Mono](https://www.jetbrains.com/lp/mono/), SIL Open Font
  License (`src/fonts/`).
- Themes: the palettes of [Dracula](https://draculatheme.com) and
  [Catppuccin](https://catppuccin.com), MIT license; the controls' style,
  igitt's, started out after [shadcn/ui](https://ui.shadcn.com), MIT
  license.

## License

Reckon is released under the MIT license; see `LICENSE`. The third-party
assets above keep their own licenses.
