# Making widgets

A widget is a zip file with the extension `.vwidget`. It holds JSON and images. Vitrine draws it with native controls, so a widget cannot run code, read files or make network requests.

The fastest way to start is to copy [`widgets/example`](../widgets/example), which uses every building block, and change it.

## Package, import, export and share

```
mine.vwidget
├─ manifest.json     required, at the top level
├─ layout.json       the desktop layout
├─ compact.json      optional, for the closed island
└─ assets/logo.png
```

Zip the **contents** of the folder, not the folder itself, then rename it:

```powershell
Compress-Archive widgets\example\* mine.zip
Rename-Item mine.zip mine.vwidget
```

To import, double-click the file or open Settings, Widgets, Import. Importing the same `id` again updates the widget. The export button beside an installed widget writes a `.vwidget` file you can send to anyone.

Limits: 64 files, 2 MB each, 8 MB in total. Allowed types are `.json`, `.png`, `.jpg`, `.txt` and `.md`. File names use letters, digits, `-`, `_` and `.`.

Vitrine checks the whole package before it installs anything. Unknown properties are errors, and the message names the place, such as `layout.json.2.1` for the first child of the second child.

## manifest.json

```json
{
  "format": 1,
  "id": "yourname.hello",
  "name": "Hello",
  "version": "1.0.0",
  "author": "You",
  "description": "Says hello.",
  "size": { "width": 240, "height": 120, "minWidth": 160, "minHeight": 80, "maxWidth": 400, "maxHeight": 240 },
  "island": true,
  "data": ["clock"],
  "settings": [{ "id": "greeting", "title": "Greeting", "type": "text", "default": "Hello" }],
  "layout": "layout.json",
  "compact": "compact.json"
}
```

| Property | Meaning |
| --- | --- |
| `format` | The format version. Always `1` for now. A newer number is refused with a request to update Vitrine. |
| `id` | `yourname.widget`. Lowercase letters, digits, `-`, `_` and at least one dot. Never change it between versions. |
| `name`, `version` | Required. The version is digits and dots. |
| `size` | Optional, in pixels at 100% scaling. Width 80 to 800, height 40 to 600. |
| `island` | `true` lets people add the widget to the island. |
| `data` | The providers the widget uses. A widget gets no others. |
| `settings` | Up to 20. People change them for each placed copy. |
| `compact` | A layout for the closed island. Needs `island`. |

Setting types: `text`, `toggle`, `number` (with `min` and `max`) and `choice` (with `options`). Each needs a `default`.

## Layout

A layout is one element with children, at most 200 elements and 12 levels.

| `type` | Uses |
| --- | --- |
| `column`, `row`, `stack` | `children`, `gap`, `padding`, `align` across, `justify` along |
| `text` | `text`, `size`, `weight`, `color`, `align`, `lines` |
| `icon` | `icon`, `size`, `color` |
| `image` | `text` is the path in the package |
| `progress`, `ring`, `graph` | `value` from 0 to `max` (1 unless you set it), `color` |
| `button` | `text`, `icon` or both, and `action` |
| `spacer`, `divider` | Nothing needed |

Every element also takes `width`, `height`, `grow` (its share of free space) and `when`.

- `color`: `text`, `dim`, `accent`, `good`, `warn`, `bad` or `#RRGGBB`. Named colors follow light, dark and high contrast, so prefer them.
- `align`: `start`, `center`, `end`, `stretch`. `justify`: `start`, `center`, `end`, `between`.
- `when`: shows the element only when the data is true, not zero and not empty. `"!timer.active"` is the opposite.

Icons: `logo`, `search`, `settings`, `close`, `minimize`, `maximize`, `restore`, `back`, `forward`, `up`, `down`, `plus`, `minus`, `check`, `play`, `pause`, `next`, `previous`, `music`, `timer`, `pulse`, `battery`, `bolt`, `wifi`, `ethernet`, `offline`, `bluetooth`, `volume`, `mute`, `sun`, `moon`, `power`, `lock`, `signout`, `restart`, `sleep`, `folder`, `file`, `home`, `desktop`, `download`, `document`, `picture`, `video`, `drive`, `trash`, `star`, `list`, `grid`, `preview`, `widget`, `pin`, `unpin`, `hide`, `more`, `copy`, `cut`, `paste`, `rename`, `calendar`, `cpu`, `memory`, `window`, `chevron`, `tray`, `bell`, `info`, `dice`.

## Data

Put data in text as `{provider.field}`, or `{provider.field|filter}`. Settings are `{settings.id}`.

| Provider | Fields |
| --- | --- |
| `clock` | `time`, `seconds`, `hour`, `minute`, `day`, `weekday`, `month`, `year`, `date`, `dayProgress` (0 to 1) |
| `battery` | `present`, `level` (0 to 1), `charging`, `saver`, `remaining` (seconds) |
| `system` | `cpu`, `memory`, `disk` (0 to 1), `memoryUsed`, `memoryTotal`, `diskFree` (bytes), `uptime` (seconds) |
| `network` | `connected`, `name`, `kind` |
| `media` | `active`, `title`, `artist`, `app`, `playing`, `position`, `duration` (seconds), `progress` (0 to 1) |
| `timer` | `active`, `running`, `remaining`, `total` (seconds), `progress` (0 to 1) |

Filters: `percent` (0.5 is 50%), `round`, `bytes`, `duration` (90 is 1:30), `upper`.

Widgets share one copy of each provider. A provider stops when nothing visible uses it, and widgets covered by a maximized or full-screen window are paused.

## Button actions

`media.toggle`, `media.next`, `media.previous`, `timer.start:SECONDS`, `timer.toggle`, `timer.reset`, and `open:https://…`, which opens the address in the browser. Each needs its provider in `data`. Nothing else is possible.
