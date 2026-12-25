# Tombs Nexus for PortMaster

A launcher for handhelds that run [PortMaster](https://portmaster.games),
bringing [Tombs Nexus](https://github.com/goldfish-g/trx-suite) to the
[TRX](https://github.com/LostArtefacts/TRX) port: sign in with Steam, download
the games you own, and keep your saves in the cloud with every other device
you play on.

It is a port of its own, next to TRX in the Ports list. It does not bundle
the engine: it plays the TRX port that is already installed, so TRX alone
stays as it was for anyone who wants just that.

## How it works

- **Its own data.** Games, profiles and saves live in `ports/tombsnexus/data/`,
  apart from TRX's own. Each cloud profile keeps its saves in a folder of
  its own, and the launcher points TRX at it.
- **Settings by profile, as in the web app.** Each profile keeps TRX's
  settings for its game, which go in TRX's place for the session and come
  back after. A custom level starts from the settings its builder played it
  with (how it saves, crystals or anywhere; how it looks), which the converter
  keeps beside it: they go over the profile's once for each version.
- **The launcher hands over to TRX.** Picking a game closes the launcher and
  starts TRX; quitting TRX brings the launcher back, which uploads the
  session's saves first. Only one program holds the screen at a time.
- **Uninstalling keeps your saves.** Start takes a game's files off the card;
  its profiles stay, with their saves and settings, and the game can be
  downloaded again at any time.
- **Pairing, not passwords.** The console shows a code; signing in with Steam
  on a phone pairs it with the account.

## Status

Just started. The first version will pair a console, download owned games,
pick a profile and sync its saves around each session. Custom levels from
TRCustoms come after.

## Building

C with SDL2, cross-compiled for aarch64 in a container, as the TRX port is.

## License

Free software under the GNU General Public License, version 3: see
[LICENSE](LICENSE).
