# Radio Boost

Makes the car radio louder than the maximum of the game, without distortion. Press + and - while the radio is on to change it. The effects and voices of the game stay as they are.

This is one part of [my custom GTA San Andreas mod set](https://github.com/Jorl17/gtasa-mods), the way in which I play the game.

## What you need

- GTA San Andreas **1.0 US** (`gta_sa.exe`). If you have the Steam or the Rockstar version, downgrade it to 1.0 US first.
- [Mod Loader](https://github.com/thelink2012/modloader) and an [ASI loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader).
- [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), to build the add-on. There is no finished file to download yet.

## Install

1. Install everything under "What you need".
2. Download this repository and build the add-on, see [Build and tests](#build-and-tests). You get the file `AppRecipes.RadioBoost.asi`.
3. Close the game. Make a new folder in `modloader`, for example `modloader/Radio Boost`, and copy `AppRecipes.RadioBoost.asi` and `AppRecipes.RadioBoost.ini` into it.
4. Start the game. Then open `AppRecipes.RadioBoost.log`, which is in the same folder. The line `On, with a boost of 8.0 dB.` means that the add-on works.

To remove the add-on, delete that folder.

I normally install my whole game with [App Recipes](https://github.com/Jorl17/app-recipes), my personal installer. You do not need it here.

## Settings

The settings are in `AppRecipes.RadioBoost.ini`:

- `BoostDb`: how much louder the radio is, from 0 to 20 dB. 6 dB is twice the signal, and 10 dB sounds about twice as loud. The normal value is 8.
- `LouderKey` and `QuieterKey`: Windows virtual-key codes, normally 187 (+) and 189 (-). Each press changes the boost by 2 dB, shows it on the screen and saves it. 0 turns a key off.
- `Enabled`: 0 turns the add-on off.

## How it works

**The first 4 dB.** Even with the radio slider at its maximum, the game plays the radio 4 dB below full volume. We raise the volume in `CAERadioTrackManager::UpdateRadioVolumes`, where the game sets it in every frame. You hear this at once, and the sound itself is not changed. The radio still becomes quieter for dialogue and in cutscenes.

**More than 4 dB.** Above that, we amplify the music and pass it through a limiter, which looks about 5 ms ahead and turns loud parts down smoothly, so they do not distort. The game decodes about two seconds of music at a time into a buffer of about four seconds, so you hear a change of this part after a short delay.

Ambience, the beats of the contests and the sound of cutscenes use the same channel. We recognise them by their track numbers and leave them alone.

### Addresses in gta_sa.exe 1.0 US

We read, call or change these addresses:

| Address | Name in the source | What it is |
|---|---|---|
| `0x4D8870` | `SET_CHANNEL_VOLUME` | CAEAudioHardware::SetChannelVolume(int16, uint16, float, uint8), thiscall |
| `0x4EA258` | `RADIO_VOLUME_CALL` | its call in CAERadioTrackManager::UpdateRadioVolumes, every frame |
| `0x4F1E20` | `FILL_BUFFER` | CAEStreamingChannel::FillBuffer(void *, uint32), thiscall |
| `0x4F2483` | `PREPARE_FILL_CALL` | its call in CAEStreamingChannel::PrepareStream, at the start of a stream |
| `0x4F27CD` | `SERVICE_FILL_CALL` | its call in CAEStreamingChannel::Service, while a stream plays |
| `0x588BE0` | `SET_HELP_MESSAGE` | CHud::SetHelpMessage(const char *, bool, bool, bool), cdecl |
| `0xC8D4C0` | `GAME_STATE` | gGameState |

## Build and tests

Put the `bin` folder of [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) in `PATH` and run this in a shell such as [Git Bash](https://git-scm.com/downloads):

    sh build.sh

`build.sh` builds only the add-on.

The test loads the add-on and runs the radio code of your own `gta_sa.exe` with 13 songs from your own radio files. It does not start the game. It needs the folder of the game with the audio files and `vorbisHooked.dll`, and writes the songs before and after as `.wav` files:

    i686-w64-mingw32-clang -O1 -static -o test_radio_boost.exe test/test_radio_boost.c
    test_radio_boost.exe <game folder> <full path of AppRecipes.RadioBoost.asi> <output folder>

## Licence

GNU General Public License, version 3, see [LICENSE](LICENSE). GTA San Andreas belongs to Rockstar Games, and the other mods belong to their authors. This project has no connection to them.
