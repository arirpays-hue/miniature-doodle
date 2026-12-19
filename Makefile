BLOCKSDS      ?= /opt/wonderful/thirdparty/blocksds/core
BLOCKSDSEXT   ?= /opt/wonderful/thirdparty/blocksds/external

NAME          := NavalBattleshipDS
GAME_TITLE    := Naval Battleship HD
GAME_SUBTITLE := Living Maritime World
GAME_AUTHOR   := NavalDS

SOURCEDIRS    := source
INCLUDEDIRS   := source
NITROFSDIR    := nitrofiles

LIBS          := -lnds9 -lm

include $(BLOCKSDS)/sys/default_makefiles/rom_arm9/Makefile
