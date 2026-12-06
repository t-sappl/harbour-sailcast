# Sailplay SDK (provider side)

These files let Sailcast appear in the car with
[Sailplay](https://github.com/0312birdzhang/harbour-sailplay) (wireless
CarPlay / Android Auto for Sailfish OS): a browsable list of episodes on the
car screen, playback through Sailcast's existing MPRIS player.

They are copied from Sailplay, unchanged, at commit
`82a7692d192e6cc81f228ecb34489569c83d7b87` (30 Nov 2026). Sailcast switches on
one option of the provider: `SailplayProvider::setBroadcastSignals(true)`
(Sailplay pull request 15, see `src/sailplaybridge.cpp`, called before
`start()`). The provider then sends its D-Bus signals as broadcasts instead of
addressing them to the car's client name. The Sailjail D-Bus proxy
(xdg-dbus-proxy) lets a sandboxed app broadcast, but drops signals addressed to
another name unless an extra profile in `/etc/sailjail/permissions` allows
them - a file the Jolla Store does not accept. Without the option the car
screen never gets the lists. Sailplay's client matches on sender, path and
interface, so it needs no change:

| Here | In Sailplay |
|---|---|
| `sailplayprovider.h/.cpp` | `sdk/qt/` |
| `sailplaycontent.h/.cpp` | `sdk/qt/` |
| `interfaces/*.xml` | `sailplay_sdk/interfaces/` |

`sailplay-sdk.pri` and `qmake_sailplay_contracts.qrc` (the name the provider
loads with `Q_INIT_RESOURCE`) are Sailcast's own (Sailplay's
`.pri` takes the XML from an installed Sailplay or its source tree).

The SDK is licensed GPL-3.0-or-later, like Sailcast (see `../LICENSE`).

`sailplaycontent.h/.cpp` carry the presentation hints (images, playback status,
progress, tabs and split pages), Sailplay pull request 9 and later. A car screen
without them ignores the hints and shows the plain lists.

To update: copy the same files from a newer Sailplay checkout and change
the commit above. The contract is versioned (`org.sailplay.App1`,
`Session1`, `Content1`); a new major version would get new interface names.

Sailcast's side is `src/sailplaybridge.cpp` - see DESIGN.md, "Sailplay".

## What Sailplay offers and what Sailcast uses (build 412)

`tools/sailplaycheck.sh` compares Sailplay's `sdk/` with the commit above and
says what is new. The table is the state of the decision; "candidate" means
worth doing when it fits, nothing is planned for a date.

| Capability (Content1) | Status in Sailcast |
|---|---|
| Pages of rows (folders, items, actions), root page, search | built |
| Row images and playback state (`unplayed`, `started`, `playing`, `finished`) | built |
| Progress bar on started rows (`progress` 0..1) | built (404) |
| Layout hint `list` | built |
| Layout hint `split` (podcasts on the left, the chosen one's episodes on the right) | built (Podcasts tab) |
| Tabs (Continue listening, New episodes, Playlist, Podcasts) | built |
| Layout hints `grid` and `wide` | candidate (podcast covers as a grid) after 1.7 |
| Side panel (`side`: a folder the host keeps in a panel) | candidate after 1.7 |
| Page actions (buttons on a page) | candidate after 1.7 |
| Queue button (sailplay queue) | not in 1.7 - after the car tests |

