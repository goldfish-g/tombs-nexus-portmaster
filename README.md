# Tombs Nexus for PortMaster handhelds

[Tombs Nexus](https://tombs.nexus) on handhelds that run
[PortMaster](https://portmaster.games): sign in with Steam, download the Tomb
Raider games you own, play custom levels from
[TRCustoms](https://trcustoms.org), and keep your saves in the cloud with
every other device you play on.

The games are played by the
[TRX port](https://github.com/goldfish-g/TRX/tree/feature/portmaster/tools/portmaster),
version 1.13-r2 or newer. It is a port of its own, with its own
[releases](https://github.com/goldfish-g/TRX/releases), and has to be installed
too.

<!-- instructions -->
## What you need

- A handheld with [PortMaster](https://portmaster.games), a 64-bit ARM
  processor and OpenGL ES 3.0. Its system must have glibc 2.28 or newer, as
  current versions of muOS, ArkOS, ROCKNIX and Knulli do. The first
  release was tried on the Anbernic RG34SP with muOS.
- Wi-Fi on the handheld, and a phone to sign in with.
- A Steam account that owns the games. Unfinished Business and The Golden
  Mask are free for everyone.
- About 400 MB on the card, and up to 1 GB for each game.

## Install

1. Download two zips and leave them zipped: `tombs-nexus-portmaster-….zip`
   from the [Tombs Nexus release](https://github.com/goldfish-g/tombs-nexus-portmaster/releases),
   and `trx-portmaster-….zip`, the port that plays the games, from the
   [TRX release](https://github.com/goldfish-g/TRX/releases).
2. Copy both zips, still zipped, into this folder on the handheld's card. Make it
   if it is not there.
   - muOS: `MUOS/PortMaster/autoinstall` on the first card, even with two.
   - Others: `ports/autoinstall`.

3. Open **PortMaster**, on muOS under Applications. It installs both. Then quit
   it.
4. Start **Tombs Nexus** from your ports, on muOS under Explore Content.
5. Choose **Sign in**, and scan the code with your phone's camera.
6. Pick a game, then **Download**, then **Play**. Quitting the game brings you
   back to Tombs Nexus, which uploads your saves.

## Update

Install the newer packages the same way. Your games, saves and settings stay.

## Remove

In PortMaster, open **Manage Ports**, pick Tombs Nexus and choose
**Uninstall**. This deletes its games from the card, and the saves on it.
Saves of a signed-in profile stay in the cloud: open Tombs Nexus online once
before, so that the last ones are uploaded. TRX is a port of its own, and is
removed the same way.

## If something goes wrong

- **PortMaster installs nothing.** The zip was unpacked, or it is not in the
  folder of step 2.
- **The code does nothing.** Scan it with the camera app. The Steam app cannot
  read it.
- **It says that TRX is not installed.** It needs both zips.
<!-- /instructions -->

## How it works

- **Its own data.** Games, profiles and saves live in `ports/tombsnexus/data/`,
  apart from TRX's own, so TRX alone stays as it was for anyone who wants just
  that. Each cloud profile keeps its saves in a folder of its own, and the
  launcher points TRX at it.
- **Settings by profile, as in the web app.** Each profile keeps TRX's
  settings for its game, which go in TRX's place for the session and come
  back after. A custom level starts from the settings its builder played it
  with (how it saves, crystals or anywhere; how it looks), which the converter
  keeps beside it: they go over the profile's once for each version, except
  where the player has changed them.
- **The launcher hands over to TRX.** Picking a game closes the launcher and
  starts TRX; quitting TRX brings the launcher back, which uploads the
  session's saves first. Only one program holds the screen at a time.
- **Taking a game off the card keeps your saves.** Start removes a game's
  files; its profiles stay, with their saves and settings, and the game can be
  downloaded again at any time.
- **Pairing, not passwords.** The console shows a code; signing in with Steam
  on a phone pairs it with the account.

## Building

C with SDL2, cross-compiled for aarch64 in a container, as the TRX port is.
`tools/build.sh` makes `out/tombsnexus.zip`, and `tools/deploy.sh` puts it on
a handheld over SSH. `tools/release.sh` makes the package of a release.
`tests/run.sh` runs the tests of the cloud sync, in a container of its own.

## The tutorial page

`docs/` is https://portmaster.tombs.nexus: plain files that Caddy serves on the
server of tombs.nexus. After a change is on `main`, this puts it there. Nothing
has to be restarted:

```sh
git fetch origin && git archive origin/main docs | ssh <server> "sudo docker exec -i trx-caddy-1 sh -c 'cd /data && rm -rf portmaster.new && mkdir portmaster.new && tar -x -C portmaster.new --strip-components=1 && test -s portmaster.new/index.html && rm -rf portmaster && mv portmaster.new portmaster'"
```

## License

Free software under the GNU General Public License, version 3: see
[LICENSE](LICENSE). `licenses/` in the package holds the licenses of the
libraries inside, and the commit it was built from.
