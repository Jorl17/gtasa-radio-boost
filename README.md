# Radio Boost

Makes the radio louder than the maximum of the game, without distortion.

An add-on for GTA San Andreas. It is part of [my custom GTA San Andreas mod set](https://github.com/Jorl17/gtasa-mods), the way in which I play the game. That repository lists all the parts.

## What you need

- GTA San Andreas **1.0 US** (`gta_sa.exe`). Other versions have other addresses, and Steam and Rockstar copies must be downgraded first.
- [Mod Loader](https://github.com/thelink2012/modloader) and an [ASI loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader).

## Install

1. Install everything under "What you need".
2. Build the add-on, see "Build". There are no ready builds here yet.
3. Close the game and put the `.asi` file and the `.ini` file into a new folder in `modloader`, for example `modloader/Radio Boost/`.
4. Start the game. The `.log` file next to the add-on says whether it works. To remove the add-on, delete the files again.

I install my own setup with [App Recipes](https://github.com/Jorl17/app-recipes), my personal tool that puts a whole modded game together from a recipe. You do not need it for this add-on.

## How it works

AppRecipes.RadioBoost.asi: makes the radio of GTA San Andreas 1.0 US louder than the game's own maximum.

The game plays the radio 4 dB below full volume even with the radio slider at its maximum. We use those 4 dB
first, by raising the volume in CAERadioTrackManager::UpdateRadioVolumes, where the game sets it every frame. That
changes no samples and is heard at once. The game still lowers the radio for dialogue and cutscenes as before.

For any boost above that, we amplify the decoded samples and pass them through a look-ahead limiter, so loud parts
are turned down smoothly instead of clipping. The game decodes about two seconds at a time into a buffer of about
four seconds, so a change of this part is heard with that delay.

The same stream channel also plays ambience, beats and cutscene audio. We tell them apart by their track number and
leave them alone.

## Addresses

What we read, call or change in `gta_sa.exe` 1.0 US, with the names from the source:

| Address | Name | |
|---|---|---|
| `0x4D8870` | `SET_CHANNEL_VOLUME` | CAEAudioHardware::SetChannelVolume(int16, uint16, float, uint8), thiscall |
| `0x4EA258` | `RADIO_VOLUME_CALL` | its call in CAERadioTrackManager::UpdateRadioVolumes, every frame |
| `0x4F1E20` | `FILL_BUFFER` | CAEStreamingChannel::FillBuffer(void *, uint32), thiscall |
| `0x4F2483` | `PREPARE_FILL_CALL` | its call in CAEStreamingChannel::PrepareStream, at the start of a stream |
| `0x4F27CD` | `SERVICE_FILL_CALL` | its call in CAEStreamingChannel::Service, while a stream plays |
| `0x588BE0` | `SET_HELP_MESSAGE` | CHud::SetHelpMessage(const char *, bool, bool, bool), cdecl |
| `0xC8D4C0` | `GAME_STATE` | gGameState |

## Settings

`AppRecipes.RadioBoost.ini` has the settings, each with an explanation.

## Build

`sh build.sh`, with the `bin` folder of [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (i686) in `PATH`.

## Licence

GNU General Public License, version 3, see [LICENSE](LICENSE). GTA San Andreas belongs to Rockstar Games, and the other mods to their authors. This project has no connection to them.
