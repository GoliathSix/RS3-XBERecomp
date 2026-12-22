# Rainbow Six 3's maps in Black Arrow

`tools/port_rs3_maps.py` adds Rainbow Six 3's fourteen campaign maps to Black Arrow, for Terrorist Hunt and Practice Mission, in split screen too. It needs Python 3.8 or later and your own disc image of each game, and makes a folder of about 3 GB:

```
cd games/BlackArrow/tools
python port_rs3_maps.py "Black Arrow.iso" "Rainbow Six 3.iso" C:\Games\BlackArrowMaps
```

Use that folder in place of Black Arrow's disc image, as `BlackArrow` in the `assets` folder. The disc images are only read, and no game data belongs in this repository.

## Notes

- A map needs no `.lin`: the engine falls back to the plain packages. It needs its `.rsm`, the packages Black Arrow does not have, and in `xboxdynamic.umd` its `.ini`, terrorist templates, sound packages and texts.
- The maps' briefing and preview pictures are Agora's. They must be pictures the menu loads anyway, or `MainMenu.lin` goes out of step and the game hangs as it starts.
- Sound banks are numbered, and some numbers are taken in Black Arrow. The added ones are renumbered.
- Both games have streams of the same name with other contents (`HD_Stream` and others). Black Arrow's stay, and Rainbow Six 3's are added as `<name>3`.
- Black Arrow has neither the M82A1 for terrorists nor the gas mask: PSG1 and flashbang take their place.
- Every map loads. Finishing a mission has not been checked on each.
