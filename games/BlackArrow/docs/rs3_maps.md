# Rainbow Six 3's maps in Black Arrow

The launcher adds Rainbow Six 3's fourteen campaign maps to Black Arrow, for Terrorist Hunt and Practice Mission, in split screen too: **Rainbow Six 3 maps** in its bottom right corner, <kbd>M</kbd>, or Back (View) on a controller. The code is `games/RS3Launcher/rs3_maps.cpp`.

It needs both games in `assets`, as disc images or extracted, and only reads them. It makes `assets\(RS3 Maps) Black Arrow`: Black Arrow's files with the maps added, about 3 GB. The games and the launcher take extracted files before disc images, and folders by name, so this one is found first. The folder gets its name only once it is complete. Removing the maps deletes it; saves and settings are kept elsewhere.

`RS3Launcher.exe --add-maps result.txt` does the same without the window. No game data belongs in this repository.

## Notes

- A map needs no `.lin`: the engine falls back to the plain packages. It needs its `.rsm`, the packages Black Arrow does not have, and in `xboxdynamic.umd` its `.ini`, terrorist templates, sound packages and texts.
- The maps' briefing and preview pictures are Agora's. They must be pictures the menu loads anyway, or `MainMenu.lin` goes out of step and the game hangs as it starts.
- Sound banks are numbered, and some numbers are taken in Black Arrow. The added ones are renumbered.
- Both games have streams of the same name with other contents (`HD_Stream` and others). Black Arrow's stay, and Rainbow Six 3's are added as `<name>3`.
- Black Arrow has neither the M82A1 for terrorists nor the gas mask: PSG1 and flashbang take their place.
- Made with the USA and Europe discs (En, Fr, De, Es, It). Every map loads. Finishing a mission has not been checked on each.
