# Advanced Adventure unlock testing

USA ROM CRC32 7D7306DF, BDVE revision 0, 16 MiB. Source: https://gamehacking.org/game/4387?hacker=MadCatz .

CodeBreaker option/item flags: https://almarsguides.com/retro/walkthroughs/gba/games/dragonballadvancedadventure/codebreaker/ . One-shot equivalent of published 42029F50 FFFF / 00000004 0002, 82029F70 FFFF, 82029F72 FFFF, 42029F58 FFFF / 00000004 0002. No master code needed for direct WRAM writes. Start at initialized mode menu, outside recording, back up battery save first. Not an isolated save; normal progress may change. Existing backup never overwritten. No freeze or continuous cheat writes. Actual unlock scope, persistence and menu refresh require ROM testing.

Title sequence L R Up Down L R Left Right R R Right is also a scripted profile. Reports conflict for US version: https://gamefaqs.gamespot.com/gba/924062-dragon-ball-advanced-adventure/answers/209494-cheat-mode-unlock-everything . Run at title screen; not guaranteed.
